use serde::{Deserialize, Serialize};
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::time::{SystemTime, UNIX_EPOCH};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct QuickNote {
    pub timestamp_sec: f64,
    pub text: String,
}

pub struct ActiveRecorder {
    pub tmp_dir: PathBuf,
    pub segments: Vec<PathBuf>,
    pub child: Option<Child>,
    pub seg_idx: usize,
}

fn command_exists(name: &str) -> bool {
    Command::new("which")
        .arg(name)
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status()
        .map(|s| s.success())
        .unwrap_or(false)
}

pub fn spawn_segment_recorder(output_path: &Path) -> Result<Child, String> {
    let out_str = output_path.to_string_lossy().to_string();
    if command_exists("pw-record") {
        Command::new("pw-record")
            .args(["--rate", "16000", "--channels", "1", "--format", "s16", &out_str])
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
            .map_err(|e| format!("Failed to start pw-record: {e}"))
    } else if command_exists("arecord") {
        Command::new("arecord")
            .args(["-f", "S16_LE", "-r", "16000", "-c", "1", "-t", "wav", &out_str])
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()
            .map_err(|e| format!("Failed to start arecord: {e}"))
    } else {
        Err("No audio recorder found. Install pipewire (pw-record) or alsa-utils (arecord).".into())
    }
}

impl ActiveRecorder {
    pub fn start_new() -> Result<Self, String> {
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0);
        let tmp_dir = std::env::temp_dir().join(format!("school_notes_{nanos}"));
        fs::create_dir_all(&tmp_dir).map_err(|e| e.to_string())?;

        let mut rec = Self {
            tmp_dir,
            segments: Vec::new(),
            child: None,
            seg_idx: 0,
        };
        rec.start_segment()?;
        Ok(rec)
    }

    pub fn start_segment(&mut self) -> Result<(), String> {
        self.seg_idx += 1;
        let seg_path = self.tmp_dir.join(format!("part_{:03}.wav", self.seg_idx));
        let child = spawn_segment_recorder(&seg_path)?;
        self.segments.push(seg_path);
        self.child = Some(child);
        Ok(())
    }

    pub fn stop_current_segment(&mut self) {
        if let Some(mut child) = self.child.take() {
            // Send SIGINT so pw-record/arecord flushes WAV header cleanly
            libc_kill_sigint(child.id() as i32);
            for _ in 0..30 {
                if let Ok(Some(_)) = child.try_wait() {
                    return;
                }
                std::thread::sleep(std::time::Duration::from_millis(50));
            }
            let _ = child.kill();
            let _ = child.wait();
        }
    }

    pub fn total_size_bytes(&self) -> u64 {
        self.segments
            .iter()
            .filter_map(|p| fs::metadata(p).ok().map(|m| m.len()))
            .sum()
    }

    pub fn latest_rms_level(&self) -> f64 {
        let Some(last) = self.segments.last() else {
            return 0.0;
        };
        read_wav_rms(last)
    }

    pub fn finalize_into(mut self, output_path: &Path) -> Result<f64, String> {
        self.stop_current_segment();
        let dur = merge_wav_segments(&self.segments, output_path);
        let _ = fs::remove_dir_all(&self.tmp_dir);
        dur
    }
}

fn libc_kill_sigint(pid: i32) {
    let _ = Command::new("kill")
        .args(["-INT", &pid.to_string()])
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status();
}

pub fn read_wav_rms(path: &Path) -> f64 {
    let Ok(mut file) = File::open(path) else {
        return 0.0;
    };
    let Ok(meta) = file.metadata() else {
        return 0.0;
    };
    let size = meta.len();
    if size <= 44 {
        return 0.0;
    }
    let mut read_bytes = (size - 44).min(3200) as usize;
    read_bytes -= read_bytes % 2;
    if read_bytes == 0 {
        return 0.0;
    }
    if file.seek(SeekFrom::Start(size - read_bytes as u64)).is_err() {
        return 0.0;
    }
    let mut buf = vec![0u8; read_bytes];
    if file.read_exact(&mut buf).is_err() {
        return 0.0;
    }
    let mut sum_sq = 0.0f64;
    let count = buf.len() / 2;
    for chunk in buf.chunks_exact(2) {
        let sample = i16::from_le_bytes([chunk[0], chunk[1]]) as f64;
        sum_sq += sample * sample;
    }
    let rms = (sum_sq / count as f64).sqrt();
    let db = 20.0 * (rms.max(1.0) / 32768.0).log10();
    ((db + 55.0) * (100.0 / 50.0)).clamp(0.0, 100.0)
}

pub fn merge_wav_segments(segments: &[PathBuf], output_path: &Path) -> Result<f64, String> {
    if let Some(parent) = output_path.parent() {
        fs::create_dir_all(parent).map_err(|e| e.to_string())?;
    }

    let spec = hound::WavSpec {
        channels: 1,
        sample_rate: 16000,
        bits_per_sample: 16,
        sample_format: hound::SampleFormat::Int,
    };
    let mut writer = hound::WavWriter::create(output_path, spec)
        .map_err(|e| format!("Failed to create output WAV: {e}"))?;

    let mut total_samples: u64 = 0;
    for seg in segments {
        if !seg.exists() {
            continue;
        }
        if let Ok(mut reader) = hound::WavReader::open(seg) {
            for sample in reader.samples::<i16>().flatten() {
                let _ = writer.write_sample(sample);
                total_samples += 1;
            }
        }
    }

    writer.finalize().map_err(|e| format!("Failed to finalize WAV: {e}"))?;
    if total_samples == 0 {
        return Err("No audio data was recorded.".into());
    }
    Ok(total_samples as f64 / 16000.0)
}
