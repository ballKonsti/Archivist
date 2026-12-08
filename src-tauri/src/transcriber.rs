use crate::config::Config;
use futures_util::StreamExt;
use std::fs::{self, File};
use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use whisper_rs::{FullParams, SamplingStrategy, WhisperContext, WhisperContextParameters};

#[derive(Debug, Clone)]
pub struct TranscriptSegment {
    pub start: f64,
    pub end: f64,
    pub text: String,
}

#[derive(Debug, Clone)]
pub struct TranscriptionResult {
    pub language: String,
    pub duration_sec: f64,
    pub segments: Vec<TranscriptSegment>,
    pub full_text: String,
}

pub fn format_ts(seconds: f64) -> String {
    let total = seconds.max(0.0) as u64;
    let mins = (total / 60) % 60;
    let secs = total % 60;
    let hours = total / 3600;
    if hours > 0 {
        format!("{hours:02}:{mins:02}:{secs:02}")
    } else {
        format!("{mins:02}:{secs:02}")
    }
}

pub fn format_timestamped_transcript(segments: &[TranscriptSegment]) -> String {
    segments
        .iter()
        .map(|s| format!("[{}] {}", format_ts(s.start), s.text))
        .collect::<Vec<_>>()
        .join("\n")
}

pub async fn ensure_ggml_model<F>(model_name: &str, mut on_status: F) -> Result<PathBuf, String>
where
    F: FnMut(f64, String),
{
    let models_dir = Config::models_dir();
    fs::create_dir_all(&models_dir).map_err(|e| e.to_string())?;
    let model_file = models_dir.join(format!("ggml-{model_name}.bin"));
    if model_file.exists() && fs::metadata(&model_file).map(|m| m.len() > 1_000_000).unwrap_or(false) {
        return Ok(model_file);
    }

    let url = format!(
        "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-{model_name}.bin"
    );
    on_status(5.0, format!("Downloading Whisper ggml-{model_name}.bin..."));

    let client = reqwest::Client::new();
    let resp = client
        .get(&url)
        .send()
        .await
        .map_err(|e| format!("Failed to download Whisper model: {e}"))?;
    if !resp.status().is_success() {
        return Err(format!("Failed to download Whisper model ({}): HTTP {}", model_name, resp.status()));
    }

    let total_size = resp.content_length().unwrap_or(0);
    let tmp_path = models_dir.join(format!("ggml-{model_name}.bin.part"));
    let mut file = File::create(&tmp_path).map_err(|e| e.to_string())?;
    let mut downloaded: u64 = 0;
    let mut stream = resp.bytes_stream();

    while let Some(chunk) = stream.next().await {
        let bytes = chunk.map_err(|e| e.to_string())?;
        file.write_all(&bytes).map_err(|e| e.to_string())?;
        downloaded += bytes.len() as u64;
        if total_size > 0 {
            let pct = (downloaded as f64 / total_size as f64) * 100.0;
            on_status(
                pct * 0.25,
                format!(
                    "Downloading ggml-{model_name}.bin ({:.0} / {:.0} MB)...",
                    downloaded as f64 / 1_048_576.0,
                    total_size as f64 / 1_048_576.0
                ),
            );
        }
    }
    file.flush().map_err(|e| e.to_string())?;
    fs::rename(&tmp_path, &model_file).map_err(|e| e.to_string())?;
    Ok(model_file)
}

fn load_audio_16k_f32(audio_path: &Path) -> Result<(Vec<f32>, f64), String> {
    // Fast path: 16kHz mono 16-bit PCM WAV
    if let Ok(mut reader) = hound::WavReader::open(audio_path) {
        let spec = reader.spec();
        if spec.channels == 1 && spec.sample_rate == 16000 && spec.bits_per_sample == 16 {
            let samples: Vec<f32> = reader
                .samples::<i16>()
                .filter_map(Result::ok)
                .map(|s| s as f32 / 32768.0)
                .collect();
            let dur = samples.len() as f64 / 16000.0;
            return Ok((samples, dur));
        }
    }

    // Fallback: convert any audio format to 16kHz mono WAV using ffmpeg
    let tmp_wav = std::env::temp_dir().join(format!(
        "school_conv_{}.wav",
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0)
    ));
    let status = Command::new("ffmpeg")
        .args([
            "-y",
            "-i",
            &audio_path.to_string_lossy(),
            "-ar",
            "16000",
            "-ac",
            "1",
            "-c:a",
            "pcm_s16le",
            &tmp_wav.to_string_lossy(),
        ])
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status()
        .map_err(|e| format!("Failed to run ffmpeg: {e}"))?;

    if !status.success() {
        return Err("ffmpeg failed to convert audio to 16kHz mono WAV.".into());
    }

    let mut reader = hound::WavReader::open(&tmp_wav).map_err(|e| e.to_string())?;
    let samples: Vec<f32> = reader
        .samples::<i16>()
        .filter_map(Result::ok)
        .map(|s| s as f32 / 32768.0)
        .collect();
    let _ = fs::remove_file(&tmp_wav);
    let dur = samples.len() as f64 / 16000.0;
    Ok((samples, dur))
}

