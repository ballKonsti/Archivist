#include "archivist/transcribe.h"
#include "archivist/audio.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <httplib.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <sstream>
#include <whisper.h>

namespace archivist::transcribe {

namespace {

struct WhisperCtxDeleter {
    void operator()(whisper_context* ctx) const noexcept {
        if (ctx) {
            whisper_free(ctx);
        }
    }
};
using WhisperCtxPtr = std::unique_ptr<whisper_context, WhisperCtxDeleter>;

std::string to_lower_trim(std::string_view sv) {
    std::size_t a = 0;
    std::size_t b = sv.size();
    while (a < b && std::isspace(static_cast<unsigned char>(sv[a]))) {
        ++a;
    }
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) {
        --b;
    }
    std::string out;
    out.reserve(b - a);
    for (std::size_t i = a; i < b; ++i) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(sv[i]))));
    }
    return out;
}

std::string collapse_spaces(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    bool in_ws = true;
    for (char c : sv) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!in_ws) {
                out.push_back(' ');
                in_ws = true;
            }
        } else {
            out.push_back(c);
            in_ws = false;
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

tl::expected<std::filesystem::path, std::string> download_hf_file(
    const std::string& path_in_hf,
    const std::filesystem::path& dest_file,
    std::uint64_t min_bytes,
    const std::string& label,
    const ProgressCallback& on_progress) {
    std::error_code ec;
    if (dest_file.has_parent_path()) {
        std::filesystem::create_directories(dest_file.parent_path(), ec);
        if (ec) {
            return tl::unexpected("Failed to create models dir: " + ec.message());
        }
    }

    if (std::filesystem::exists(dest_file, ec) &&
        std::filesystem::file_size(dest_file, ec) > min_bytes) {
        return dest_file;
    }

    if (on_progress) {
        on_progress(5, "Downloading " + label + "...");
    }

    httplib::SSLClient cli("huggingface.co", 443);
    cli.set_follow_location(true);
    cli.set_connection_timeout(15, 0);
    cli.set_read_timeout(120, 0);

    const auto part_path = std::filesystem::path(dest_file.string() + ".part");
    std::ofstream ofs(part_path, std::ios::binary);
    if (!ofs) {
        return tl::unexpected("Failed to open temp file for download: " + part_path.string());
    }

    std::uint64_t downloaded = 0;
    auto res = cli.Get(
        path_in_hf,
        [&](const char* data, size_t len) {
            ofs.write(data, static_cast<std::streamsize>(len));
            downloaded += len;
            return static_cast<bool>(ofs);
        });

    ofs.close();

    if (!res || res->status < 200 || res->status >= 300) {
        std::filesystem::remove(part_path, ec);
        const int code = res ? res->status : 0;
        return tl::unexpected("Failed to download " + label + " (HTTP " + std::to_string(code) + ")");
    }

    std::filesystem::rename(part_path, dest_file, ec);
    if (ec) {
        return tl::unexpected("Failed to finalize model file: " + ec.message());
    }
    return dest_file;
}

} // namespace

std::string format_ts(double seconds) {
    const auto total = static_cast<std::uint64_t>(std::max(0.0, seconds));
    const auto mins = (total / 60) % 60;
    const auto secs = total % 60;
    const auto hours = total / 3600;
    char buf[32];
    if (hours > 0) {
        std::snprintf(buf, sizeof(buf), "%02llu:%02llu:%02llu",
            static_cast<unsigned long long>(hours),
            static_cast<unsigned long long>(mins),
            static_cast<unsigned long long>(secs));
    } else {
        std::snprintf(buf, sizeof(buf), "%02llu:%02llu",
            static_cast<unsigned long long>(mins),
            static_cast<unsigned long long>(secs));
    }
    return std::string(buf);
}

std::string format_timestamped_transcript(const std::vector<TranscriptSegment>& segments) {
    std::string out;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (i > 0) {
            out.push_back('\n');
        }
        out += "[" + format_ts(segments[i].start) + "] " + segments[i].text;
    }
    return out;
}

std::filesystem::path transcript_cache_path(const std::filesystem::path& audio_path) {
    return std::filesystem::path(audio_path.string() + ".transcript.json");
}

