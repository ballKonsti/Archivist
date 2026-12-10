#include "archivist/audio.h"
#include "archivist/config.h"
#include "archivist/glossary.h"
#include "archivist/notes.h"
#include "archivist/rag.h"
#include "archivist/slides.h"
#include "archivist/transcribe.h"
#include "archivist/vault.h"
#include "archivist_ui/webview_html.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <gtk/gtk.h>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <webkit/webkit.h>

namespace {

std::string now_hms() {
    const std::time_t t = std::time(nullptr);
    std::tm tm_val{};
    localtime_r(&t, &tm_val);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return std::string(buf);
}

std::string timestamp_slug() {
    const std::time_t t = std::time(nullptr);
    std::tm tm_val{};
    localtime_r(&t, &tm_val);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d_%02d-%02d-%02d",
        tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
        tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return std::string(buf);
}

std::string sanitize_slug(std::string_view s) {
    std::string out;
    for (unsigned char ch : s) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') {
            out.push_back(static_cast<char>(ch));
        } else if (ch == ' ' && !out.empty() && out.back() != '_') {
            out.push_back('_');
        }
    }
    return out.empty() ? "General" : out;
}

struct WebApp {
    archivist::Config cfg;
    GtkApplication* gtk_app = nullptr;
    GtkWidget* window = nullptr;
    WebKitWebView* webview = nullptr;

    archivist::audio::AudioRecorder recorder;
    archivist::audio::AudioPlayer player;

    std::string rec_state = "idle";
    std::vector<archivist::notes::QuickNote> quick_notes;
    std::vector<archivist::slides::SlideCapture> captured_slides;
    std::vector<archivist::vault::VaultEntry> vault_items;
    int selected_idx = 0;

    std::mutex mu;
    std::vector<std::string> logs;
    std::string pipe_stage = "Idle";
    double pipe_progress = 0.0;
    int pipe_step = 0;

    std::filesystem::path pending_audio_path;
    std::filesystem::path pending_note_path;
    archivist::transcribe::TranscriptionResult pending_tx;
    std::string pending_working_text;
    std::string pending_subject;
    std::string pending_teacher;
    std::vector<archivist::notes::QuickNote> pending_qnotes;
    std::vector<std::string> pending_related;

    struct ClarPending {
        std::string question;
        std::string ts;
        double start_sec = 0.0;
        double end_sec = 0.0;
    };
    std::vector<ClarPending> pending_clarifications;
    std::vector<std::string> pending_glossary;

    std::jthread worker;

    ~WebApp() {
        player.stop();
        if (worker.joinable()) {
            worker.request_stop();
            worker.join();
        }
    }

    void push_patch(const nlohmann::json& patch) {
        struct Payload {
            WebApp* self;
            std::string script;
        };
        auto* p = new Payload{this, "window.archivistUpdate(" + patch.dump() + ");"};
        g_idle_add([](gpointer data) -> gboolean {
            auto* pl = static_cast<Payload*>(data);
            if (pl->self->webview && WEBKIT_IS_WEB_VIEW(pl->self->webview)) {
                webkit_web_view_evaluate_javascript(
                    pl->self->webview, pl->script.c_str(), -1, nullptr, nullptr, nullptr, nullptr, nullptr);
            }
            delete pl;
            return G_SOURCE_REMOVE;
        }, p);
    }

    void add_log(const std::string& msg) {
        nlohmann::json copy;
        {
            std::lock_guard lock(mu);
            logs.push_back(now_hms() + "  " + msg);
            if (logs.size() > 150) logs.erase(logs.begin());
            copy = logs;
        }
        push_patch({{"logs", std::move(copy)}});
    }

    std::string read_preview() const {
        if (selected_idx < 0 || selected_idx >= static_cast<int>(vault_items.size())) return {};
        const auto& item = vault_items[static_cast<std::size_t>(selected_idx)];
        if (item.kind == "audio") {
            return "# Audio Recording\n\n`" + std::filesystem::path(item.path).filename().string() +
                   "`\n\nPress **O** or click **Process WAV** to transcribe and generate notes.";
        }
        std::ifstream ifs(item.path);
        if (!ifs) return {};
        return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    }

