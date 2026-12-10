mod analyzer;
mod config;
mod obsidian;
mod recorder;
mod sources;
mod transcriber;

use chrono::{DateTime, Local};
use config::{load_config, Config};
use obsidian::{ensure_vault_initialized, write_obsidian_note};
use recorder::{ActiveRecorder, QuickNote};
use serde::{Deserialize, Serialize};
use sources::{
    inspect_source_file, load_sources_for_context, pick_source_files_dialog, scan_vault_sources,
    SourceItem,
};
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::Instant;
use tauri::{AppHandle, Emitter, State};
use transcriber::{ensure_ggml_model, format_ts, transcribe_audio_sync, TranscriptionResult};

#[derive(Debug, Clone, PartialEq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum AppRecState {
    Idle,
    Recording,
    Paused,
    Processing,
}

pub struct PendingClarification {
    pub note_path: PathBuf,
    pub audio_path: Option<PathBuf>,
    pub transcription: TranscriptionResult,
    pub subject: String,
    pub teacher: String,
    pub quick_notes: Vec<QuickNote>,
    pub source_paths: Vec<String>,
    pub recorded_at: DateTime<Local>,
    pub questions: Vec<String>,
}

pub struct SharedState {
    pub cfg: Config,
    pub rec_state: AppRecState,
    pub recorder: Option<ActiveRecorder>,
    pub elapsed_sec: f64,
    pub last_tick: Instant,
    pub recorded_at: Option<DateTime<Local>>,
    pub pending_clarification: Option<PendingClarification>,
}

pub struct AppState(pub Arc<Mutex<SharedState>>);

#[derive(Clone, Serialize)]
struct RecTickPayload {
    state: AppRecState,
    elapsed_sec: f64,
    size_bytes: u64,
    rms: f64,
}

#[derive(Clone, Serialize)]
struct PipelinePayload {
    stage: String,
    progress: f64,
    log: Option<String>,
    done: bool,
    note_path: Option<String>,
    error: Option<String>,
}

#[derive(Clone, Serialize)]
struct QuestionsPayload {
    note_path: String,
    questions: Vec<String>,
}

#[derive(Deserialize)]
struct ClarificationAnswer {
    question: String,
    answer: String,
}

#[derive(Clone, Serialize)]
pub struct VaultEntry {
    pub name: String,
    pub path: String,
    pub kind: String, // "note" | "audio"
    pub modified: u64,
}

fn emit_pipeline(app: &AppHandle, stage: &str, progress: f64, log: Option<String>) {
    let _ = app.emit(
        "pipeline:update",
        PipelinePayload {
            stage: stage.to_string(),
            progress,
            log,
            done: false,
            note_path: None,
            error: None,
        },
    );
}

fn collect_files_recursive(dir: &Path, ext: &str, kind: &str, out: &mut Vec<VaultEntry>) {
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            collect_files_recursive(&path, ext, kind, out);
        } else if path.extension().and_then(|e| e.to_str()) == Some(ext) {
            let modified = entry
                .metadata()
                .and_then(|m| m.modified())
                .ok()
                .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
                .map(|d| d.as_secs())
                .unwrap_or(0);
            let name = path
                .file_name()
                .and_then(|n| n.to_str())
                .unwrap_or("unknown")
                .to_string();
            out.push(VaultEntry {
                name,
                path: path.to_string_lossy().to_string(),
                kind: kind.to_string(),
                modified,
            });
        }
    }
}

#[tauri::command]
fn get_config(state: State<'_, AppState>) -> Config {
    state.0.lock().unwrap().cfg.clone()
}

#[tauri::command]
fn list_vault_items(state: State<'_, AppState>) -> Vec<VaultEntry> {
    let cfg = state.0.lock().unwrap().cfg.clone();
    let _ = ensure_vault_initialized(&cfg);

    let mut notes = Vec::new();
    collect_files_recursive(&cfg.lessons_dir(), "md", "note", &mut notes);
    notes.sort_by(|a, b| b.modified.cmp(&a.modified));
    notes.truncate(30);

    let mut audios = Vec::new();
    collect_files_recursive(&cfg.audio_dir(), "wav", "audio", &mut audios);
    audios.sort_by(|a, b| b.modified.cmp(&a.modified));
    audios.truncate(15);

    notes.extend(audios);
    notes
}

