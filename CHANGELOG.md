# Changelog

## [0.1.0] - 2026-12-10

### R0 — Scaffold
- Initialized C++20 CMake project with `Release`, `Debug`, `ASan`, and `TSan` presets.
- Split `archivist_core` (zero GUI dependencies) from `archivist` CLI and `archivist-gui`.
- Added backward-compatible `~/.config/school-notes/config.json` loader/migrator.

### R1 — Audio Engine
- Implemented in-process 48 kHz mono `f32` capture via `miniaudio` with optional loopback.
- Added lock-free `SpscRingBuffer` feeding a `std::jthread` `dr_wav` writer, live RMS/peak + clipping detection, and `soxr` 48 kHz → 16 kHz resampling.
- Added `AudioPlayer::play_range` for snippet playback in clarification modals.

### R2 — Transcription
- Integrated `whisper.cpp` (`v1.7.6`) direct C API with `large-v3-turbo` `q5_0` default and Hugging Face downloader (`cpp-httplib`).
- Enabled Beam Search (`beam_size = 5`), temperature fallback (`0.0` + `0.2`), explicit `no_speech_thold`/`logprob_thold`/`entropy_thold`, and Silero VAD (`ggml-silero-v5.1.2.bin`).
- Added per-segment confidence scoring, token timestamps, and `<audio>.transcript.json` caching.

### R3 — Notes & Vault
- Implemented Ollama `/api/generate` integration with JSON Schema `format`, schema validation + repair retry, and `qwen3:8b` (`num_ctx = 16384`) defaults.
- Added token-aware chunking (`~6000` tokens, `~500` overlap) with MAP extraction and REDUCE structuring, quick-note anchoring, and clarification refinement.
- Added deterministic Obsidian Markdown renderer with `[mm:ss]` media fragments and `❓` markers.

### R4 — Native GUI
- Built Apple-dark 2×2 bento UI using SDL3 + Dear ImGui + ImPlot (`60 fps` waveform, pipeline stepper + logs, class notes, vault browser + Markdown preview, `?` help, clarification snippet modal).
- Enforced `io.WantTextInput` suppression for all global shortcuts.

### R5 — Context (Glossary, RAG, Slides)
- Added per-subject glossaries (`~/.config/school-notes/glossary/<subject>.txt`) with `~224` token hard cap and post-lecture term extraction + UI confirmation modal.
- Added local Vault RAG using Ollama `/api/embed` + `sqlite-vec` (`v0.1.6`), pruning non-existent files before emitting `[[wikilinks]]`.
- Added `C` slide capture (`grim` → `scrot` → `gdbus` portal) with `tesseract -l deu+eng` OCR injected into LLM context.

### R6 — Polish & Packaging
- Added `README.md`, `CHANGELOG.md`, `CPack` install/archive rules, sanitizer verification (`ASan`/`TSan`), and network endpoint audit.