    void sync_vault(bool select_first) {
        vault_items = archivist::vault::list_vault_entries(cfg);
        if (select_first || selected_idx >= static_cast<int>(vault_items.size())) {
            selected_idx = 0;
        }
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& e : vault_items) {
            arr.push_back({{"name", e.name}, {"kind", e.kind}});
        }
        push_patch({
            {"vault", arr},
            {"selected_idx", selected_idx},
            {"preview_markdown", read_preview()},
        });
    }

    void sync_notes_and_slides() {
        nlohmann::json qarr = nlohmann::json::array();
        for (const auto& q : quick_notes) {
            qarr.push_back({{"ts", archivist::transcribe::format_ts(q.timestamp_sec)}, {"text", q.text}});
        }
        nlohmann::json sarr = nlohmann::json::array();
        for (const auto& s : captured_slides) {
            const std::string prev = s.ocr_text.empty() ? s.filename : (s.filename + ": " + s.ocr_text.substr(0, 90));
            sarr.push_back({{"ts", archivist::transcribe::format_ts(s.timestamp_sec)}, {"preview", prev}});
        }
        push_patch({{"notes", qarr}, {"slides", sarr}});
    }

    void run_pipeline_async(
        std::filesystem::path audio_path,
        std::string subject,
        std::string teacher,
        std::vector<archivist::notes::QuickNote> qnotes,
        std::vector<archivist::slides::SlideCapture> slides) {
        if (worker.joinable()) {
            worker.request_stop();
            worker.join();
        }
        worker = std::jthread([this, audio_path = std::move(audio_path), subject = std::move(subject),
                               teacher = std::move(teacher), qnotes = std::move(qnotes),
                               slides = std::move(slides)](std::stop_token) {
            rec_state = "processing";
            push_patch({{"rec_state", "processing"}, {"pipe_step", 2}, {"pipe_progress", 0.25}, {"pipe_stage", "Whisper ASR..."}});

            const std::string prompt = archivist::glossary::build_whisper_initial_prompt(subject, teacher);
            auto tx = archivist::transcribe::transcribe_audio(
                cfg, audio_path, prompt, false,
                [this](int pct, const std::string& st) {
                    push_patch({
                        {"pipe_progress", 0.25 + (static_cast<double>(pct) / 100.0) * 0.35},
                        {"pipe_stage", st},
                    });
                });
            if (!tx) {
                add_log("Whisper error: " + tx.error());
                rec_state = "idle";
                push_patch({{"rec_state", "idle"}, {"pipe_stage", "Error"}});
                return;
            }

            push_patch({{"pipe_step", 3}, {"pipe_progress", 0.65}, {"pipe_stage", "Ollama " + cfg.ollama_model + "..."}});
            const std::string slides_ctx = archivist::slides::format_slides_context(slides);
            auto analysis = archivist::notes::analyze_segments(
                cfg, tx->segments, subject, tx->language, qnotes, slides_ctx,
                [this](const std::string& msg) {
                    add_log(msg);
                    push_patch({{"pipe_progress", 0.78}, {"pipe_stage", msg}});
                });
            if (!analysis) {
                add_log("Ollama error: " + analysis.error());
                rec_state = "idle";
                push_patch({{"rec_state", "idle"}, {"pipe_stage", "Error"}});
                return;
            }

            push_patch({{"pipe_step", 4}, {"pipe_progress", 0.90}, {"pipe_stage", "Vault RAG & Markdown..."}});
            auto written = archivist::vault::write_obsidian_note(cfg, *analysis, *tx, subject, teacher, audio_path, qnotes);
            if (!written) {
                add_log("Vault error: " + written.error());
                rec_state = "idle";
                push_patch({{"rec_state", "idle"}});
                return;
            }

            auto related = archivist::rag::find_related_and_index(cfg, *written, analysis->title, analysis->structured.summary);
            if (!related.empty()) {
                auto updated = archivist::vault::write_obsidian_note(
                    cfg, *analysis, *tx, subject, teacher, audio_path, qnotes, related, *written);
                if (updated) written = *updated;
            }

            auto candidate_terms = archivist::notes::extract_candidate_glossary_terms(
                cfg, subject, analysis->structured.summary, archivist::glossary::load_glossary_terms(subject));

            {
                std::lock_guard lock(mu);
                pending_note_path = *written;
                pending_audio_path = audio_path;
                pending_tx = *tx;
                pending_working_text = analysis->working_text;
                pending_subject = subject;
                pending_teacher = teacher;
                pending_qnotes = qnotes;
                pending_related = std::move(related);
                pending_clarifications.clear();
                for (const auto& q : analysis->questions) {
                    const auto sec = q.ts ? archivist::notes::parse_ts_to_seconds(*q.ts) : std::nullopt;
                    pending_clarifications.push_back({
                        q.question,
                        q.ts.value_or(""),
                        sec ? std::max(0.0, *sec - 4.0) : 0.0,
                        sec ? (*sec + 8.0) : 12.0,
                    });
                }
                pending_glossary = std::move(candidate_terms);
            }

            rec_state = "idle";
            add_log("Saved " + written->filename().string());
            sync_vault(true);

            nlohmann::json done = {
                {"rec_state", "idle"},
                {"pipe_step", 5},
                {"pipe_progress", 1.0},
                {"pipe_stage", "Done"},
            };
            if (!pending_clarifications.empty()) {
                nlohmann::json carr = nlohmann::json::array();
                for (const auto& c : pending_clarifications) {
                    carr.push_back({{"question", c.question}, {"ts", c.ts}});
                }
                done["clarifications"] = carr;
            } else if (!pending_glossary.empty()) {
                done["glossary_terms"] = pending_glossary;
            }
            push_patch(done);
        });
    }

    void handle_command(const nlohmann::json& msg) {
        const std::string cmd = msg.value("cmd", "");
        if (cmd == "init") {
            add_log("Archivist ready (" + cfg.whisper_model + " · " + cfg.ollama_model + ")");
            push_patch({{"model_summary", cfg.whisper_model + " · " + cfg.ollama_model}});
            sync_vault(true);
            sync_notes_and_slides();
        } else if (cmd == "start_rec") {
            if (rec_state != "idle") return;
            quick_notes.clear();
            captured_slides.clear();
            sync_notes_and_slides();
            const auto tmp_wav = std::filesystem::temp_directory_path() / ("archivist_rec_" + timestamp_slug() + ".wav");
            auto res = recorder.start(tmp_wav, cfg.input_device, !cfg.loopback_device.empty());
            if (!res) {
                add_log("Record error: " + res.error());
                return;
            }
            pending_audio_path = tmp_wav;
            rec_state = "recording";
            add_log("Recording started (48 kHz).");
            push_patch({{"rec_state", "recording"}, {"pipe_step", 1}, {"pipe_progress", 0.12}, {"pipe_stage", "Recording..."}});
        } else if (cmd == "toggle_pause") {
            if (rec_state == "recording") {
                recorder.set_paused(true);
                rec_state = "paused";
                push_patch({{"rec_state", "paused"}});
            } else if (rec_state == "paused") {
                recorder.set_paused(false);
                rec_state = "recording";
                push_patch({{"rec_state", "recording"}});
            }
        } else if (cmd == "stop_analyze") {
            if (rec_state != "recording" && rec_state != "paused") return;
            auto stopped = recorder.stop();
            if (!stopped) {
                rec_state = "idle";
                add_log("Stop error: " + stopped.error());
                return;
            }
            std::string subj = msg.value("subject", "General");
            if (subj.empty()) subj = "General";
            const std::string tchr = msg.value("teacher", "");
            const auto final_wav = cfg.audio_dir() / (timestamp_slug() + "_" + sanitize_slug(subj) + ".wav");
            std::error_code ec;
            std::filesystem::create_directories(final_wav.parent_path(), ec);
            std::filesystem::rename(pending_audio_path, final_wav, ec);
            if (ec) {
                std::filesystem::copy_file(pending_audio_path, final_wav, std::filesystem::copy_options::overwrite_existing, ec);
                std::filesystem::remove(pending_audio_path, ec);
            }
            run_pipeline_async(final_wav, subj, tchr, quick_notes, captured_slides);
        } else if (cmd == "capture_slide") {
            const double elapsed = recorder.metrics().elapsed_sec;
            auto res = archivist::slides::capture_slide_screenshot(cfg, elapsed, captured_slides.size() + 1);
            if (!res) {
                add_log("Slide error: " + res.error());
                return;
            }
            captured_slides.push_back(*res);
            add_log("Captured slide " + res->filename);
            sync_notes_and_slides();
        } else if (cmd == "add_quick_note") {
            const std::string text = msg.value("text", "");
            if (!text.empty()) {
                quick_notes.push_back({recorder.metrics().elapsed_sec, text});
                sync_notes_and_slides();
            }
        } else if (cmd == "refresh_vault") {
            sync_vault(false);
        } else if (cmd == "select_vault") {
            const int idx = msg.value("index", 0);
            if (idx >= 0 && idx < static_cast<int>(vault_items.size())) {
                selected_idx = idx;
                push_patch({{"selected_idx", selected_idx}, {"preview_markdown", read_preview()}});
            }
        } else if (cmd == "nav_vault") {
            const int delta = msg.value("delta", 0);
            if (!vault_items.empty()) {
                selected_idx = std::clamp(selected_idx + delta, 0, static_cast<int>(vault_items.size()) - 1);
                push_patch({{"selected_idx", selected_idx}, {"preview_markdown", read_preview()}});
            }
        } else if (cmd == "process_wav") {
            if (rec_state != "idle") return;
            if (selected_idx < 0 || selected_idx >= static_cast<int>(vault_items.size())) return;
            const auto& item = vault_items[static_cast<std::size_t>(selected_idx)];
            if (item.kind != "audio") {
                add_log("Select a WAV recording in the Vault list first.");
                return;
            }
            std::string subj = msg.value("subject", "General");
            if (subj.empty()) subj = "General";
            run_pipeline_async(item.path, subj, msg.value("teacher", ""), {}, {});
        } else if (cmd == "play_snippet") {
            const int idx = msg.value("index", 0);
            if (idx >= 0 && idx < static_cast<int>(pending_clarifications.size()) &&
                std::filesystem::exists(pending_audio_path)) {
                const auto& c = pending_clarifications[static_cast<std::size_t>(idx)];
                (void)player.play_range(pending_audio_path, c.start_sec, c.end_sec);
            }
        } else if (cmd == "stop_audio") {
            player.stop();
        } else if (cmd == "submit_clarifications") {
            player.stop();
            std::vector<std::pair<std::string, std::string>> pairs;
            if (msg.contains("answers") && msg["answers"].is_array()) {
                for (std::size_t i = 0; i < pending_clarifications.size() && i < msg["answers"].size(); ++i) {
                    const std::string ans = msg["answers"][i].get<std::string>();
                    if (!ans.empty()) {
                        pairs.emplace_back(pending_clarifications[i].question, ans);
                    }
                }
            }
            if (!pairs.empty()) {
                if (worker.joinable()) worker.join();
                worker = std::jthread([this, pairs = std::move(pairs)](std::stop_token) {
                    rec_state = "processing";
                    push_patch({{"rec_state", "processing"}, {"pipe_stage", "Refining note..."}});
                    auto refined = archivist::notes::refine_with_clarifications(
                        cfg, pending_working_text, pending_subject, pending_tx.language,
                        pending_qnotes, "", pairs, nullptr);
                    if (refined) {
                        (void)archivist::vault::write_obsidian_note(
                            cfg, *refined, pending_tx, pending_subject, pending_teacher,
                            pending_audio_path, pending_qnotes, pending_related, pending_note_path);
                        add_log("Refined note saved.");
                        sync_vault(true);
                    }
                    rec_state = "idle";
                    nlohmann::json done = {{"rec_state", "idle"}, {"pipe_stage", "Done"}};
                    if (!pending_glossary.empty()) done["glossary_terms"] = pending_glossary;
                    push_patch(done);
                });
            } else if (!pending_glossary.empty()) {
                push_patch({{"glossary_terms", pending_glossary}});
            }
        } else if (cmd == "save_glossary") {
            if (msg.contains("terms") && msg["terms"].is_array()) {
                std::vector<std::string> terms;
                for (const auto& t : msg["terms"]) {
                    if (t.is_string()) terms.push_back(t.get<std::string>());
                }
                auto added = archivist::glossary::append_glossary_terms(pending_subject, terms);
                if (added) add_log("Saved " + std::to_string(*added) + " glossary term(s).");
            }
        } else if (cmd == "quit") {
            if (gtk_app) g_application_quit(G_APPLICATION(gtk_app));
        }
    }
};