#[tauri::command]
fn read_note(path: String) -> Result<String, String> {
    fs::read_to_string(&path).map_err(|e| format!("Failed to read note: {e}"))
}

#[tauri::command]
fn start_recording(state: State<'_, AppState>) -> Result<(), String> {
    let mut guard = state.0.lock().unwrap();
    if guard.rec_state != AppRecState::Idle {
        return Err("Already recording or processing.".into());
    }
    let rec = ActiveRecorder::start_new()?;
    guard.recorder = Some(rec);
    guard.rec_state = AppRecState::Recording;
    guard.elapsed_sec = 0.0;
    guard.last_tick = Instant::now();
    guard.recorded_at = Some(Local::now());
    Ok(())
}

#[tauri::command]
fn toggle_pause(state: State<'_, AppState>) -> Result<String, String> {
    let mut guard = state.0.lock().unwrap();
    match guard.rec_state {
        AppRecState::Recording => {
            let now = Instant::now();
            guard.elapsed_sec += now.duration_since(guard.last_tick).as_secs_f64();
            if let Some(rec) = guard.recorder.as_mut() {
                rec.stop_current_segment();
            }
            guard.rec_state = AppRecState::Paused;
            Ok("paused".into())
        }
        AppRecState::Paused => {
            if let Some(rec) = guard.recorder.as_mut() {
                rec.start_segment()?;
            }
            guard.last_tick = Instant::now();
            guard.rec_state = AppRecState::Recording;
            Ok("recording".into())
        }
        _ => Err("Not currently recording.".into()),
    }
}