std::optional<TranscriptionResult> load_cached_transcript(const std::filesystem::path& audio_path) {
    const auto cache = transcript_cache_path(audio_path);
    std::ifstream ifs(cache);
    if (!ifs) {
        return std::nullopt;
    }
    try {
        nlohmann::json j;
        ifs >> j;
        TranscriptionResult res;
        res.language = j.value("language", "de");
        res.duration_sec = j.value("duration_sec", 0.0);
        res.full_text = j.value("full_text", "");
        if (j.contains("segments") && j["segments"].is_array()) {
            for (const auto& s : j["segments"]) {
                res.segments.push_back(TranscriptSegment{
                    .start = s.value("start", 0.0),
                    .end = s.value("end", 0.0),
                    .text = s.value("text", ""),
                    .no_speech_prob = s.value("no_speech_prob", 0.0f),
                    .confidence = s.value("confidence", 1.0f),
                });
            }
        }
        return res;
    } catch (...) {
        return std::nullopt;
    }
}

tl::expected<void, std::string> save_cached_transcript(
    const std::filesystem::path& audio_path,
    const TranscriptionResult& result) {
    const auto cache = transcript_cache_path(audio_path);
    nlohmann::json segs = nlohmann::json::array();
    for (const auto& s : result.segments) {
        segs.push_back({
            {"start", s.start},
            {"end", s.end},
            {"text", s.text},
            {"no_speech_prob", s.no_speech_prob},
            {"confidence", s.confidence},
        });
    }
    nlohmann::json j = {
        {"language", result.language},
        {"duration_sec", result.duration_sec},
        {"full_text", result.full_text},
        {"segments", std::move(segs)},
    };
    std::ofstream ofs(cache);
    if (!ofs) {
        return tl::unexpected("Failed to write transcript cache: " + cache.string());
    }
    ofs << j.dump(2) << '\n';
    return {};
}

tl::expected<std::filesystem::path, std::string> ensure_ggml_model(
    const std::string& model_name,
    const ProgressCallback& on_progress) {
    const std::string filename = "ggml-" + model_name + ".bin";
    const auto dest = Config::models_dir() / filename;
    const std::string hf_path = "/ggerganov/whisper.cpp/resolve/main/" + filename;
    return download_hf_file(hf_path, dest, 1'000'000, filename, on_progress);
}

