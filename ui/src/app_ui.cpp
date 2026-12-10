#include "archivist_ui/app.h"

#include "archivist/glossary.h"
#include "archivist/rag.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <imgui.h>
#include <implot.h>
#include <sstream>

namespace archivist::ui {

namespace {

std::string now_hms() {
    const std::time_t t = std::time(nullptr);
    std::tm tm_val{};
#ifdef _WIN32
    localtime_s(&tm_val, &t);
#else
    localtime_r(&t, &tm_val);
#endif
    char buf[16];
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm_val);
    return std::string(buf);
}

std::string timestamp_slug() {
    const std::time_t t = std::time(nullptr);
    std::tm tm_val{};
#ifdef _WIN32
    localtime_s(&tm_val, &t);
#else
    localtime_r(&t, &tm_val);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d_%H-%M-%S", &tm_val);
    return std::string(buf);
}

std::string sanitize_slug(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        out.push_back(std::isalnum(c) ? static_cast<char>(c) : '_');
    }
    return out.empty() ? "General" : out;
}

} // namespace

ArchivistApp::ArchivistApp(Config cfg) : cfg_(std::move(cfg)) {
    std::snprintf(subject_buf_.data(), subject_buf_.size(), "General");
    refresh_vault(true);
    add_log("Ready. Press R to record or ? for shortcuts.");
}

ArchivistApp::~ArchivistApp() {
    player_.stop();
    if (rec_state_ == RecState::Recording || rec_state_ == RecState::Paused) {
        (void)recorder_.stop();
    }
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
}

void ArchivistApp::apply_apple_dark_theme() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 12.0f;
    style.FrameRounding = 8.0f;
    style.PopupRounding = 12.0f;
    style.GrabRounding = 6.0f;
    style.ScrollbarRounding = 8.0f;
    style.WindowPadding = ImVec2(14.0f, 12.0f);
    style.FramePadding = ImVec2(10.0f, 6.0f);
    style.ItemSpacing = ImVec2(10.0f, 8.0f);
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.078f, 0.078f, 0.086f, 1.0f);     // #141416
    c[ImGuiCol_ChildBg] = ImVec4(0.110f, 0.110f, 0.118f, 1.0f);      // #1c1c1e
    c[ImGuiCol_PopupBg] = ImVec4(0.118f, 0.118f, 0.129f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
    c[ImGuiCol_FrameBg] = ImVec4(0.078f, 0.078f, 0.086f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.173f, 0.173f, 0.180f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.200f, 0.200f, 0.212f, 1.0f);
    c[ImGuiCol_Text] = ImVec4(0.961f, 0.961f, 0.969f, 1.0f);         // #f5f5f7
    c[ImGuiCol_TextDisabled] = ImVec4(0.431f, 0.431f, 0.451f, 1.0f); // #6e6e73
    c[ImGuiCol_Button] = ImVec4(0.173f, 0.173f, 0.180f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.220f, 0.220f, 0.235f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.039f, 0.518f, 1.0f, 1.0f);   // #0a84ff
    c[ImGuiCol_Header] = ImVec4(0.039f, 0.518f, 1.0f, 0.85f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.039f, 0.518f, 1.0f, 0.45f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.039f, 0.518f, 1.0f, 1.0f);
    c[ImGuiCol_PlotHistogram] = ImVec4(0.039f, 0.518f, 1.0f, 1.0f);
}

void ArchivistApp::add_log(const std::string& msg) {
    std::lock_guard lock(pipe_mu_);
    logs_.push_back(now_hms() + "  " + msg);
    if (logs_.size() > 200) {
        logs_.erase(logs_.begin());
    }
}

void ArchivistApp::refresh_vault(bool select_first) {
    vault_items_ = vault::list_vault_entries(cfg_);
    if (vault_items_.empty()) {
        selected_vault_idx_ = 0;
        preview_markdown_.clear();
        return;
    }
    if (select_first || selected_vault_idx_ >= static_cast<int>(vault_items_.size())) {
        selected_vault_idx_ = 0;
    }
    load_selected_preview();
}

