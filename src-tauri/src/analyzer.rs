use futures_util::StreamExt;
use serde::{Deserialize, Serialize};
use std::process::{Command, Stdio};
use std::time::Duration;

const MAX_SINGLE_PASS_CHARS: usize = 18_000;

#[derive(Debug, Clone)]
pub struct LessonAnalysis {
    pub title: String,
    pub markdown_body: String,
}

#[derive(Deserialize)]
struct TagsResponse {
    models: Option<Vec<TagModel>>,
}

#[derive(Deserialize)]
struct TagModel {
    name: String,
}

#[derive(Serialize)]
struct GenerateRequest<'a> {
    model: &'a str,
    system: &'a str,
    prompt: &'a str,
    stream: bool,
    options: GenerateOptions,
}

#[derive(Serialize)]
struct GenerateOptions {
    num_ctx: u32,
    temperature: f32,
}

#[derive(Deserialize)]
struct GenerateResponse {
    response: Option<String>,
}

async fn is_ollama_running(client: &reqwest::Client, base_url: &str) -> bool {
    client
        .get(format!("{base_url}/api/tags"))
        .timeout(Duration::from_secs(2))
        .send()
        .await
        .map(|r| r.status().is_success())
        .unwrap_or(false)
}

pub async fn ensure_ollama_running<F>(
    client: &reqwest::Client,
    base_url: &str,
    mut on_status: F,
) -> Result<(), String>
where
    F: FnMut(String),
{
    if is_ollama_running(client, base_url).await {
        return Ok(());
    }

    on_status("Starting local Ollama server...".into());
    Command::new("ollama")
        .arg("serve")
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|e| format!("Failed to start Ollama: {e}"))?;

    for _ in 0..25 {
        if is_ollama_running(client, base_url).await {
            return Ok(());
        }
        tokio::time::sleep(Duration::from_millis(400)).await;
    }

    Err(format!("Timed out waiting for Ollama at {base_url}."))
}

pub async fn ensure_model_available<F>(
    client: &reqwest::Client,
    base_url: &str,
    model: &str,
    mut on_status: F,
) -> Result<(), String>
where
    F: FnMut(String),
{
    let tags: TagsResponse = client
        .get(format!("{base_url}/api/tags"))
        .send()
        .await
        .map_err(|e| e.to_string())?
        .json()
        .await
        .map_err(|e| e.to_string())?;

    let models = tags.models.unwrap_or_default();
    let exists = models
        .iter()
        .any(|m| m.name == model || m.name == format!("{model}:latest"));
    if exists {
        return Ok(());
    }

    on_status(format!("Pulling local AI model '{model}'..."));
    let resp = client
        .post(format!("{base_url}/api/pull"))
        .json(&serde_json::json!({ "name": model, "stream": true }))
        .send()
        .await
        .map_err(|e| e.to_string())?;

    let mut stream = resp.bytes_stream();
    while let Some(chunk) = stream.next().await {
        if let Ok(bytes) = chunk {
            let text = String::from_utf8_lossy(&bytes);
            for line in text.lines() {
                if let Ok(val) = serde_json::from_str::<serde_json::Value>(line) {
                    if let Some(status) = val.get("status").and_then(|s| s.as_str()) {
                        on_status(format!("{model}: {status}"));
                    }
                }
            }
        }
    }
    Ok(())
}

async fn ollama_generate(
    client: &reqwest::Client,
    base_url: &str,
    model: &str,
    system_prompt: &str,
    user_prompt: &str,
) -> Result<String, String> {
    let req = GenerateRequest {
        model,
        system: system_prompt,
        prompt: user_prompt,
        stream: false,
        options: GenerateOptions {
            num_ctx: 8192,
            temperature: 0.3,
        },
    };

    let resp = client
        .post(format!("{base_url}/api/generate"))
        .timeout(Duration::from_secs(300))
        .json(&req)
        .send()
        .await
        .map_err(|e| format!("Ollama request failed: {e}"))?;

    if !resp.status().is_success() {
        return Err(format!("Ollama returned HTTP {}", resp.status()));
    }

    let parsed: GenerateResponse = resp.json().await.map_err(|e| e.to_string())?;
    Ok(parsed.response.unwrap_or_default().trim().to_string())
}