tl::expected<std::filesystem::path, std::string> ensure_silero_vad_model(
    const ProgressCallback& on_progress) {
    const std::string filename = "ggml-silero-v5.1.2.bin";
    const auto dest = Config::models_dir() / filename;
    const std::string hf_path = "/ggml-org/whisper-vad/resolve/main/" + filename;
    return download_hf_file(hf_path, dest, 100'000, filename, on_progress);
}

bool is_silence_hallucination(const std::string& text) {
    const std::string low = to_lower_trim(text);
    return low.empty() ||
        low == "[blank_audio]" ||
        low == "[music]" ||
        low == "[applause]" ||
        low == "(inaudible)" ||
        low.find("untertitelung aufgrund der audioqualität nicht möglich") != std::string::npos ||
        low.find("vielen dank fürs zuschauen") != std::string::npos ||
        low == "thank you." ||
        low == "thank you";
}

bool is_repetitive_segment(const std::string& text, const std::string& prev_text) {
    if (!prev_text.empty() && to_lower_trim(text) == to_lower_trim(prev_text)) {
        return true;
    }
    std::istringstream iss(text);
    std::vector<std::string> words;
    for (std::string w; iss >> w;) {
        words.push_back(std::move(w));
    }
    if (words.size() >= 6) {
        const std::size_t half = words.size() / 2;
        if (std::equal(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(half),
                words.begin() + static_cast<std::ptrdiff_t>(half))) {
            return true;
        }
    }
    return false;
}

tl::expected<TranscriptionResult, std::string> transcribe_audio(
    const Config& cfg,
    const std::filesystem::path& audio_path,
    const std::string& initial_prompt,
    bool force_retranscribe,
    const ProgressCallback& on_progress) {
    if (!force_retranscribe) {
        if (auto cached = load_cached_transcript(audio_path)) {
            if (on_progress) {
                on_progress(100, "Loaded cached transcript.");
            }
            return *cached;
        }
    }

    auto loaded = audio::load_wav_mono_f32(audio_path, 16000);
    if (!loaded) {
        return tl::unexpected(loaded.error());
    }
    if (loaded->samples.empty()) {
        return tl::unexpected("Audio file contains no samples");
    }

    auto model_path = ensure_ggml_model(cfg.whisper_model, on_progress);
    if (!model_path) {
        return tl::unexpected(model_path.error());
    }

    auto vad_path = ensure_silero_vad_model(on_progress);

    if (on_progress) {
        on_progress(15, "Loading Whisper model...");
    }

    whisper_context_params cparams = whisper_context_default_params();
    WhisperCtxPtr ctx(whisper_init_from_file_with_params(model_path->c_str(), cparams));
    if (!ctx) {
        return tl::unexpected("Failed to initialize whisper_context from " + model_path->string());
    }

    whisper_full_params fp = whisper_full_default_params(WHISPER_SAMPLING_BEAM_SEARCH);
    fp.n_threads = std::max(1, cfg.cpu_threads);
    fp.beam_search.beam_size = 5;
    fp.beam_search.patience = -1.0f;
    fp.temperature = 0.0f;
    fp.temperature_inc = 0.2f;
    fp.no_speech_thold = 0.6f;
    fp.logprob_thold = -1.0f;
    fp.entropy_thold = 2.4f;
    fp.suppress_blank = true;
    fp.suppress_nst = true;
    fp.token_timestamps = true;
    fp.split_on_word = true;
    fp.print_special = false;
    fp.print_progress = false;
    fp.print_realtime = false;
    fp.print_timestamps = false;

    std::string vad_str;
    if (vad_path && std::filesystem::exists(*vad_path)) {
        vad_str = vad_path->string();
        fp.vad = true;
        fp.vad_model_path = vad_str.c_str();
        fp.vad_params = whisper_vad_default_params();
    }

    const bool auto_lang = cfg.language.empty() || cfg.language == "auto";
    fp.language = auto_lang ? nullptr : cfg.language.c_str();
    fp.initial_prompt = initial_prompt.empty() ? nullptr : initial_prompt.c_str();

    struct ProgressState {
        const ProgressCallback* cb = nullptr;
    };
    ProgressState pstate{on_progress ? &on_progress : nullptr};
    fp.progress_callback_user_data = &pstate;
    fp.progress_callback = [](whisper_context*, whisper_state*, int pct, void* ud) {
        auto* ps = static_cast<ProgressState*>(ud);
        if (ps && ps->cb && *ps->cb) {
            (*ps->cb)(pct, "Transcribing (" + std::to_string(pct) + "%)...");
        }
    };

    if (whisper_full(ctx.get(), fp, loaded->samples.data(), static_cast<int>(loaded->samples.size())) != 0) {
        return tl::unexpected("whisper_full failed");
    }

    const int n_seg = whisper_full_n_segments(ctx.get());
    std::vector<TranscriptSegment> segments;
    segments.reserve(static_cast<std::size_t>(std::max(0, n_seg)));

    for (int i = 0; i < n_seg; ++i) {
        const char* raw_c = whisper_full_get_segment_text(ctx.get(), i);
        if (!raw_c) {
            continue;
        }
        const std::string cleaned = collapse_spaces(raw_c);
        const float no_speech = whisper_full_get_segment_no_speech_prob(ctx.get(), i);
        if (is_silence_hallucination(cleaned) || no_speech > 0.75f) {
            continue;
        }
        const std::string prev = segments.empty() ? std::string{} : segments.back().text;
        const bool repetitive = is_repetitive_segment(cleaned, prev);
        const float base_conf = std::clamp(1.0f - no_speech, 0.0f, 1.0f);
        const float conf = repetitive ? base_conf * 0.35f : base_conf;

        const double t0 = static_cast<double>(whisper_full_get_segment_t0(ctx.get(), i)) / 100.0;
        const double t1 = static_cast<double>(whisper_full_get_segment_t1(ctx.get(), i)) / 100.0;

        segments.push_back(TranscriptSegment{
            .start = t0,
            .end = t1,
            .text = cleaned,
            .no_speech_prob = no_speech,
            .confidence = conf,
        });
    }

    std::string detected_lang = cfg.language;
    if (auto_lang) {
        const int lang_id = whisper_full_lang_id(ctx.get());
        const char* lstr = whisper_lang_str(lang_id);
        detected_lang = lstr ? lstr : "de";
    }

    std::string full_text;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (i > 0) {
            full_text.push_back(' ');
        }
        full_text += segments[i].text;
    }

    TranscriptionResult result{
        .language = detected_lang,
        .duration_sec = loaded->duration_sec,
        .segments = std::move(segments),
        .full_text = std::move(full_text),
    };

    if (cfg.keep_audio) {
        if (auto saved = save_cached_transcript(audio_path, result); !saved) {
            spdlog::warn("Could not save transcript cache: {}", saved.error());
        }
    }

    return result;
}

} // namespace archivist::transcribe
