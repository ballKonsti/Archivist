<div align="center">

<img src="assets/hero-banner.svg" alt="Archivist — Local-First Lecture Recorder & AI Note Synthesizer" width="100%" />

<br />

[![Tauri v2](https://img.shields.io/badge/Tauri-v2-24C8DB?style=for-the-badge&logo=tauri&logoColor=white)](https://v2.tauri.app/)
[![Rust](https://img.shields.io/badge/Rust-2021-orange?style=for-the-badge&logo=rust&logoColor=white)](https://www.rust-lang.org/)
[![Whisper.cpp](https://img.shields.io/badge/Whisper-whisper--rs-a855f7?style=for-the-badge)](https://github.com/ggerganov/whisper.cpp)
[![Ollama](https://img.shields.io/badge/Ollama-Local%20AI-10b981?style=for-the-badge)](https://ollama.com/)
[![Obsidian](https://img.shields.io/badge/Obsidian-Markdown%20Vault-7C3AED?style=for-the-badge&logo=obsidian&logoColor=white)](https://obsidian.md/)

**100% local, privacy-first lecture capture & study assistant.**  
Record classes, drop timestamped quick notes, transcribe speech with `whisper-rs`, and generate structured Obsidian Markdown notes with local Ollama AI—without a single cloud API call.

</div>

---

## Live Demo

<div align="center">
  <img src="assets/demo.gif" alt="Archivist Live Recording and AI Pipeline Demo" width="92%" />
  <br />
  <sub><i>Live 2x2 Bento UI: 16kHz audio waveform capture → 4-stage Whisper + Ollama AI pipeline → Obsidian Vault preview.</i></sub>
</div>

---

## How the Pipeline Works

<div align="center">
  <img src="assets/pipeline-flow.svg" alt="Archivist 4-Stage Local AI Pipeline" width="100%" />
</div>

1. **Capture (`recorder.rs`)** — Records 16 kHz mono WAV audio via `arecord` while computing real-time RMS levels for the live canvas waveform. Press <kbd>N</kbd> at any moment to drop timestamped quick notes.
2. **Transcribe (`transcriber.rs`)** — Runs native Rust `whisper-rs` (`ggml-small.bin` by default, auto-downloaded on first run) with Beam Search (`beam_size = 2`), subject-aware `initial_prompt`, and automatic language detection to produce a clean, timestamped transcript.
3. **AI Synthesis & Clarification (`analyzer.rs`)** — Automatically ensures `ollama serve` is running locally and synthesizes clean Obsidian Markdown (`> [!summary]` callouts, key concepts, review Q&A) with `qwen2.5:1.5b`. If anything in the transcript is ambiguous or garbled, **Archivist asks you back** in an interactive modal and refines the note with your answers.
4. **Archive (`obsidian.rs`)** — Writes the final `.md` note with YAML frontmatter, quick notes, and linked WAV audio directly into your Obsidian vault (`~/Obsidian/School/Lessons` by default) and refreshes the built-in Markdown previewer.

---

## Screenshots

<table>
  <tr>
    <td width="50%" align="center">
      <img src="assets/screenshot-recording.png" alt="Live Recording View" />
      <br />
      <b>01 · Live Lecture Recording</b><br />
      <sub>Real-time waveform, timestamped quick notes, and instant Obsidian vault browser.</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/screenshot-pipeline.png" alt="AI Pipeline Processing" />
      <br />
      <b>02 · 4-Stage Local AI Pipeline</b><br />
      <sub>Live progress stepper (Audio → Whisper → Ollama AI → Obsidian) with timestamped execution logs.</sub>
    </td>
  </tr>
  <tr>
    <td colspan="2" align="center">
      <img src="assets/screenshot-help.png" alt="Keyboard Shortcuts Modal" width="70%" />
      <br />
      <b>03 · Keyboard-First Command Palette (<kbd>?</kbd>)</b><br />
      <sub>Designed to be operated entirely from the keyboard during a lecture without touching the mouse.</sub>
    </td>
  </tr>
</table>

---

## Keyboard Shortcuts

| Key | Action | Description |
| :--- | :--- | :--- |
| <kbd>R</kbd> | **Record** | Start recording a new lecture (`16kHz` mono WAV) |
| <kbd>P</kbd> / <kbd>Space</kbd> | **Pause / Resume** | Pause or resume the active recording |
| <kbd>S</kbd> | **Stop & Analyze** | Stop recording and run Whisper + Ollama AI |
| <kbd>N</kbd> | **Quick Note** | Focus the quick-note input (<kbd>Enter</kbd> saves with timestamp) |
| <kbd>E</kbd> | **Subject / Teacher** | Edit lecture metadata (<kbd>Tab</kbd> switches fields) |
| <kbd>J</kbd> / <kbd>K</kbd> | **Navigate Vault** | Move up/down through Obsidian notes & audio files |
| <kbd>O</kbd> | **Process Audio** | Re-run the AI pipeline on a selected `.wav` file in the vault |
| <kbd>Tab</kbd> | **Switch Focus** | Toggle focus between the Vault list and Markdown preview |
| <kbd>F5</kbd> | **Refresh** | Reload the Obsidian vault file list |
| <kbd>?</kbd> | **Help** | Open or close the keyboard shortcuts overlay |
| <kbd>Q</kbd> | **Quit** | Close Archivist |

---

## Configuration

On first launch, Archivist creates `~/.config/school-notes/config.json` with sensible defaults:

```json
{
  "vault_path": "/home/ball/Obsidian/School",
  "lessons_subdir": "Lessons",
  "audio_subdir": "Audio",
  "whisper_model": "small",
  "cpu_threads": 6,
  "ollama_url": "http://127.0.0.1:11434",
  "ollama_model": "qwen2.5:1.5b",
  "language": "auto",
  "keep_audio": true
}
```

- **Whisper models** are stored in `~/.local/share/school-notes/models/` and downloaded automatically from `whisper.cpp` on Hugging Face if missing.
- **Ollama** is started automatically (`ollama serve`) if it isn't already running on `127.0.0.1:11434`.

---

## Project Structure

```text
archivist/
├── assets/                 # Animated SVGs, screenshots & demo GIF
├── dist/                   # Frontend (HTML5, CSS3 Bento Grid, Vanilla JS + Canvas)
│   ├── index.html
│   ├── styles.css
│   └── app.js
└── src-tauri/              # Rust + Tauri v2 backend
    ├── Cargo.toml
    ├── tauri.conf.json
    └── src/
        ├── lib.rs          # Tauri commands, app state & event loop
        ├── recorder.rs     # 16kHz WAV capture (arecord) & RMS metering
        ├── transcriber.rs  # whisper-rs integration & ggml model downloader
        ├── analyzer.rs     # Ollama LLM synthesis (single-pass & map-reduce)
        ├── obsidian.rs     # Vault initialization & Markdown note writer
        └── config.rs       # JSON config loader & paths
```

---

## Build & Run

### Prerequisites
- **Rust** (`cargo`) & **Tauri v2** system dependencies (`webkit2gtk-4.1`, `libayatana-appindicator`, etc.)
- **ALSA / PipeWire** (`arecord` for microphone capture)
- **Ollama** (`ollama` in `$PATH`)

### Run / Build
```bash
cd src-tauri
cargo build --release
./target/release/school-notes-tauri
```
