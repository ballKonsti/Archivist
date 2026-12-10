# Pinned Dependencies

| Dependency | Version / Tag | Source | Usage |
| :--- | :--- | :--- | :--- |
| `spdlog` | `v1.15.0` | `https://github.com/gabime/spdlog.git` | Structured logging (`core/`, `ui/`) |
| `tl::expected` | `v1.1.0` | `https://github.com/TartanLlama/expected.git` | Error propagation without exceptions |
| `nlohmann/json` | `v3.11.3` | `https://github.com/nlohmann/json.git` | Config, cache, Ollama JSON, RAG metadata |
| `googletest` | `v1.15.2` | `https://github.com/google/googletest.git` | Unit & integration tests (`ctest`) |
| `soxr` | system (`pkg-config`) | Arch `libsoxr` | 48 kHz → 16 kHz resampling (R1) |
| `miniaudio` | `0.11.21` | `third_party/miniaudio.h` | Audio capture & playback (R1) |
| `dr_wav` | `0.13.16` | `third_party/dr_wav.h` | WAV reading/writing (R1) |
| `whisper.cpp` | `v1.7.6` | `https://github.com/ggml-org/whisper.cpp.git` | Direct C API ASR + Silero VAD (R2) |
| `cpp-httplib` | `v0.18.3` | `third_party/httplib.h` | HF model downloads + Ollama HTTP (R2/R3) |
| `SDL3` | system / `release-3.2.8` | `sdl3` (`pkg-config` or FetchContent) | Window + OpenGL3 context (R4) |
| `Dear ImGui` | `v1.91.8` | `https://github.com/ocornut/imgui.git` | Immediate-mode GUI (R4) |
| `ImPlot` | `v0.16` | `https://github.com/epezent/implot.git` | 60fps waveform plotting (R4) |
| `SQLite3` + `sqlite-vec` | `3.47.2` / `v0.1.6` | `third_party/` | Local vector RAG index (R5) |