async fn run_pipeline(
    app: AppHandle,
    shared: Arc<Mutex<SharedState>>,
    audio_path: PathBuf,
    subject: String,
    teacher: String,
    quick_notes: Vec<QuickNote>,
    source_paths: Vec<String>,
    recorded_at: DateTime<Local>,
) {
    let cfg = { shared.lock().unwrap().cfg.clone() };

    let result: Result<PathBuf, String> = async {
        emit_pipeline(
            &app,
            "Step 2/4: Preparing Whisper model...",
            8.0,
            Some(format!("Preparing Whisper ({})...", cfg.whisper_model)),
        );

        let app_dl = app.clone();
        let model_path = ensure_ggml_model(&cfg.whisper_model, move |pct, msg| {
            emit_pipeline(&app_dl, &format!("Step 2/4: {msg}"), pct.max(8.0), None);
        })
        .await?;

        let app_tx = app.clone();
        let audio_clone = audio_path.clone();
        let threads = cfg.cpu_threads;
        let lang = cfg.language.clone();
        let initial_prompt = if teacher.trim().is_empty() {
            format!("Subject: {subject}. Clear punctuation and technical terms.")
        } else {
            format!("Subject: {subject}. Teacher: {teacher}. Clear punctuation and technical terms.")
        };

        let transcription = tokio::task::spawn_blocking(move || {
            transcribe_audio_sync(
                &audio_clone,
                &model_path,
                threads,
                &lang,
                &initial_prompt,
                move |pct, msg| {
                    let mapped = 25.0 + (pct as f64 / 100.0) * 45.0;
                    emit_pipeline(&app_tx, &format!("Step 2/4: {msg}"), mapped, None);
                },
            )
        })
        .await
        .map_err(|e| e.to_string())??;

        if transcription.full_text.trim().is_empty() {
            return Err("No speech detected in audio.".into());
        }

        emit_pipeline(
            &app,
            "Step 3/4: Analyzing with local AI...",
            72.0,
            Some(format!(
                "Transcribed {} segments. Running {}...",
                transcription.segments.len(),
                cfg.ollama_model
            )),
        );

        let extra_context = quick_notes
            .iter()
            .map(|n| format!("[{}] {}", format_ts(n.timestamp_sec), n.text))
            .collect::<Vec<_>>()
            .join("\n");

        let (sources_context, used_sources) = load_sources_for_context(&source_paths, 10_000);
        if !used_sources.is_empty() {
            emit_pipeline(
                &app,
                "Step 3/4: Reading reference sources...",
                74.0,
                Some(format!(
                    "Loaded {} reference source(s) ({} chars) for Qwen.",
                    used_sources.len(),
                    sources_context.chars().count()
                )),
            );
        }

        let app_ai = app.clone();
        let analysis = analyzer::analyze_transcript(
            &transcription.full_text,
            &subject,
            &transcription.language,
            &cfg.ollama_url,
            &cfg.ollama_model,
            &extra_context,
            &sources_context,
            &[],
            move |msg| {
                emit_pipeline(&app_ai, &format!("Step 3/4: {msg}"), 85.0, Some(msg));
            },
        )
        .await?;

        emit_pipeline(
            &app,
            "Step 4/4: Writing Obsidian Markdown...",
            95.0,
            Some("Writing Obsidian Markdown note...".into()),
        );

        let saved_audio = if cfg.keep_audio {
            Some(audio_path.clone())
        } else {
            None
        };
        let note_path = write_obsidian_note(
            &cfg,
            &analysis,
            &transcription,
            &subject,
            &teacher,
            saved_audio.as_deref(),
            &quick_notes,
            &used_sources,
            recorded_at,
            None,
        )?;

        if !cfg.keep_audio {
            let _ = fs::remove_file(&audio_path);
        }

        if !analysis.questions.is_empty() {
            let questions = analysis.questions.clone();
            let mut guard = shared.lock().unwrap();
            guard.pending_clarification = Some(PendingClarification {
                note_path: note_path.clone(),
                audio_path: saved_audio,
                transcription,
                subject: subject.clone(),
                teacher: teacher.clone(),
                quick_notes,
                source_paths,
                recorded_at,
                questions: questions.clone(),
            });
            drop(guard);
            let _ = app.emit(
                "pipeline:questions",
                QuestionsPayload {
                    note_path: note_path.to_string_lossy().to_string(),
                    questions,
                },
            );
        }

        Ok(note_path)
    }
    .await;

    {
        let mut guard = shared.lock().unwrap();
        guard.rec_state = AppRecState::Idle;
    }

    match result {
        Ok(note_path) => {
            let np = note_path.to_string_lossy().to_string();
            let _ = app.emit(
                "pipeline:update",
                PipelinePayload {
                    stage: "Done! Saved to Obsidian.".into(),
                    progress: 100.0,
                    log: Some(format!("Saved Obsidian note: {np}")),
                    done: true,
                    note_path: Some(np),
                    error: None,
                },
            );
        }
        Err(err) => {
            let _ = app.emit(
                "pipeline:update",
                PipelinePayload {
                    stage: format!("Error: {err}"),
                    progress: 0.0,
                    log: Some(format!("Error: {err}")),
                    done: true,
                    note_path: None,
                    error: Some(err),
                },
            );
        }
    }
}