void ArchivistApp::load_selected_preview() {
    if (selected_vault_idx_ < 0 || selected_vault_idx_ >= static_cast<int>(vault_items_.size())) {
        preview_markdown_.clear();
        return;
    }
    const auto& item = vault_items_[static_cast<std::size_t>(selected_vault_idx_)];
    if (item.kind == "audio") {
        preview_markdown_ = "# Audio File\n\n`" + item.name + "`\n\nPress **O** to transcribe and generate notes.";
        return;
    }
    auto content = vault::read_note_file(item.path);
    preview_markdown_ = content ? *content : ("Error reading note: " + content.error());
}

void ArchivistApp::start_recording() {
    if (rec_state_ != RecState::Idle) {
        add_log("Already recording or processing.");
        return;
    }
    quick_notes_.clear();
    captured_slides_.clear();
    const std::string subj(subject_buf_.data());
    const auto tmp_wav = std::filesystem::temp_directory_path() / ("archivist_rec_" + timestamp_slug() + ".wav");
    auto res = recorder_.start(tmp_wav, cfg_.input_device, !cfg_.loopback_device.empty());
    if (!res) {
        add_log("Record error: " + res.error());
        return;
    }
    pending_audio_path_ = tmp_wav;
    rec_state_ = RecState::Recording;
    {
        std::lock_guard lock(pipe_mu_);
        pipe_stage_ = "Step 1/4: Recording audio (48 kHz)...";
        pipe_progress_ = 0.10f;
        pipe_step_ = 1;
    }
    add_log("Recording started (" + subj + ").");
}

void ArchivistApp::toggle_pause() {
    if (rec_state_ == RecState::Recording) {
        recorder_.set_paused(true);
        rec_state_ = RecState::Paused;
        add_log("Recording paused.");
    } else if (rec_state_ == RecState::Paused) {
        recorder_.set_paused(false);
        rec_state_ = RecState::Recording;
        add_log("Recording resumed.");
    }
}

void ArchivistApp::stop_and_analyze() {
    if (rec_state_ != RecState::Recording && rec_state_ != RecState::Paused) {
        return;
    }
    auto stopped = recorder_.stop();
    if (!stopped) {
        rec_state_ = RecState::Idle;
        add_log("Stop error: " + stopped.error());
        return;
    }

    const std::string subj = std::string(subject_buf_.data()).empty() ? "General" : subject_buf_.data();
    const std::string tchr(teacher_buf_.data());
    const auto final_wav = cfg_.audio_dir() / (timestamp_slug() + "_" + sanitize_slug(subj) + ".wav");
    std::error_code ec;
    std::filesystem::create_directories(final_wav.parent_path(), ec);
    std::filesystem::rename(pending_audio_path_, final_wav, ec);
    if (ec) {
        std::filesystem::copy_file(pending_audio_path_, final_wav, std::filesystem::copy_options::overwrite_existing, ec);
        std::filesystem::remove(pending_audio_path_, ec);
    }

    rec_state_ = RecState::Processing;
    run_pipeline_async(final_wav, subj, tchr, quick_notes_, captured_slides_, false);
}

void ArchivistApp::capture_slide() {
    const double elapsed = recorder_.metrics().elapsed_sec;
    auto res = slides::capture_slide_screenshot(cfg_, elapsed, captured_slides_.size() + 1);
    if (!res) {
        add_log("Slide capture error: " + res.error());
        return;
    }
    captured_slides_.push_back(*res);
    add_log("Captured slide " + res->filename + " @ " + transcribe::format_ts(elapsed));
}

void ArchivistApp::process_selected_wav() {
    if (rec_state_ != RecState::Idle) {
        add_log("Wait until current task finishes.");
        return;
    }
    if (selected_vault_idx_ < 0 || selected_vault_idx_ >= static_cast<int>(vault_items_.size())) {
        return;
    }
    const auto& item = vault_items_[static_cast<std::size_t>(selected_vault_idx_)];
    if (item.kind != "audio") {
        add_log("Select a .wav file in the Vault list first.");
        return;
    }
    const std::string subj = std::string(subject_buf_.data()).empty() ? "General" : subject_buf_.data();
    const std::string tchr(teacher_buf_.data());
    rec_state_ = RecState::Processing;
    run_pipeline_async(item.path, subj, tchr, {}, {}, false);
}