pub fn transcribe_audio_sync<F>(
    audio_path: &Path,
    model_path: &Path,
    cpu_threads: i32,
    language: &str,
    initial_prompt: &str,
    mut on_progress: F,
) -> Result<TranscriptionResult, String>
where
    F: FnMut(i32, String) + Send + 'static,
{
    on_progress(5, "Decoding audio to 16kHz PCM...".into());
    let (samples, duration_sec) = load_audio_16k_f32(audio_path)?;
    if samples.is_empty() {
        return Err("Audio file is empty.".into());
    }

    on_progress(10, "Loading Whisper model into memory...".into());
    let ctx = WhisperContext::new_with_params(
        model_path,
        WhisperContextParameters::default(),
    )
    .map_err(|e| format!("Failed to load Whisper model: {e}"))?;

    let mut state = ctx
        .create_state()
        .map_err(|e| format!("Failed to create Whisper state: {e}"))?;

    let mut params = FullParams::new(SamplingStrategy::BeamSearch {
        beam_size: 2,
        patience: -1.0,
    });
    params.set_n_threads(cpu_threads.max(1));
    params.set_temperature(0.0);
    params.set_suppress_blank(true);
    params.set_suppress_nst(true);
    params.set_print_special(false);
    params.set_print_progress(false);
    params.set_print_realtime(false);
    params.set_print_timestamps(false);

    if !initial_prompt.trim().is_empty() {
        params.set_initial_prompt(initial_prompt.trim());
    }

    let lang_opt = if language.is_empty() || language == "auto" {
        None
    } else {
        Some(language)
    };
    params.set_language(lang_opt);

    let mut cb = on_progress;
    params.set_progress_callback_safe(move |pct| {
        cb(pct, format!("Transcribing audio ({pct}%)..."));
    });

    state
        .full(params, &samples)
        .map_err(|e| format!("Whisper transcription failed: {e}"))?;

    let num_segments = state.full_n_segments();
    let mut segments = Vec::with_capacity(num_segments.max(0) as usize);
    for i in 0..num_segments {
        let Some(seg) = state.get_segment(i) else {
            continue;
        };
        let raw = seg
            .to_str_lossy()
            .map_err(|e| e.to_string())?
            .trim()
            .to_string();
        let cleaned = raw
            .split_whitespace()
            .collect::<Vec<_>>()
            .join(" ");
        let upper = cleaned.to_uppercase();
        if cleaned.is_empty()
            || upper == "[BLANK_AUDIO]"
            || upper == "[MUSIC]"
            || upper == "[APPLAUSE]"
            || upper == "(INAUDIBLE)"
        {
            continue;
        }
        let t0 = seg.start_timestamp() as f64 / 100.0;
        let t1 = seg.end_timestamp() as f64 / 100.0;
        segments.push(TranscriptSegment {
            start: t0,
            end: t1,
            text: cleaned,
        });
    }

    let detected_lang = if let Some(l) = lang_opt {
        l.to_string()
    } else {
        let lang_id = state.full_lang_id_from_state();
        whisper_rs::get_lang_str(lang_id)
            .unwrap_or("auto")
            .to_string()
    };

    let full_text = segments
        .iter()
        .map(|s| s.text.as_str())
        .collect::<Vec<_>>()
        .join(" ");

    Ok(TranscriptionResult {
        language: detected_lang,
        duration_sec,
        segments,
        full_text,
    })
}