fn chunk_text(text: &str, max_chars: usize) -> Vec<String> {
    if text.len() <= max_chars {
        return vec![text.to_string()];
    }
    let mut chunks = Vec::new();
    let mut start = 0;
    while start < text.len() {
        let mut end = (start + max_chars).min(text.len());
        while end < text.len() && !text.is_char_boundary(end) {
            end -= 1;
        }
        if end < text.len() {
            if let Some(rel) = text[start..end].rfind(". ") {
                end = start + rel + 1;
            } else if let Some(rel) = text[start..end].rfind(' ') {
                end = start + rel + 1;
            }
        }
        let slice = text[start..end].trim();
        if !slice.is_empty() {
            chunks.push(slice.to_string());
        }
        start = end;
    }
    chunks
}

fn extract_title_and_body(raw: &str, subject: &str) -> LessonAnalysis {
    let mut lines = raw.lines();
    let mut title = format!("{subject} Lesson");
    let mut body_lines: Vec<&str> = Vec::new();

    if let Some(first) = lines.next() {
        let trimmed = first.trim();
        if trimmed.to_uppercase().starts_with("TITLE:") {
            let candidate = trimmed
                .split_once(':')
                .map(|(_, rhs)| rhs.trim().trim_matches('#').trim())
                .unwrap_or("");
            if !candidate.is_empty() {
                title = candidate.to_string();
            }
        } else {
            body_lines.push(first);
        }
    }
    body_lines.extend(lines);
    let markdown_body = body_lines.join("\n").trim_start_matches('\n').to_string();
    LessonAnalysis {
        title,
        markdown_body,
    }
}

pub async fn analyze_transcript<F>(
    transcript_text: &str,
    subject: &str,
    language: &str,
    base_url: &str,
    model: &str,
    quick_notes_text: &str,
    mut on_status: F,
) -> Result<LessonAnalysis, String>
where
    F: FnMut(String),
{
    let client = reqwest::Client::new();
    ensure_ollama_running(&client, base_url, &mut on_status).await?;
    ensure_model_available(&client, base_url, model, &mut on_status).await?;

    let lang_hint = if language.starts_with("de") {
        "German (Deutsch)".to_string()
    } else if language.starts_with("en") {
        "English".to_string()
    } else {
        "the same language as the transcript (German or English)".to_string()
    };

    let system_prompt = format!(
        "You are an expert student assistant. Write all output in {lang_hint}. \
        Your job is to analyze a raw classroom audio transcript, figure out clearly what the teacher explained, \
        and produce clean, well-structured Obsidian Markdown study notes. \
        Be accurate to what the teacher actually said, fix speech-to-text typos, and add helpful extra study notes \
        (definitions, examples, or review questions) to make the notes great for studying."
    );

    let working_text = if transcript_text.len() > MAX_SINGLE_PASS_CHARS {
        let chunks = chunk_text(transcript_text, MAX_SINGLE_PASS_CHARS);
        let total = chunks.len();
        let mut summaries = Vec::with_capacity(total);
        for (i, chunk) in chunks.iter().enumerate() {
            on_status(format!("Analyzing part {}/{total} with {model}...", i + 1));
            let prompt = format!(
                "Subject: {subject}\nPart {} of {total} of the lesson transcript.\n\
                Extract all key explanations, facts, formulas, definitions, homework, and dates mentioned by the teacher.\n\n\
                Transcript:\n{chunk}",
                i + 1
            );
            summaries.push(
                ollama_generate(&client, base_url, model, &system_prompt, &prompt).await?,
            );
        }
        summaries.join("\n\n---\n\n")
    } else {
        transcript_text.to_string()
    };

    let notes_block = if quick_notes_text.is_empty() {
        String::new()
    } else {
        format!("\n\nStudent's quick notes taken during class:\n{quick_notes_text}\n")
    };

    let final_prompt = format!(
        "Subject: {subject}\nLanguage: {lang_hint}{notes_block}\n\
        Based on the lesson transcript below, output ONLY clean Markdown starting with a first line:\n\
        TITLE: <short, specific topic title (max 8 words)>\n\n\
        Then include these exact sections (translate headings to match the lesson language if German):\n\
        ## Summary\n(3-5 sentences summarizing what the lesson was about)\n\n\
        ## What the Teacher Explained (Key Points)\n(Clear bullet points and sub-bullets of the main concepts, facts, and examples the teacher taught)\n\n\
        ## Homework, Deadlines & Tasks\n(Any homework, exams, dates, or instructions mentioned; if none were mentioned, write 'None mentioned')\n\n\
        ## Study Notes & Extra Explanations\n(Helpful extra study notes, key definitions, and 2-3 short review questions with answers to help study this topic)\n\n\
        Lesson content:\n{working_text}"
    );

    on_status(format!("Generating Obsidian notes with {model}..."));
    let raw = ollama_generate(&client, base_url, model, &system_prompt, &final_prompt).await?;
    Ok(extract_title_and_body(&raw, subject))
}