void ArchivistApp::run_pipeline_async(
    std::filesystem::path audio_path,
    std::string subject,
    std::string teacher,
    std::vector<notes::QuickNote> qnotes,
    std::vector<slides::SlideCapture> slides,
    bool force_retranscribe) {
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }

    worker_ = std::jthread([this, audio_path = std::move(audio_path), subject = std::move(subject),
                            teacher = std::move(teacher), qnotes = std::move(qnotes),
                            slides = std::move(slides), force_retranscribe](std::stop_token) {
        {
            std::lock_guard lock(pipe_mu_);
            pipe_step_ = 2;
            pipe_progress_ = 0.25f;
            pipe_stage_ = "Step 2/4: Transcribing with Whisper...";
        }

        const std::string prompt = glossary::build_whisper_initial_prompt(subject, teacher);
        auto tx = transcribe::transcribe_audio(
            cfg_,
            audio_path,
            prompt,
            force_retranscribe,
            [this](int pct, const std::string& st) {
                std::lock_guard lock(pipe_mu_);
                pipe_progress_ = 0.25f + (static_cast<float>(pct) / 100.0f) * 0.45f;
                pipe_stage_ = "Step 2/4: " + st;
            });

        if (!tx) {
            add_log("Whisper error: " + tx.error());
            std::lock_guard lock(pipe_mu_);
            pipe_stage_ = "Error: " + tx.error();
            rec_state_ = RecState::Idle;
            return;
        }

        {
            std::lock_guard lock(pipe_mu_);
            pipe_step_ = 3;
            pipe_progress_ = 0.72f;
            pipe_stage_ = "Step 3/4: Analyzing with " + cfg_.ollama_model + "...";
        }

        const std::string slides_ctx = slides::format_slides_context(slides);
        auto analysis = notes::analyze_segments(
            cfg_,
            tx->segments,
            subject,
            tx->language,
            qnotes,
            slides_ctx,
            [this](const std::string& msg) {
                std::lock_guard lock(pipe_mu_);
                pipe_progress_ = 0.84f;
                pipe_stage_ = "Step 3/4: " + msg;
                logs_.push_back(now_hms() + "  " + msg);
            });

        if (!analysis) {
            add_log("Ollama error: " + analysis.error());
            std::lock_guard lock(pipe_mu_);
            pipe_stage_ = "Error: " + analysis.error();
            rec_state_ = RecState::Idle;
            return;
        }

        {
            std::lock_guard lock(pipe_mu_);
            pipe_step_ = 4;
            pipe_progress_ = 0.95f;
            pipe_stage_ = "Step 4/4: Writing Obsidian note...";
        }

        auto written = vault::write_obsidian_note(
            cfg_, *analysis, *tx, subject, teacher, audio_path, qnotes);
        if (!written) {
            add_log("Vault error: " + written.error());
            rec_state_ = RecState::Idle;
            return;
        }

        auto related = rag::find_related_and_index(
            cfg_, *written, analysis->title, analysis->structured.summary);
        if (!related.empty()) {
            auto updated = vault::write_obsidian_note(
                cfg_, *analysis, *tx, subject, teacher, audio_path, qnotes, related, *written);
            if (updated) {
                written = *updated;
            }
        }

        auto candidate_terms = notes::extract_candidate_glossary_terms(
            cfg_, subject, analysis->structured.summary, glossary::load_glossary_terms(subject));

        {
            std::lock_guard lock(pipe_mu_);
            pipe_step_ = 5;
            pipe_progress_ = 1.0f;
            pipe_stage_ = "Done! Saved to Obsidian.";
            logs_.push_back(now_hms() + "  Saved " + written->filename().string());
            pending_vault_refresh_ = true;
            pending_subject_ = subject;
            pending_related_ = std::move(related);

            if (!candidate_terms.empty()) {
                pending_glossary_terms_.clear();
                for (const auto& t : candidate_terms) {
                    pending_glossary_terms_.push_back(GlossaryCandidateItem{t, true});
                }
                if (analysis->questions.empty()) {
                    glossary_open_ = true;
                }
            }

            if (!analysis->questions.empty()) {
                pending_note_path_ = *written;
                pending_audio_path_ = audio_path;
                pending_tx_ = *tx;
                pending_working_text_ = analysis->working_text;
                pending_subject_ = subject;
                pending_teacher_ = teacher;
                pending_qnotes_ = qnotes;
                pending_questions_.clear();
                for (const auto& q : analysis->questions) {
                    const auto sec = q.ts ? notes::parse_ts_to_seconds(*q.ts) : std::nullopt;
                    pending_questions_.push_back(ClarificationUiItem{
                        .question = q.question,
                        .ts = q.ts.value_or(""),
                        .start_sec = sec ? std::max(0.0, *sec - 4.0) : 0.0,
                        .end_sec = sec ? (*sec + 8.0) : 12.0,
                    });
                }
                clarification_open_ = true;
            }
        }
        rec_state_ = RecState::Idle;
    });
}

