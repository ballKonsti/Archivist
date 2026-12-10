use crate::config::Config;
use serde::Serialize;
use std::fs;
use std::path::Path;
use std::process::Command;

#[derive(Debug, Clone, Serialize)]
pub struct SourceItem {
    pub name: String,
    pub path: String,
    pub kind: String,
    pub char_count: usize,
    pub enabled: bool,
}

fn is_supported_ext(ext: &str) -> bool {
    matches!(
        ext,
        "pdf"
            | "md"
            | "txt"
            | "csv"
            | "json"
            | "tex"
            | "py"
            | "rs"
            | "js"
            | "ts"
            | "html"
            | "css"
            | "yaml"
            | "yml"
            | "toml"
    )
}

pub fn extract_text_from_file(path: &Path) -> Result<String, String> {
    if !path.exists() {
        return Err(format!("Source file not found: {}", path.display()));
    }
    let ext = path
        .extension()
        .and_then(|e| e.to_str())
        .unwrap_or("")
        .to_lowercase();

    if ext == "pdf" {
        let output = Command::new("pdftotext")
            .arg("-layout")
            .arg(path)
            .arg("-")
            .output()
            .map_err(|e| format!("Failed to run pdftotext: {e}"))?;

        if !output.status.success() {
            let err = String::from_utf8_lossy(&output.stderr);
            return Err(format!("pdftotext failed for {}: {err}", path.display()));
        }
        return Ok(String::from_utf8_lossy(&output.stdout).to_string());
    }

    let bytes = fs::read(path).map_err(|e| format!("Failed to read {}: {e}", path.display()))?;
    Ok(String::from_utf8_lossy(&bytes).to_string())
}

pub fn inspect_source_file(path: &Path, enabled: bool) -> Result<SourceItem, String> {
    let text = extract_text_from_file(path)?;
    let name = path
        .file_name()
        .and_then(|n| n.to_str())
        .unwrap_or("source")
        .to_string();
    let kind = path
        .extension()
        .and_then(|e| e.to_str())
        .unwrap_or("txt")
        .to_uppercase();
    let char_count = text.chars().count();

    Ok(SourceItem {
        name,
        path: path.to_string_lossy().to_string(),
        kind,
        char_count,
        enabled,
    })
}

pub fn scan_vault_sources(cfg: &Config) -> Vec<SourceItem> {
    let dir = cfg.sources_dir();
    let _ = fs::create_dir_all(&dir);
    let mut items = Vec::new();
    collect_sources_recursive(&dir, &mut items);
    items.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
    items
}

fn collect_sources_recursive(dir: &Path, out: &mut Vec<SourceItem>) {
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            collect_sources_recursive(&path, out);
        } else {
            let ext = path
                .extension()
                .and_then(|e| e.to_str())
                .unwrap_or("")
                .to_lowercase();
            if is_supported_ext(&ext) {
                if let Ok(item) = inspect_source_file(&path, true) {
                    out.push(item);
                }
            }
        }
    }
}

pub fn load_sources_for_context(paths: &[String], max_total_chars: usize) -> (String, Vec<String>) {
    if paths.is_empty() || max_total_chars == 0 {
        return (String::new(), Vec::new());
    }

    let per_source_budget = (max_total_chars / paths.len()).max(800);
    let mut sections = Vec::new();
    let mut used_names = Vec::new();
    let mut total_used = 0usize;

    for raw_path in paths {
        if total_used >= max_total_chars {
            break;
        }
        let path = Path::new(raw_path);
        let Ok(raw_text) = extract_text_from_file(path) else {
            continue;
        };
        let cleaned: String = raw_text
            .lines()
            .map(str::trim_end)
            .filter(|l| !l.trim().is_empty())
            .collect::<Vec<_>>()
            .join("\n");

        if cleaned.is_empty() {
            continue;
        }

        let remaining = max_total_chars.saturating_sub(total_used);
        let limit = per_source_budget.min(remaining);
        let excerpt: String = cleaned.chars().take(limit).collect();
        let truncated = cleaned.chars().count() > limit;

        let name = path
            .file_name()
            .and_then(|n| n.to_str())
            .unwrap_or(raw_path)
            .to_string();

        total_used += excerpt.chars().count();
        used_names.push(name.clone());

        let suffix = if truncated { "\n[...truncated]" } else { "" };
        sections.push(format!("### Source: {name}\n{excerpt}{suffix}"));
    }

    (sections.join("\n\n"), used_names)
}

pub fn pick_source_files_dialog() -> Result<Vec<String>, String> {
    let output = Command::new("zenity")
        .args([
            "--file-selection",
            "--multiple",
            "--separator=\n",
            "--title=Select Reference Sources for Archivist",
        ])
        .output()
        .map_err(|e| format!("Failed to open file picker (zenity): {e}"))?;

    if !output.status.success() {
        return Ok(Vec::new());
    }

    let stdout = String::from_utf8_lossy(&output.stdout);
    Ok(stdout
        .lines()
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .map(ToString::to_string)
        .collect())
}