void on_js_message(WebKitUserContentManager*, JSCValue* value, gpointer user_data) {
    auto* app = static_cast<WebApp*>(user_data);
    char* raw = jsc_value_to_string(value);
    if (!raw) return;
    try {
        auto parsed = nlohmann::json::parse(raw);
        app->handle_command(parsed);
    } catch (...) {
    }
    g_free(raw);
}

gboolean on_meter_tick(gpointer user_data) {
    auto* app = static_cast<WebApp*>(user_data);
    if (app->rec_state == "recording" || app->rec_state == "paused") {
        const auto m = app->recorder.metrics();
        app->push_patch({
            {"rms_norm", std::clamp(m.rms_level / 100.0, 0.02, 1.0)},
            {"peak", m.peak},
            {"clipped", m.clipped},
            {"elapsed", archivist::transcribe::format_ts(m.elapsed_sec)},
        });
    }
    return G_SOURCE_CONTINUE;
}

void on_activate(GtkApplication* gtk_app, gpointer user_data) {
    auto* app = static_cast<WebApp*>(user_data);
    app->gtk_app = gtk_app;

    GtkWidget* win = gtk_application_window_new(gtk_app);
    gtk_window_set_title(GTK_WINDOW(win), "Archivist");
    gtk_window_set_default_size(GTK_WINDOW(win), 1320, 840);
    app->window = win;

    GtkWidget* wv = webkit_web_view_new();
    app->webview = WEBKIT_WEB_VIEW(wv);

    WebKitUserContentManager* ucm = webkit_web_view_get_user_content_manager(app->webview);
    webkit_user_content_manager_register_script_message_handler(ucm, "archivist", nullptr);
    g_signal_connect(ucm, "script-message-received::archivist", G_CALLBACK(on_js_message), app);

    GdkRGBA bg{0.043f, 0.051f, 0.071f, 1.0f};
    webkit_web_view_set_background_color(app->webview, &bg);
    webkit_web_view_load_html(app->webview, archivist::ui::kWebViewHtml, "http://127.0.0.1/");

    gtk_window_set_child(GTK_WINDOW(win), wv);
    gtk_window_present(GTK_WINDOW(win));

    g_timeout_add(33, on_meter_tick, app);
}

} // namespace

int main(int argc, char** argv) {
    auto cfg = archivist::load_config();
    if (!cfg) {
        std::fprintf(stderr, "Config error: %s\n", cfg.error().c_str());
        return 1;
    }

    WebApp app;
    app.cfg = *cfg;

    GtkApplication* gtk_app = gtk_application_new("dev.archivist.app", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(gtk_app, "activate", G_CALLBACK(on_activate), &app);
    const int status = g_application_run(G_APPLICATION(gtk_app), argc, argv);
    g_object_unref(gtk_app);
    return status;
}