void ArchivistApp::submit_clarifications() {
    std::vector<std::pair<std::string, std::string>> pairs;
    for (const auto& item : pending_questions_) {
        if (item.answer[0] != '\0') {
            pairs.emplace_back(item.question, item.answer.data());
        }
    }
    clarification_open_ = false;
    player_.stop();
    if (pairs.empty()) {
        return;
    }
    rec_state_ = RecState::Processing;
    if (worker_.joinable()) {
        worker_.join();
    }
    worker_ = std::jthread([this, pairs = std::move(pairs)](std::stop_token) {
        auto refined = notes::refine_with_clarifications(
            cfg_,
            pending_working_text_,
            pending_subject_,
            pending_tx_.language,
            pending_qnotes_,
            "",
            pairs,
            [this](const std::string& msg) {
                std::lock_guard lock(pipe_mu_);
                pipe_stage_ = "Step 3/4: " + msg;
            });
        if (refined) {
            (void)vault::write_obsidian_note(
                cfg_,
                *refined,
                pending_tx_,
                pending_subject_,
                pending_teacher_,
                pending_audio_path_,
                pending_qnotes_,
                pending_related_,
                pending_note_path_);
            std::lock_guard lock(pipe_mu_);
            pipe_stage_ = "Done! Refined note saved.";
            pending_vault_refresh_ = true;
        }
        rec_state_ = RecState::Idle;
    });
}

void ArchivistApp::handle_shortcuts(bool& should_quit) {
    ImGuiIO& io = ImGui::GetIO();

    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        if (help_open_) {
            help_open_ = false;
            return;
        }
        if (clarification_open_) {
            clarification_open_ = false;
            player_.stop();
            return;
        }
        if (glossary_open_) {
            glossary_open_ = false;
            return;
        }
        ImGui::SetWindowFocus(nullptr);
        return;
    }

    // Suppress all global shortcuts while typing in any input field
    if (io.WantTextInput) {
        return;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Slash) && io.KeyShift) {
        help_open_ = !help_open_;
        return;
    }
    if (help_open_ || clarification_open_ || glossary_open_) {
        return;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_R)) {
        start_recording();
    } else if (ImGui::IsKeyPressed(ImGuiKey_P) || ImGui::IsKeyPressed(ImGuiKey_Space)) {
        toggle_pause();
    } else if (ImGui::IsKeyPressed(ImGuiKey_S)) {
        stop_and_analyze();
    } else if (ImGui::IsKeyPressed(ImGuiKey_C)) {
        capture_slide();
    } else if (ImGui::IsKeyPressed(ImGuiKey_N)) {
        focus_note_input_ = true;
    } else if (ImGui::IsKeyPressed(ImGuiKey_E)) {
        focus_subject_input_ = true;
    } else if (ImGui::IsKeyPressed(ImGuiKey_O)) {
        process_selected_wav();
    } else if (ImGui::IsKeyPressed(ImGuiKey_Tab)) {
        focus_preview_pane_ = !focus_preview_pane_;
    } else if (ImGui::IsKeyPressed(ImGuiKey_F5)) {
        refresh_vault(false);
    } else if (ImGui::IsKeyPressed(ImGuiKey_J) || ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
        if (focus_preview_pane_) {
            preview_scroll_delta_ = 60.0f;
        } else if (!vault_items_.empty()) {
            selected_vault_idx_ = std::min(static_cast<int>(vault_items_.size()) - 1, selected_vault_idx_ + 1);
            load_selected_preview();
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_K) || ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
        if (focus_preview_pane_) {
            preview_scroll_delta_ = -60.0f;
        } else if (!vault_items_.empty()) {
            selected_vault_idx_ = std::max(0, selected_vault_idx_ - 1);
            load_selected_preview();
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_Q)) {
        should_quit = true;
    }
}