#[tauri::command]
async fn stop_and_analyze(
    app: AppHandle,
    state: State<'_, AppState>,
    subject: String,
    teacher: String,
    quick_notes: Vec<QuickNote>,
    source_paths: Vec<String>,
) -> Result<(), String> {
    let (rec, cfg, recorded_at) = {
        let mut guard = state.0.lock().unwrap();
        if guard.rec_state != AppRecState::Recording && guard.rec_state != AppRecState::Paused {
            return Err("Not currently recording.".into());
        }
        guard.rec_state = AppRecState::Processing;
        let rec = guard.recorder.take().ok_or("No active recorder.")?;
        let cfg = guard.cfg.clone();
        let recorded_at = guard.recorded_at.unwrap_or_else(Local::now);
        (rec, cfg, recorded_at)
    };

    let subj = if subject.trim().is_empty() {
        "General".to_string()
    } else {
        subject.trim().to_string()
    };
    let stamp = recorded_at.format("%Y-%m-%d_%H-%M-%S").to_string();
    let subj_slug: String = subj
        .chars()
        .map(|c| if c.is_alphanumeric() { c } else { '_' })
        .collect();
    let audio_path = cfg.audio_dir().join(format!("{stamp}_{subj_slug}.wav"));

    emit_pipeline(
        &app,
        "Step 1/4: Finalizing audio...",
        4.0,
        Some("Finalizing WAV recording...".into()),
    );

    if let Err(err) = rec.finalize_into(&audio_path) {
        state.0.lock().unwrap().rec_state = AppRecState::Idle;
        return Err(err);
    }

    let shared = state.0.clone();
    tokio::spawn(async move {
        run_pipeline(
            app,
            shared,
            audio_path,
            subj,
            teacher.trim().to_string(),
            quick_notes,
            source_paths,
            recorded_at,
        )
        .await;
    });

    Ok(())
}

#[tauri::command]
async fn process_audio_file(
    app: AppHandle,
    state: State<'_, AppState>,
    audio_path: String,
    subject: String,
    teacher: String,
    source_paths: Vec<String>,
) -> Result<(), String> {
    {
        let mut guard = state.0.lock().unwrap();
        if guard.rec_state != AppRecState::Idle {
            return Err("Wait until current recording/processing finishes.".into());
        }
        guard.rec_state = AppRecState::Processing;
    }

    let path = PathBuf::from(&audio_path);
    if !path.exists() {
        state.0.lock().unwrap().rec_state = AppRecState::Idle;
        return Err(format!("Audio file not found: {audio_path}"));
    }

    let subj = if subject.trim().is_empty() {
        "General".to_string()
    } else {
        subject.trim().to_string()
    };

    let shared = state.0.clone();
    tokio::spawn(async move {
        run_pipeline(
            app,
            shared,
            path,
            subj,
            teacher.trim().to_string(),
            Vec::new(),
            source_paths,
            Local::now(),
        )
        .await;
    });

    Ok(())
}

#[tauri::command]
async fn submit_ai_clarifications(
    app: AppHandle,
    state: State<'_, AppState>,
    answers: Vec<ClarificationAnswer>,
) -> Result<String, String> {
    let (pending, cfg) = {
        let mut guard = state.0.lock().unwrap();
        let pending = guard
            .pending_clarification
            .take()
            .ok_or("No pending AI questions.")?;
        guard.rec_state = AppRecState::Processing;
        (pending, guard.cfg.clone())
    };

    let pairs: Vec<(String, String)> = answers
        .into_iter()
        .filter(|a| !a.answer.trim().is_empty())
        .map(|a| (a.question, a.answer.trim().to_string()))
        .collect();

    if pairs.is_empty() {
        state.0.lock().unwrap().rec_state = AppRecState::Idle;
        return Ok(pending.note_path.to_string_lossy().to_string());
    }

    emit_pipeline(
        &app,
        "Step 3/4: Refining note with your answers...",
        80.0,
        Some("Refining Markdown with your clarifications...".into()),
    );

    let extra_context = pending
        .quick_notes
        .iter()
        .map(|n| format!("[{}] {}", format_ts(n.timestamp_sec), n.text))
        .collect::<Vec<_>>()
        .join("\n");

    let (sources_context, used_sources) = load_sources_for_context(&pending.source_paths, 10_000);

    let app_ai = app.clone();
    let res = analyzer::analyze_transcript(
        &pending.transcription.full_text,
        &pending.subject,
        &pending.transcription.language,
        &cfg.ollama_url,
        &cfg.ollama_model,
        &extra_context,
        &sources_context,
        &pairs,
        move |msg| {
            emit_pipeline(&app_ai, &format!("Step 3/4: {msg}"), 88.0, Some(msg));
        },
    )
    .await;

    state.0.lock().unwrap().rec_state = AppRecState::Idle;

    let analysis = res?;
    let updated_path = write_obsidian_note(
        &cfg,
        &analysis,
        &pending.transcription,
        &pending.subject,
        &pending.teacher,
        pending.audio_path.as_deref(),
        &pending.quick_notes,
        &used_sources,
        pending.recorded_at,
        Some(&pending.note_path),
    )?;

    let np = updated_path.to_string_lossy().to_string();
    let _ = app.emit(
        "pipeline:update",
        PipelinePayload {
            stage: "Done! Refined note saved.".into(),
            progress: 100.0,
            log: Some(format!("Updated Obsidian note with clarifications: {np}")),
            done: true,
            note_path: Some(np.clone()),
            error: None,
        },
    );
    Ok(np)
}

