use futures_util::StreamExt;
use serde::{Deserialize, Serialize};
use std::process::{Command, Stdio};
use std::time::Duration;

const MAX_SINGLE_PASS_CHARS: usize = 18_000;

#[derive(Debug, Clone)]
pub struct LessonAnalysis {
    pub title: String,
    pub markdown_body: String,
    pub questions: Vec<String>,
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
            num_ctx: 12288,
            temperature: 0.2,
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

fn strip_code_fences(raw: &str) -> String {
    let trimmed = raw.trim();
    if let Some(rest) = trimmed.strip_prefix("```markdown").or_else(|| trimmed.strip_prefix("```md")).or_else(|| trimmed.strip_prefix("```")) {
        if let Some(inner) = rest.strip_suffix("```") {
            return inner.trim().to_string();
        }
    }
    trimmed.to_string()
}

fn clean_markdown(md: &str) -> String {
    let mut out: Vec<String> = Vec::new();
    let mut blank_run = 0usize;
    for line in md.lines() {
        let trimmed_end = line.trim_end();
        if trimmed_end.is_empty() {
            blank_run += 1;
            if blank_run <= 1 {
                out.push(String::new());
            }
        } else {
            blank_run = 0;
            out.push(trimmed_end.to_string());
        }
    }
    out.join("\n").trim().to_string()
}

fn extract_title_and_body(raw: &str, subject: &str, allow_questions: bool) -> LessonAnalysis {
    let unfenced = strip_code_fences(raw);
    let mut lines = unfenced.lines();
    let mut title = format!("{subject} Lesson");
    let mut body_lines: Vec<&str> = Vec::new();
    let mut questions: Vec<String> = Vec::new();
    let mut in_questions = false;

    if let Some(first) = lines.next() {
        let stripped = first.trim().trim_start_matches('#').trim_start_matches('*').trim();
        if stripped.to_uppercase().starts_with("TITLE:") {
            let candidate = stripped
                .split_once(':')
                .map(|(_, rhs)| rhs.trim().trim_matches('#').trim_matches('*').trim())
                .unwrap_or("");
            if !candidate.is_empty() {
                title = candidate.to_string();
            }
        } else {
            body_lines.push(first);
        }
    }

    for line in lines {
        let t = line.trim();
        if t.to_uppercase().starts_with("QUESTIONS:") {
            in_questions = true;
            let inline = t.split_once(':').map(|(_, r)| r.trim()).unwrap_or("");
            if allow_questions && !inline.is_empty() && !inline.eq_ignore_ascii_case("NONE") {
                questions.push(inline.trim_start_matches(['-', '*', ' ']).to_string());
            }
            continue;
        }
        if in_questions {
            if !allow_questions || t.is_empty() || t.eq_ignore_ascii_case("NONE") {
                continue;
            }
            let q = t
                .trim_start_matches(|c: char| c == '-' || c == '*' || c.is_ascii_digit() || c == '.' || c == ' ')
                .trim();
            if !q.is_empty() && !q.eq_ignore_ascii_case("NONE") && questions.len() < 3 {
                questions.push(q.to_string());
            }
        } else {
            body_lines.push(line);
        }
    }

    let markdown_body = clean_markdown(&body_lines.join("\n"));
    LessonAnalysis {
        title,
        markdown_body,
        questions,
    }
}

pub async fn analyze_transcript<F>(
    transcript_text: &str,
    subject: &str,
    language: &str,
    base_url: &str,
    model: &str,
    quick_notes_text: &str,
    sources_context: &str,
    clarifications: &[(String, String)],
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
        "You are an expert computer science / school tutor and note-taker. Write all output in {lang_hint}. \
        Transform raw classroom speech-to-text transcripts into accurate, concrete Obsidian Markdown study notes (Mitschrift). \
        IMPORTANT RULES:\n\
        1. The transcript comes from speech-to-text (Whisper) and may mishear technical terms (e.g. 'Parksen' -> 'Parsen', 'Regionärie' -> 'Dictionary', 'Lock-Datei' -> 'Log-Datei', 'Nummerwerk' -> 'enumerate()', 'Stream' -> 'String'). Silently repair obvious speech-to-text errors using context and the provided Reference Sources.\n\
        2. NEVER invent vague, circular, or filler definitions (e.g. NEVER write 'X is an element used in Software Engineering to process information'). Only explain what was actually taught and how it works in practice (code, steps, examples).\n\
        3. If a word or phrase is clearly garbled by speech-to-text and you CANNOT deduce what it means, DO NOT include a fake definition—ask the student about it in QUESTIONS: at the end.\n\
        4. Never wrap the entire output in markdown code fences."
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

    let sources_block = if sources_context.is_empty() {
        String::new()
    } else {
        format!(
            "\n\nReference Sources provided by the student (use these to verify technical terms, spelling, formulas, and enrich explanations where relevant to what the teacher covered):\n{sources_context}\n"
        )
    };

    let clarif_block = if clarifications.is_empty() {
        String::new()
    } else {
        let items = clarifications
            .iter()
            .map(|(q, a)| format!("- Q: {q}\n  A (from student): {a}"))
            .collect::<Vec<_>>()
            .join("\n");
        format!("\n\nStudent's clarifications for unclear parts:\n{items}\n")
    };

    let ask_instruction = if clarifications.is_empty() {
        "At the very end, ONLY if there are genuinely unclear, garbled speech-to-text words, unknown acronyms, or ambiguous references you want to ask the student about, add:\n\
        QUESTIONS:\n\
        - <short specific question 1>\n\
        (Max 3 questions. If everything is clear, write `QUESTIONS: NONE`.)"
    } else {
        "Incorporate the student's clarifications accurately into the notes. End with `QUESTIONS: NONE`."
    };

    let final_prompt = format!(
        "Subject: {subject}\nLanguage: {lang_hint}{notes_block}{sources_block}{clarif_block}\n\
        Output ONLY clean Obsidian Markdown (no surrounding ```markdown code block) starting with a first line (NO ### prefix):\n\
        TITLE: <short, specific topic title (max 8 words)>\n\n\
        Then include these clean sections (translate headings to match the lesson language if German):\n\
        > [!summary] Overview\n> (2-4 concrete sentences summarizing what the teacher actually explained or solved in this lesson)\n\n\
        ## Key Concepts & Workflow\n- **Concept / Step:** Concrete explanation, how it works, or code/regex pattern discussed (NO generic filler)\n\n\
        ## Homework & Deadlines\n- (Any homework, exams, or dates; if none, write `- None mentioned`)\n\n\
        ## Review Questions\n- 2-3 specific questions testing what was actually covered in class, each with a concise answer\n\n\
        {ask_instruction}\n\n\
        Lesson content:\n{working_text}"
    );

    on_status(format!("Generating Obsidian notes with {model}..."));
    let raw = ollama_generate(&client, base_url, model, &system_prompt, &final_prompt).await?;
    Ok(extract_title_and_body(&raw, subject, clarifications.is_empty()))
}