void ArchivistApp::render_topbar() {
    ImGui::BeginChild("topbar", ImVec2(0, 40), true);
    ImVec4 dot_col = ImVec4(0.188f, 0.820f, 0.345f, 1.0f);
    const char* state_lbl = "READY";
    if (rec_state_ == RecState::Recording) {
        dot_col = ImVec4(1.0f, 0.271f, 0.227f, 1.0f);
        state_lbl = "RECORDING";
    } else if (rec_state_ == RecState::Paused) {
        dot_col = ImVec4(1.0f, 0.624f, 0.039f, 1.0f);
        state_lbl = "PAUSED";
    } else if (rec_state_ == RecState::Processing) {
        dot_col = ImVec4(0.039f, 0.518f, 1.0f, 1.0f);
        state_lbl = "PROCESSING";
    }

    ImGui::TextColored(dot_col, "●");
    ImGui::SameLine();
    ImGui::TextUnformatted("ARCHIVIST");
    ImGui::SameLine();
    ImGui::TextColored(dot_col, "[%s]", state_lbl);
    ImGui::SameLine(0.0f, 30.0f);
    ImGui::TextDisabled("Whisper: %s  •  AI: %s", cfg_.whisper_model.c_str(), cfg_.ollama_model.c_str());

    const std::string clk = now_hms();
    const float clk_w = ImGui::CalcTextSize(clk.c_str()).x;
    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - clk_w);
    ImGui::TextUnformatted(clk.c_str());
    ImGui::EndChild();
}

void ArchivistApp::render_recorder_panel(float width, float height) {
    ImGui::BeginChild("panel_rec", ImVec2(width, height), true);
    ImGui::TextUnformatted("Recorder");
    ImGui::SameLine();
    ImGui::TextDisabled("  R Rec · P Pause · S Stop");
    ImGui::Separator();

    const auto m = recorder_.metrics();
    const double now_t = ImGui::GetTime();
    if (m.clipped) {
        clip_hold_ = true;
        clip_hold_until_ = now_t + 1.5;
    } else if (now_t > clip_hold_until_) {
        clip_hold_ = false;
    }

    if (now_t - last_wave_sample_time_ >= (1.0 / 60.0)) {
        last_wave_sample_time_ = now_t;
        for (std::size_t i = 0; i + 1 < wave_bars_.size(); ++i) {
            wave_bars_[i] = wave_bars_[i + 1];
        }
        wave_bars_.back() = (rec_state_ == RecState::Recording) ? m.rms_level : 0.0;
    }

    const int mins = static_cast<int>(m.elapsed_sec) / 60;
    const int secs = static_cast<int>(m.elapsed_sec) % 60;
    const double mb = static_cast<double>(m.total_frames * 2) / (1024.0 * 1024.0);
    if (rec_state_ == RecState::Recording) {
        ImGui::TextColored(ImVec4(1.0f, 0.271f, 0.227f, 1.0f), "%02d:%02d", mins, secs);
    } else {
        ImGui::Text("%02d:%02d", mins, secs);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("  %.1f MB", mb);
    if (clip_hold_) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.271f, 0.227f, 1.0f), " [CLIPPING]");
    }

    const float half_w = (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f;
    ImGui::SetNextItemWidth(half_w);
    if (focus_subject_input_) {
        ImGui::SetKeyboardFocusHere();
        focus_subject_input_ = false;
    }
    ImGui::InputText("##subject", subject_buf_.data(), subject_buf_.size());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(half_w);
    ImGui::InputText("##teacher", teacher_buf_.data(), teacher_buf_.size());

    const ImVec2 plot_sz = ImGui::GetContentRegionAvail();
    if (ImPlot::BeginPlot("##waveform", plot_sz, ImPlotFlags_NoLegend | ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText)) {
        ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations, ImPlotAxisFlags_NoDecorations);
        ImPlot::SetupAxisLimits(ImAxis_X1, -0.5, static_cast<double>(wave_bars_.size()) - 0.5, ImGuiCond_Always);
        ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 100.0, ImGuiCond_Always);
        const ImVec4 bar_col = (rec_state_ == RecState::Recording)
            ? ImVec4(1.0f, 0.271f, 0.227f, 1.0f)
            : ImVec4(0.039f, 0.518f, 1.0f, 0.7f);
        ImPlot::PushStyleColor(ImPlotCol_Fill, bar_col);
        ImPlot::PlotBars("RMS", wave_bars_.data(), static_cast<int>(wave_bars_.size()), 0.55);
        ImPlot::PopStyleColor();
        ImPlot::EndPlot();
    }

    ImGui::EndChild();
}