#[tauri::command]
fn list_sources(state: State<'_, AppState>) -> Vec<SourceItem> {
    let cfg = state.0.lock().unwrap().cfg.clone();
    scan_vault_sources(&cfg)
}

#[tauri::command]
fn add_source_path(path: String) -> Result<SourceItem, String> {
    let p = PathBuf::from(path.trim());
    inspect_source_file(&p, true)
}

#[tauri::command]
async fn pick_source_files() -> Result<Vec<SourceItem>, String> {
    let paths = tokio::task::spawn_blocking(pick_source_files_dialog)
        .await
        .map_err(|e| e.to_string())??;
    let mut items = Vec::new();
    for p in paths {
        if let Ok(item) = inspect_source_file(Path::new(&p), true) {
            items.push(item);
        }
    }
    Ok(items)
}

#[tauri::command]
fn dismiss_ai_clarifications(state: State<'_, AppState>) {
    state.0.lock().unwrap().pending_clarification = None;
}

#[tauri::command]
fn quit_app(app: AppHandle, state: State<'_, AppState>) {
    {
        let mut guard = state.0.lock().unwrap();
        if let Some(mut rec) = guard.recorder.take() {
            rec.stop_current_segment();
            let _ = fs::remove_dir_all(&rec.tmp_dir);
        }
    }
    app.exit(0);
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    let cfg = load_config();
    let _ = ensure_vault_initialized(&cfg);

    let shared = Arc::new(Mutex::new(SharedState {
        cfg,
        rec_state: AppRecState::Idle,
        recorder: None,
        elapsed_sec: 0.0,
        last_tick: Instant::now(),
        recorded_at: None,
        pending_clarification: None,
    }));

    let shared_for_tick = shared.clone();

    tauri::Builder::default()
        .manage(AppState(shared))
        .setup(move |app| {
            let handle = app.handle().clone();
            tauri::async_runtime::spawn(async move {
                loop {
                    tokio::time::sleep(std::time::Duration::from_millis(80)).await;
                    let payload = {
                        let mut guard = shared_for_tick.lock().unwrap();
                        if guard.rec_state == AppRecState::Recording {
                            let now = Instant::now();
                            guard.elapsed_sec += now.duration_since(guard.last_tick).as_secs_f64();
                            guard.last_tick = now;
                        }
                        let (size_bytes, rms) = match &guard.recorder {
                            Some(rec) => (
                                rec.total_size_bytes(),
                                if guard.rec_state == AppRecState::Recording {
                                    rec.latest_rms_level()
                                } else {
                                    0.0
                                },
                            ),
                            None => (0, 0.0),
                        };
                        RecTickPayload {
                            state: guard.rec_state.clone(),
                            elapsed_sec: guard.elapsed_sec,
                            size_bytes,
                            rms,
                        }
                    };
                    let _ = handle.emit("rec:tick", payload);
                }
            });
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            get_config,
            list_vault_items,
            read_note,
            start_recording,
            toggle_pause,
            stop_and_analyze,
            process_audio_file,
            list_sources,
            add_source_path,
            pick_source_files,
            submit_ai_clarifications,
            dismiss_ai_clarifications,
            quit_app,
        ])
        .run(tauri::generate_context!())
        .expect("error while running School Notes Tauri app");
}
