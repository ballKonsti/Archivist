use crate::analyzer::LessonAnalysis;
use crate::config::Config;
use crate::recorder::QuickNote;
use crate::transcriber::{format_timestamped_transcript, format_ts, TranscriptionResult};
use chrono::{DateTime, Local};
use std::fs;
use std::path::{Path, PathBuf};

fn slugify(text: &str, max_len: usize) -> String {
    let mut out = String::new();
    let mut prev_underscore = false;
    for ch in text.chars() {
        if ch.is_alphanumeric() {
            out.push(ch);
            prev_underscore = false;
        } else if (ch.is_whitespace() || ch == '-' || ch == '_') && !prev_underscore && !out.is_empty() {
            out.push('_');
            prev_underscore = true;
        }
        if out.chars().count() >= max_len {
            break;
        }
    }
    let trimmed = out.trim_matches('_').to_string();
    if trimmed.is_empty() {
        "Lesson".to_string()
    } else {
        trimmed
    }
}

fn format_duration(seconds: f64) -> String {
    let total = seconds.max(0.0) as u64;
    let mins = (total / 60) % 60;
    let secs = total % 60;
    let hours = total / 3600;
    if hours > 0 {
        format!("{hours}h {mins}m {secs}s")
    } else {
        format!("{mins}m {secs}s")
    }
}

pub fn ensure_vault_initialized(cfg: &Config) -> Result<(), String> {
    fs::create_dir_all(cfg.lessons_dir()).map_err(|e| e.to_string())?;
    if cfg.keep_audio {
        fs::create_dir_all(cfg.audio_dir()).map_err(|e| e.to_string())?;
    }
    let dashboard = cfg.vault_dir().join("Dashboard.md");
    if !dashboard.exists() {
        let content = format!(
            "# School Notes Vault\n\n\
            Welcome to your local AI-powered school notes vault.\n\n\
            ## Folders\n\
            - `[[{}]]` — Lesson summaries, key teacher explanations, homework, and study notes.\n\
            - `[[{}]]` — Recorded lesson audio files.\n",
            cfg.lessons_subdir, cfg.audio_subdir
        );
        fs::write(dashboard, content).map_err(|e| e.to_string())?;
    }
    Ok(())
}

pub fn write_obsidian_note(
    cfg: &Config,
    analysis: &LessonAnalysis,
    transcription: &TranscriptionResult,
    subject: &str,
    teacher: &str,
    audio_path: Option<&Path>,
    quick_notes: &[QuickNote],
    used_sources: &[String],
    recorded_at: DateTime<Local>,
    existing_path: Option<&Path>,
) -> Result<PathBuf, String> {
    ensure_vault_initialized(cfg)?;

    let date_str = recorded_at.format("%Y-%m-%d").to_string();
    let time_str = recorded_at.format("%H:%M").to_string();

    let note_path = if let Some(ep) = existing_path {
        ep.to_path_buf()
    } else {
        let subject_folder = slugify(subject, 30);
        let target_dir = cfg.lessons_dir().join(subject_folder);
        fs::create_dir_all(&target_dir).map_err(|e| e.to_string())?;

        let title_slug = slugify(&analysis.title, 45);
        let base_name = format!("{date_str}_{title_slug}");
        let mut path = target_dir.join(format!("{base_name}.md"));

        let mut counter = 2;
        while path.exists() {
            path = target_dir.join(format!("{base_name}_{counter}.md"));
            counter += 1;
        }
        path
    };

    let subject_tag = slugify(&subject.to_lowercase(), 25);
    let duration_str = format_duration(transcription.duration_sec);

    let mut fm = vec![
        "---".to_string(),
        format!("date: {date_str}"),
        format!("time: \"{time_str}\""),
        format!("subject: \"{subject}\""),
    ];
    if !teacher.is_empty() {
        fm.push(format!("teacher: \"{teacher}\""));
    }
    fm.extend([
        format!("language: {}", transcription.language),
        format!("duration: \"{duration_str}\""),
        "tags:".to_string(),
        "  - school".to_string(),
        "  - lesson".to_string(),
        format!("  - {subject_tag}"),
    ]);
    if let Some(ap) = audio_path {
        if ap.exists() {
            if let Some(name) = ap.file_name().and_then(|n| n.to_str()) {
                fm.push(format!("audio: \"[[{name}]]\""));
            }
        }
    }
    fm.push("---".to_string());

    let teacher_suffix = if teacher.is_empty() {
        String::new()
    } else {
        format!(" • {teacher}")
    };

    let mut parts = vec![
        fm.join("\n"),
        String::new(),
        format!("# {}", analysis.title),
        String::new(),
        format!("> [!info] {subject} • {date_str} {time_str} • {duration_str}{teacher_suffix}"),
        String::new(),
        analysis.markdown_body.trim().to_string(),
        String::new(),
    ];

    if !quick_notes.is_empty() {
        parts.push("## My Quick Notes (During Class)".to_string());
        for qn in quick_notes {
            parts.push(format!("- **[{}]** {}", format_ts(qn.timestamp_sec), qn.text));
        }
        parts.push(String::new());
    }

    if !used_sources.is_empty() {
        parts.push("## Reference Sources Used".to_string());
        for src in used_sources {
            parts.push(format!("- `{src}`"));
        }
        parts.push(String::new());
    }

    if let Some(ap) = audio_path {
        if ap.exists() {
            if let Some(name) = ap.file_name().and_then(|n| n.to_str()) {
                parts.push(format!("## Audio Recording\n![[{name}]]\n"));
            }
        }
    }

    let timestamped = format_timestamped_transcript(&transcription.segments);
    let indented = if timestamped.is_empty() {
        "> (Empty transcript)".to_string()
    } else {
        timestamped
            .lines()
            .map(|l| format!("> {l}"))
            .collect::<Vec<_>>()
            .join("\n")
    };
    parts.push("## Full Transcript".to_string());
    parts.push("> [!abstract]- Click to expand full transcript".to_string());
    parts.push(indented);
    parts.push(String::new());

    fs::write(&note_path, parts.join("\n")).map_err(|e| e.to_string())?;
    Ok(note_path)
}
