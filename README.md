# Archivist (Native C++20)

100% local lecture pipeline: **miniaudio capture (48 kHz) → whisper.cpp (direct C API + Silero VAD) → Ollama (JSON-schema structured output) → Obsidian Markdown Vault**.

Zero Electron, zero Tauri, zero webview, and zero audio/process shell-outs (`arecord`/`pw-record`/`ffmpeg`/`kill`/`which` are never used).

## Architecture

- `core/` (`archivist_core`): Headless C++20 library with zero GUI dependencies and an `extern "C"` ABI (`archivist_core.h`).
- `ui/` (`archivist` CLI & `archivist-gui` SDL3 + Dear ImGui + ImPlot OpenGL3 native app).
- `tests/` (`archivist_tests`): GoogleTest suite (`ctest`).

## Dependencies

All dependencies are pinned in `CMakeLists.txt` and documented in [DEPS.md](DEPS.md).

System packages required on Arch Linux:
```bash
sudo pacman -S --needed cmake ninja pkgconf libsoxr sdl3 sqlite openssl
```
Optional runtime tools (graceful fallback when absent):
- `grim` / `scrot` / `gdbus` (portal) for slide screenshots (`C`)
- `tesseract` + `tesseract-data-deu` + `tesseract-data-eng` for slide OCR

## Build & Run

```bash
# Configure & build Release
cmake --preset Release
cmake --build --preset Release

# Run unit & integration tests
ctest --preset Release --output-on-failure

# Run native GUI
./build/Release/archivist-gui

# Run headless CLI (zero GUI libs linked)
./build/Release/archivist --headless lecture.wav --out note.md --subject "Software Engineering"
```

### Sanitizer Presets

```bash
cmake --preset ASan && cmake --build --preset ASan --target archivist_tests && ctest --preset ASan --output-on-failure
cmake --preset TSan && cmake --build --preset TSan --target archivist_tests && ctest --preset TSan --output-on-failure
```

### Packaging (CPack)

```bash
cd build/Release && cpack -G TGZ
```

## Keyboard Shortcuts (GUI)

Global shortcuts are automatically suppressed whenever any text input is active (`io.WantTextInput`).

| Key | Action |
| :--- | :--- |
| `R` | Start recording (48 kHz mono f32, optional loopback) |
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

## Configuration

Migrates and reads `~/.config/school-notes/config.json` with safe defaults:
- `vault_path`: `$HOME/Obsidian/School`
- `whisper_model`: `large-v3-turbo-q5_0` (`small` fallback for low RAM)
- `whisper_language`: `de` (`auto` supported)
- `ollama_model`: `qwen3:8b` (`http://127.0.0.1:11434`)
- `ollama_num_ctx`: `16384` (supports `32768`)
- `rag_embed_model`: `nomic-embed-text`
- Subject glossaries: `~/.config/school-notes/glossary/<subject>.txt`
- Local vector index: `<vault>/.archivist/rag.db` (`sqlite-vec`)