void ArchivistApp::render_pipeline_panel(float width, float height) {
    ImGui::BeginChild("panel_pipe", ImVec2(width, height), true);
    std::string stage;
    float prog = 0.0f;
    int step = 0;
    std::vector<std::string> logs_copy;
    {
        std::lock_guard lock(pipe_mu_);
        stage = pipe_stage_;
        prog = pipe_progress_;
        step = pipe_step_;
        logs_copy = logs_;
    }

    ImGui::TextUnformatted("Pipeline");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.039f, 0.518f, 1.0f, 1.0f), "  %s", stage.c_str());
    ImGui::Separator();

    const char* labels[] = {"1. Audio", "2. Whisper", "3. Ollama", "4. Obsidian"};
    for (int i = 0; i < 4; ++i) {
        if (i > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("→");
            ImGui::SameLine();
        }
        const int s = i + 1;
        if (s < step) {
            ImGui::TextColored(ImVec4(0.188f, 0.820f, 0.345f, 1.0f), "%s", labels[i]);
        } else if (s == step) {
            ImGui::TextColored(ImVec4(0.039f, 0.518f, 1.0f, 1.0f), "%s", labels[i]);
        } else {
            ImGui::TextDisabled("%s", labels[i]);
        }
    }

    ImGui::ProgressBar(prog, ImVec2(-1.0f, 6.0f), "");
    ImGui::BeginChild("pipe_logs", ImVec2(0, 0), false);
    for (const auto& l : logs_copy) {
        ImGui::TextUnformatted(l.c_str());
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 10.0f) {
        ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void ArchivistApp::render_notes_panel(float width, float height) {
    ImGui::BeginChild("panel_notes", ImVec2(width, height), true);
    ImGui::TextUnformatted("Class Notes & Slides");
    ImGui::SameLine();
    ImGui::TextDisabled("  N Focus · C Slide · Enter Save");
    ImGui::Separator();

    const float list_h = std::max(40.0f, ImGui::GetContentRegionAvail().y - 36.0f);
    ImGui::BeginChild("notes_list", ImVec2(0, list_h), false);
    if (quick_notes_.empty() && captured_slides_.empty()) {
        ImGui::TextDisabled("Press N for a quick note, or C to capture a slide.");
    } else {
        for (const auto& qn : quick_notes_) {
            ImGui::TextColored(ImVec4(1.0f, 0.624f, 0.039f, 1.0f), "[%s]", transcribe::format_ts(qn.timestamp_sec).c_str());
            ImGui::SameLine();
            ImGui::TextWrapped("%s", qn.text.c_str());
        }
        for (const auto& sl : captured_slides_) {
            ImGui::TextColored(ImVec4(0.188f, 0.820f, 0.345f, 1.0f), "[%s Slide]", transcribe::format_ts(sl.timestamp_sec).c_str());
            ImGui::SameLine();
            const std::string preview = sl.ocr_text.empty() ? sl.filename : (sl.filename + ": " + sl.ocr_text.substr(0, 72));
            ImGui::TextWrapped("%s", preview.c_str());
        }
    }
    ImGui::EndChild();

    ImGui::SetNextItemWidth(-1.0f);
    if (focus_note_input_) {
        ImGui::SetKeyboardFocusHere();
        focus_note_input_ = false;
    }
    if (ImGui::InputTextWithHint("##quicknote", "Write a quick note and press Enter...",
            note_input_buf_.data(), note_input_buf_.size(), ImGuiInputTextFlags_EnterReturnsTrue)) {
        if (note_input_buf_[0] != '\0') {
            quick_notes_.push_back(notes::QuickNote{
                .timestamp_sec = recorder_.metrics().elapsed_sec,
                .text = note_input_buf_.data(),
            });
            note_input_buf_[0] = '\0';
        }
        ImGui::SetWindowFocus(nullptr);
    }
    ImGui::EndChild();
}

void ArchivistApp::render_markdown_preview(const std::string& md) {
    std::istringstream ss(md);
    std::string line;
    bool in_fm = false;
    bool fm_checked = false;
    while (std::getline(ss, line)) {
        if (!fm_checked) {
            fm_checked = true;
            if (line == "---") {
                in_fm = true;
                continue;
            }
        } else if (in_fm) {
            if (line == "---") {
                in_fm = false;
            }
            continue;
        }

        if (line.rfind("# ", 0) == 0) {
            ImGui::TextColored(ImVec4(0.96f, 0.96f, 0.98f, 1.0f), "%s", line.substr(2).c_str());
            ImGui::Separator();
        } else if (line.rfind("## ", 0) == 0) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.039f, 0.518f, 1.0f, 1.0f), "%s", line.substr(3).c_str());
        } else if (line.rfind("> ", 0) == 0) {
            ImGui::TextColored(ImVec4(0.63f, 0.63f, 0.66f, 1.0f), "│ %s", line.substr(2).c_str());
        } else if (line.rfind("- ", 0) == 0) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", line.substr(2).c_str());
        } else if (!line.empty()) {
            ImGui::TextWrapped("%s", line.c_str());
        }
    }
}

