use serde::{Deserialize, Serialize};
use std::fs;
use std::path::PathBuf;

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct Config {
    pub vault_path: String,
    pub lessons_subdir: String,
    pub audio_subdir: String,
    pub sources_subdir: String,
    pub whisper_model: String,
    pub cpu_threads: i32,
    pub ollama_url: String,
    pub ollama_model: String,
    pub language: String,
    pub keep_audio: bool,
}

impl Default for Config {
    fn default() -> Self {
        let home = dirs::home_dir().unwrap_or_else(|| PathBuf::from("/home/ball"));
        Self {
            vault_path: home.join("Obsidian").join("School").to_string_lossy().to_string(),
            lessons_subdir: "Lessons".to_string(),
            audio_subdir: "Audio".to_string(),
            sources_subdir: "Sources".to_string(),
            whisper_model: "small".to_string(),
            cpu_threads: 6,
            ollama_url: "http://127.0.0.1:11434".to_string(),
            ollama_model: "qwen2.5:1.5b".to_string(),
            language: "auto".to_string(),
            keep_audio: true,
        }
    }
}

impl Config {
    pub fn vault_dir(&self) -> PathBuf {
        PathBuf::from(&self.vault_path)
    }

    pub fn lessons_dir(&self) -> PathBuf {
        self.vault_dir().join(&self.lessons_subdir)
    }

    pub fn audio_dir(&self) -> PathBuf {
        self.vault_dir().join(&self.audio_subdir)
    }

    pub fn sources_dir(&self) -> PathBuf {
        self.vault_dir().join(&self.sources_subdir)
    }

    pub fn models_dir() -> PathBuf {
        dirs::data_local_dir()
            .unwrap_or_else(|| PathBuf::from("/tmp"))
            .join("school-notes")
            .join("models")
    }
}

pub fn config_file_path() -> PathBuf {
    dirs::config_dir()
        .unwrap_or_else(|| PathBuf::from("/tmp"))
        .join("school-notes")
        .join("config.json")
}

pub fn load_config() -> Config {
    let path = config_file_path();
    if !path.exists() {
        let cfg = Config::default();
        let _ = save_config(&cfg);
        return cfg;
    }
    match fs::read_to_string(&path) {
        Ok(raw) => serde_json::from_str::<Config>(&raw).unwrap_or_default(),
        Err(_) => Config::default(),
    }
}

pub fn save_config(cfg: &Config) -> Result<(), String> {
    let path = config_file_path();
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| e.to_string())?;
    }
    let json = serde_json::to_string_pretty(cfg).map_err(|e| e.to_string())?;
    fs::write(path, format!("{json}\n")).map_err(|e| e.to_string())
}
