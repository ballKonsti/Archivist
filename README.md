<p align="center">
  <img src="docs/banner.svg" alt="Archivist C++20 Banner" width="100%"/>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-20-0a84ff?style=flat-square" alt="C++20"/>
  <img src="https://img.shields.io/badge/UI-SDL3%20%2B%20ImGui%20%2B%20ImPlot-30d158?style=flat-square" alt="SDL3 + ImGui"/>
  <img src="https://img.shields.io/badge/ASR-whisper.cpp%20%2B%20Silero%20VAD-ff9f0a?style=flat-square" alt="whisper.cpp"/>
  <img src="https://img.shields.io/badge/RAG-SQLite3%20%2B%20sqlite--vec-bf5af2?style=flat-square" alt="sqlite-vec"/>
  <img src="https://img.shields.io/badge/Local-100%25%20Offline%20Pipeline-34c759?style=flat-square" alt="100% Local"/>
</p>

**Archivist** is a native C++20 lecture capture and study assistant built for **100% local execution**. It records audio in-process, filters silence with Silero VAD, transcribes directly through the `whisper.cpp` C API, extracts grounded German *Mitschriften* via Ollama JSON Schema structured outputs, and links related notes in your Obsidian Vault using `sqlite-vec`.

Zero Electron, zero Tauri, zero webview, and zero audio/process shell-outs (`arecord`, `pw-record`, `ffmpeg`, `kill`, and `which` are never invoked).

---

## Pipeline Overview

```mermaid
flowchart LR
    A["miniaudio (48 kHz mono f32 + loopback)"] --> B["SPSC RingBuffer -> dr_wav + soxr (16 kHz)"]
    B --> C["whisper.cpp C API (large-v3-turbo q5_0 + Silero VAD)"]
    C --> D["Token-Aware Chunker (6000 / 500 overlap)"]
    D --> E["Ollama MAP + REDUCE (qwen3:8b JSON Schema)"]
    F["Quick Notes + C Slide OCR (tesseract)"] --> E
    E --> G["Obsidian Markdown + [mm:ss] WAV links"]
    G --> H["sqlite-vec RAG -> [[Verwandte Themen]]"]
```

---

## Key Features

- **In-Process Audio Engine (`core/audio`)**: 48 kHz mono `f32` capture + optional loopback via `miniaudio`, lock-free SPSC ring buffer to `std::jthread` `dr_wav` writer, live RMS/peak + clipping detection, `soxr` 48 kHz → 16 kHz resampling, and range playback for audio snippet clarification.
- **High-Accuracy ASR (`core/transcribe`)**: Direct `whisper.cpp` (`v1.7.6`) integration with `large-v3-turbo-q5_0` default, German (`de`) default, Beam Search (`beam_size = 5`), temperature fallback (`0.0` + `0.2`), explicit `no_speech_thold`/`logprob_thold`/`entropy_thold`, Silero VAD (`ggml-silero-v5.1.2.bin`), per-segment confidence scoring, and `<audio>.transcript.json` caching.
- **Grounded Structured Notes (`core/notes`, `core/vault`)**: Token-aware chunking (~6000 tokens, ~500 overlap), faithful MAP extraction + REDUCE structuring using Ollama `/api/generate` JSON Schema `format` with automatic repair retry, quick-note timestamp anchoring, and deterministic Markdown rendering with `[mm:ss]` WAV media fragments and `❓` markers.
- **Context & Memory (`core/glossary`, `core/rag`, `core/slides`)**:
  - **Subject Glossaries**: `~/.config/school-notes/glossary/<subject>.txt` injected into Whisper `initial_prompt` (~224-token cap) with post-lecture term extraction & confirmation modal.
  - **Local Vault RAG**: Ollama `/api/embed` (`nomic-embed-text`) indexed in `<vault>/.archivist/rag.db` (`sqlite-vec`), pruning missing files so `[[wikilinks]]` only point to real notes.
  - **Slide Capture (`C`)**: Screenshot (`grim` → `scrot` → `gdbus` portal) + `tesseract -l deu+eng` OCR injected at its exact lecture timestamp.
- **Native Bento UI & Headless Core (`ui/`, `core/`)**: `archivist_core` has zero GUI dependencies (`archivist --headless` links no SDL3/OpenGL libs) and exposes an `extern "C"` ABI ([archivist_core.h](core/include/archivist/archivist_core.h)).

---

## Dependencies & Build

All dependencies are pinned in [CMakeLists.txt](CMakeLists.txt) and [DEPS.md](DEPS.md).

### System Packages (Arch Linux)
```bash
sudo pacman -S --needed cmake ninja pkgconf libsoxr sdl3 sqlite openssl
```
Optional runtime tools (graceful fallback when absent):
- `grim` or `scrot` for slide screenshots (`C`)
- `tesseract` + `tesseract-data-deu` + `tesseract-data-eng` for slide OCR

### Build, Test & Run
```bash
# Configure & build Release
cmake --preset Release
cmake --build --preset Release

# Run unit & integration tests (Release / ASan / TSan)
ctest --preset Release --output-on-failure
cmake --preset ASan && cmake --build --preset ASan --target archivist_tests && ctest --preset ASan --output-on-failure
cmake --preset TSan && cmake --build --preset TSan --target archivist_tests && ctest --preset TSan --output-on-failure

# Launch native GUI
./build/Release/archivist-gui

# Run headless CLI (zero GUI libs linked)
./build/Release/archivist --headless lecture.wav --out note.md --subject "Software Engineering"

# Create TGZ package
cd build/Release && cpack -G TGZ
```

---

## Keyboard Shortcuts (GUI)

Global shortcuts are automatically suppressed whenever any text input is active (`io.WantTextInput`).

| Key | Action |
| :--- | :--- |
| `R` | Start recording (48 kHz mono `f32`, optional loopback) |
| `P` / `Space` | Pause / Resume recording |
| `S` | Stop recording & run Whisper + Ollama pipeline |
| `C` | Capture slide screenshot + Tesseract OCR (`deu+eng`) |
| `N` | Focus Quick Note input |
| `E` | Edit Subject & Teacher metadata |
| `J` / `K` | Navigate Vault list or scroll Markdown preview |
| `O` | Transcribe & analyze selected `.wav` from Vault |
| `Tab` | Toggle Vault list / Preview focus |
| `F5` | Refresh Vault |
| `?` | Toggle Keyboard Shortcuts overlay |
| `Esc` | Close active modal / unfocus input |
| `Q` | Quit Archivist |

---

## Configuration

Reads and migrates `~/.config/school-notes/config.json`:

| Key | Default | Notes |
| :--- | :--- | :--- |
| `vault_path` | `$HOME/Obsidian/School` | Obsidian Vault root |
| `whisper_model` | `large-v3-turbo-q5_0` | Supports `small` fallback |
| `whisper_language` | `de` | Supports `"auto"` |
| `ollama_url` | `http://127.0.0.1:11434` | Local Ollama endpoint |
| `ollama_model` | `qwen3:8b` | 8B class structured output model |
| `ollama_num_ctx` | `16384` | Supports `32768` |
| `rag_embed_model` | `nomic-embed-text` | Local embedding model |