void ArchivistApp::render_vault_panel(float width, float height) {
    ImGui::BeginChild("panel_vault", ImVec2(width, height), true);
    ImGui::TextUnformatted("Vault");
    ImGui::SameLine();
    ImGui::TextDisabled("  J/K Select · O Process WAV · Tab Focus");
    ImGui::Separator();

    const float list_w = 210.0f;
    ImGui::BeginChild("vault_list", ImVec2(list_w, 0), false);
    for (int i = 0; i < static_cast<int>(vault_items_.size()); ++i) {
        const auto& item = vault_items_[static_cast<std::size_t>(i)];
        const bool sel = (i == selected_vault_idx_);
        const std::string lbl = (item.kind == "audio" ? "[WAV] " : "") + item.name;
        if (ImGui::Selectable(lbl.c_str(), sel)) {
            selected_vault_idx_ = i;
            load_selected_preview();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("vault_preview", ImVec2(0, 0), false);
    if (preview_scroll_delta_ != 0.0f) {
        ImGui::SetScrollY(ImGui::GetScrollY() + preview_scroll_delta_);
        preview_scroll_delta_ = 0.0f;
    }
    if (preview_markdown_.empty()) {
        ImGui::TextDisabled("Select a note to preview.");
    } else {
        render_markdown_preview(preview_markdown_);
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void ArchivistApp::render_keybar() {
    ImGui::BeginChild("keybar", ImVec2(0, 34), true);
    ImGui::TextDisabled("R Rec · P/Space Pause · S Stop · C Slide · N Note · E Subject · J/K Nav · O Process WAV · F5 Refresh · ? Help · Q Quit");
    ImGui::EndChild();
}

void ArchivistApp::render_help_modal() {
    if (!help_open_) {
        return;
    }
    ImGui::OpenPopup("Keyboard Shortcuts");
    if (ImGui::BeginPopupModal("Keyboard Shortcuts", &help_open_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("R        Start recording (48 kHz)");
        ImGui::TextUnformatted("P/Space  Pause or resume");
        ImGui::TextUnformatted("S        Stop & run Whisper + Ollama");
        ImGui::TextUnformatted("C        Capture slide screenshot + OCR");
        ImGui::TextUnformatted("N        Focus Quick Note input");
        ImGui::TextUnformatted("E        Edit Subject & Teacher");
        ImGui::TextUnformatted("J / K    Navigate Vault / scroll preview");
        ImGui::TextUnformatted("O        Transcribe selected .wav");
        ImGui::TextUnformatted("Tab      Toggle Vault List / Preview focus");
        ImGui::TextUnformatted("F5       Refresh Vault");
        ImGui::TextUnformatted("Esc      Close modal / unfocus input");
        ImGui::TextUnformatted("Q        Quit Archivist");
        ImGui::Spacing();
        if (ImGui::Button("Close [Esc]")) {
            help_open_ = false;
        }
        ImGui::EndPopup();
    }
}

void ArchivistApp::render_clarification_modal() {
    if (!clarification_open_) {
        return;
    }
    ImGui::OpenPopup("AI Clarification");
    if (ImGui::BeginPopupModal("AI Clarification", &clarification_open_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Clarify low-confidence segments to refine your Obsidian note:");
        ImGui::Spacing();

        for (int i = 0; i < static_cast<int>(pending_questions_.size()); ++i) {
            auto& q = pending_questions_[static_cast<std::size_t>(i)];
            ImGui::PushID(i);
            if (!q.ts.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.624f, 0.039f, 1.0f), "[%s]", q.ts.c_str());
                ImGui::SameLine();
            }
            ImGui::TextWrapped("%s", q.question.c_str());
            if (!pending_audio_path_.empty() && std::filesystem::exists(pending_audio_path_)) {
                if (ImGui::Button("Play Snippet")) {
                    (void)player_.play_range(pending_audio_path_, q.start_sec, q.end_sec);
                }
                ImGui::SameLine();
                if (ImGui::Button("Stop Audio")) {
                    player_.stop();
                }
            }
            ImGui::SetNextItemWidth(460.0f);
            ImGui::InputText("##ans", q.answer.data(), q.answer.size());
            ImGui::Spacing();
            ImGui::PopID();
        }

        if (ImGui::Button("Skip [Esc]")) {
            clarification_open_ = false;
            player_.stop();
            if (!pending_glossary_terms_.empty()) {
                glossary_open_ = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Refine Note")) {
            submit_clarifications();
            if (!pending_glossary_terms_.empty()) {
                glossary_open_ = true;
            }
        }
        ImGui::EndPopup();
    }
}

void ArchivistApp::render_glossary_modal() {
    if (!glossary_open_) {
        return;
    }
    ImGui::OpenPopup("Glossary Terms");
    if (ImGui::BeginPopupModal("Glossary Terms", &glossary_open_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Add extracted terms for '%s' to improve future Whisper transcription:", pending_subject_.c_str());
        ImGui::Spacing();

        for (int i = 0; i < static_cast<int>(pending_glossary_terms_.size()); ++i) {
            auto& item = pending_glossary_terms_[static_cast<std::size_t>(i)];
            ImGui::Checkbox(item.term.c_str(), &item.selected);
        }

        ImGui::Spacing();
        if (ImGui::Button("Skip [Esc]")) {
            glossary_open_ = false;
            pending_glossary_terms_.clear();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save Selected")) {
            std::vector<std::string> chosen;
            for (const auto& item : pending_glossary_terms_) {
                if (item.selected) {
                    chosen.push_back(item.term);
                }
            }
            auto added = glossary::append_glossary_terms(pending_subject_, chosen);
            if (added) {
                add_log("Added " + std::to_string(*added) + " glossary term(s) for " + pending_subject_);
            } else {
                add_log("Glossary save error: " + added.error());
            }
            glossary_open_ = false;
            pending_glossary_terms_.clear();
        }
        ImGui::EndPopup();
    }
}

void ArchivistApp::render_frame(bool& should_quit) {
    {
        std::lock_guard lock(pipe_mu_);
        if (pending_vault_refresh_) {
            pending_vault_refresh_ = false;
            refresh_vault(true);
        }
    }

    handle_shortcuts(should_quit);

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("ArchivistRoot", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoBringToFrontOnFocus);

    render_topbar();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float gap = 10.0f;
    const float cell_w = (avail.x - gap) * 0.5f;
    const float cell_h = (avail.y - 34.0f - gap * 2.0f) * 0.5f;

    render_recorder_panel(cell_w, cell_h);
    ImGui::SameLine(0.0f, gap);
    render_pipeline_panel(cell_w, cell_h);

    render_notes_panel(cell_w, cell_h);
    ImGui::SameLine(0.0f, gap);
    render_vault_panel(cell_w, cell_h);

    render_keybar();
    render_help_modal();
    render_clarification_modal();
    render_glossary_modal();

    ImGui::End();
}

} // namespace archivist::ui
