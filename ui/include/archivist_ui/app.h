#pragma once

#include "archivist/audio.h"
#include "archivist/config.h"
#include "archivist/notes.h"
#include "archivist/slides.h"
#include "archivist/transcribe.h"
#include "archivist/vault.h"

#include <array>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace archivist::ui {

enum class RecState {
    Idle,
    Recording,
    Paused,
    Processing,
};

struct ClarificationUiItem {
    std::string question;
    std::string ts;
    double start_sec = 0.0;
    double end_sec = 0.0;
    std::array<char, 256> answer{};
};

struct GlossaryCandidateItem {
    std::string term;
    bool selected = true;
};

class ArchivistApp {
public:
    explicit ArchivistApp(Config cfg);
    ~ArchivistApp();

    void apply_apple_dark_theme();
    void render_frame(bool& should_quit);

private:
    void handle_shortcuts(bool& should_quit);
    void start_recording();
    void toggle_pause();
    void stop_and_analyze();
    void process_selected_wav();
    void refresh_vault(bool select_first = false);
    void load_selected_preview();
    void capture_slide();
    void submit_clarifications();
    void add_log(const std::string& msg);
    void run_pipeline_async(
        std::filesystem::path audio_path,
        std::string subject,
        std::string teacher,
        std::vector<notes::QuickNote> qnotes,
        std::vector<slides::SlideCapture> slides,
        bool force_retranscribe);

    void render_topbar();
    void render_recorder_panel(float width, float height);
    void render_pipeline_panel(float width, float height);
    void render_notes_panel(float width, float height);
    void render_vault_panel(float width, float height);
    void render_keybar();
    void render_help_modal();
    void render_clarification_modal();
    void render_glossary_modal();
    void render_markdown_preview(const std::string& md);

    Config cfg_;
    RecState rec_state_ = RecState::Idle;
    audio::AudioRecorder recorder_;
    audio::AudioPlayer player_;

    std::array<char, 128> subject_buf_{};
    std::array<char, 128> teacher_buf_{};
    std::array<char, 512> note_input_buf_{};
    bool focus_note_input_ = false;
    bool focus_subject_input_ = false;
    bool help_open_ = false;
    bool clarification_open_ = false;
    bool glossary_open_ = false;

    std::vector<notes::QuickNote> quick_notes_;
    std::vector<slides::SlideCapture> captured_slides_;
    std::array<double, 64> wave_bars_{};
    double last_wave_sample_time_ = 0.0;
    bool clip_hold_ = false;
    double clip_hold_until_ = 0.0;

    std::vector<vault::VaultEntry> vault_items_;
    int selected_vault_idx_ = 0;
    std::string preview_markdown_;
    bool focus_preview_pane_ = false;
    float preview_scroll_delta_ = 0.0f;

    std::mutex pipe_mu_;
    std::string pipe_stage_ = "Idle";
    float pipe_progress_ = 0.0f;
    int pipe_step_ = 0;
    std::vector<std::string> logs_;
    bool pending_vault_refresh_ = false;

    // Pending clarification state
    std::filesystem::path pending_note_path_;
    std::filesystem::path pending_audio_path_;
    transcribe::TranscriptionResult pending_tx_;
    std::string pending_working_text_;
    std::string pending_subject_;
    std::string pending_teacher_;
    std::vector<notes::QuickNote> pending_qnotes_;
    std::vector<std::string> pending_related_;
    std::vector<ClarificationUiItem> pending_questions_;
    std::vector<GlossaryCandidateItem> pending_glossary_terms_;

    std::jthread worker_;
};

} // namespace archivist::ui
