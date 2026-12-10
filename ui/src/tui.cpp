#include "archivist_ui/tui.h"

#include "archivist/audio.h"
#include "archivist/glossary.h"
#include "archivist/notes.h"
#include "archivist/rag.h"
#include "archivist/slides.h"
#include "archivist/transcribe.h"
#include "archivist/vault.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <poll.h>
#include <spdlog/spdlog.h>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace archivist::ui {

namespace {

std::atomic<bool> g_resized{false};
std::atomic<bool> g_sigint{false};

void handle_sigwinch(int) {
    g_resized.store(true, std::memory_order_relaxed);
}

void handle_sigint(int) {
    g_sigint.store(true, std::memory_order_relaxed);
}

// Apple-dark + btop inspired 24-bit TrueColor palette
namespace pal {
constexpr uint32_t kBgBase     = 0x0B0D12;
constexpr uint32_t kBgPanel    = 0x12151E;
constexpr uint32_t kBgElevated = 0x191E2B;
constexpr uint32_t kBgSelect   = 0x1F2B42;
constexpr uint32_t kBorderDim  = 0x2A3244;
constexpr uint32_t kBlue       = 0x0A84FF;
constexpr uint32_t kCyan       = 0x64D2FF;
constexpr uint32_t kGreen      = 0x30D158;
constexpr uint32_t kAmber      = 0xFF9F0A;
constexpr uint32_t kRed        = 0xFF453A;
constexpr uint32_t kPurple     = 0xBF5AF2;
constexpr uint32_t kText       = 0xF2F4F8;
constexpr uint32_t kMuted      = 0x8E95A5;
constexpr uint32_t kDim        = 0x525866;
} // namespace pal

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
    char buf[32];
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

std::vector<std::string> split_utf8_glyphs(std::string_view s) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t len = 1;
        if ((c & 0x80) == 0) len = 1;
        else if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > s.size()) len = s.size() - i;
        if (c == '\t') {
            out.emplace_back(" ");
            out.emplace_back(" ");
        } else if (c >= 0x20 || c == '\n') {
            out.emplace_back(s.substr(i, len));
        }
        i += len;
    }
    return out;
}

std::string encode_braille(uint8_t mask) {
    // U+2800..U+28FF -> 3-byte UTF-8: E2 A0..A3 80..BF
    const uint32_t cp = 0x2800u + mask;
    std::string s(3, '\0');
    s[0] = static_cast<char>(0xE0 | ((cp >> 12) & 0x0F));
    s[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s[2] = static_cast<char>(0x80 | (cp & 0x3F));
    return s;
}

void append_rgb(std::string& out, bool is_fg, uint32_t rgb) {
    char buf[32];
    const int n = std::snprintf(buf, sizeof(buf), "\x1b[%d;2;%u;%u;%um",
        is_fg ? 38 : 48, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    out.append(buf, static_cast<std::size_t>(n));
}

class TermGuard {
public:
    TermGuard() {
        if (tcgetattr(STDIN_FILENO, &orig_) == 0) {
            termios raw = orig_;
            raw.c_iflag &= static_cast<tcflag_t>(~(IXON | ICRNL));
            raw.c_lflag &= static_cast<tcflag_t>(~(ECHO | ICANON | IEXTEN));
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
            ok_ = true;
        }
        const char* seq = "\x1b[?1049h\x1b[?25l\x1b[2J";
        (void)::write(STDOUT_FILENO, seq, std::char_traits<char>::length(seq));
    }

    ~TermGuard() {
        const char* seq = "\x1b[0m\x1b[?25h\x1b[?1049l";
        (void)::write(STDOUT_FILENO, seq, std::char_traits<char>::length(seq));
        if (ok_) {
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_);
        }
    }

    TermGuard(const TermGuard&) = delete;
    TermGuard& operator=(const TermGuard&) = delete;

private:
    termios orig_{};
    bool ok_ = false;
};

struct Cell {
    std::string ch = " ";
    uint32_t fg = pal::kText;
    uint32_t bg = pal::kBgBase;
    bool bold = false;
};

class Screen {
public:
    void resize(int w, int h) {
        w_ = std::max(40, w);
        h_ = std::max(16, h);
        cells_.assign(static_cast<std::size_t>(w_ * h_), Cell{});
    }

    int width() const { return w_; }
    int height() const { return h_; }

    void clear(uint32_t bg = pal::kBgBase) {
        for (auto& c : cells_) {
            c.ch = " ";
            c.fg = pal::kText;
            c.bg = bg;
            c.bold = false;
        }
    }

    void put(int x, int y, std::string glyph, uint32_t fg, uint32_t bg, bool bold = false) {
        if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
        auto& c = cells_[static_cast<std::size_t>(y * w_ + x)];
        c.ch = std::move(glyph);
        c.fg = fg;
        c.bg = bg;
        c.bold = bold;
    }

    void fill_rect(int x, int y, int w, int h, uint32_t bg) {
        for (int row = y; row < y + h; ++row) {
            for (int col = x; col < x + w; ++col) {
                put(col, row, " ", pal::kText, bg, false);
            }
        }
    }

    int print(int x, int y, std::string_view text, uint32_t fg, uint32_t bg, bool bold = false, int max_w = -1) {
        const auto glyphs = split_utf8_glyphs(text);
        int col = x;
        const int limit = (max_w >= 0) ? (x + max_w) : w_;
        for (const auto& g : glyphs) {
            if (col >= limit || col >= w_) break;
            if (g == "\n") break;
            put(col++, y, g, fg, bg, bold);
        }
        return col - x;
    }

    void draw_rounded_box(
        int x, int y, int w, int h,
        std::string_view title,
        uint32_t border_fg,
        uint32_t bg,
        uint32_t title_fg,
        std::string_view right_badge = {},
        uint32_t badge_fg = pal::kMuted) {
        if (w < 4 || h < 3) return;
        fill_rect(x, y, w, h, bg);

        put(x, y, "╭", border_fg, bg);
        put(x + w - 1, y, "╮", border_fg, bg);
        put(x, y + h - 1, "╰", border_fg, bg);
        put(x + w - 1, y + h - 1, "╯", border_fg, bg);

        for (int cx = x + 1; cx < x + w - 1; ++cx) {
            put(cx, y, "─", border_fg, bg);
            put(cx, y + h - 1, "─", border_fg, bg);
        }
        for (int cy = y + 1; cy < y + h - 1; ++cy) {
            put(x, cy, "│", border_fg, bg);
            put(x + w - 1, cy, "│", border_fg, bg);
        }

        if (!title.empty() && w > 8) {
            put(x + 2, y, " ", title_fg, bg);
            const int used = print(x + 3, y, title, title_fg, bg, true, w - 7);
            put(x + 3 + used, y, " ", title_fg, bg);
        }
        if (!right_badge.empty()) {
            const auto bglyphs = split_utf8_glyphs(right_badge);
            const int bw = static_cast<int>(bglyphs.size());
            if (w > bw + 8) {
                const int bx = x + w - 3 - bw;
                put(bx - 1, y, " ", badge_fg, bg);
                print(bx, y, right_badge, badge_fg, bg, false, bw);
                put(bx + bw, y, " ", badge_fg, bg);
            }
        }
    }

    void draw_braille_wave(int x, int y, int w, int h, const std::vector<double>& bars, uint32_t bg) {
        if (w <= 0 || h <= 0 || bars.empty()) return;
        const int sub_w = w * 2;
        const int sub_h = h * 4;
        static constexpr uint8_t kLeftDots[4]  = {0x01, 0x02, 0x04, 0x40};
        static constexpr uint8_t kRightDots[4] = {0x08, 0x10, 0x20, 0x80};

        for (int cx = 0; cx < w; ++cx) {
            const int s0 = (cx * 2 * static_cast<int>(bars.size())) / sub_w;
            const int s1 = ((cx * 2 + 1) * static_cast<int>(bars.size())) / sub_w;
            const double v0 = std::clamp(bars[static_cast<std::size_t>(std::min<int>(s0, static_cast<int>(bars.size()) - 1))], 0.0, 1.0);
            const double v1 = std::clamp(bars[static_cast<std::size_t>(std::min<int>(s1, static_cast<int>(bars.size()) - 1))], 0.0, 1.0);
            const int dots0 = std::max(1, static_cast<int>(std::round(v0 * sub_h)));
            const int dots1 = std::max(1, static_cast<int>(std::round(v1 * sub_h)));

            for (int cy = 0; cy < h; ++cy) {
                const int row_from_bottom = h - 1 - cy;
                uint8_t mask = 0;
                for (int r = 0; r < 4; ++r) {
                    const int dot_y = row_from_bottom * 4 + (3 - r);
                    if (dot_y < dots0) mask |= kLeftDots[r];
                    if (dot_y < dots1) mask |= kRightDots[r];
                }
                const double peak = std::max(v0, v1);
                uint32_t fg = pal::kCyan;
                if (peak > 0.85) fg = pal::kRed;
                else if (peak > 0.55) fg = pal::kAmber;
                else if (peak > 0.25) fg = pal::kGreen;

                put(x + cx, y + cy, mask ? encode_braille(mask) : " ", fg, bg);
            }
        }
    }

    void flush() const {
        std::string frame;
        frame.reserve(static_cast<std::size_t>(w_ * h_ * 12));
        frame += "\x1b[H";

        uint32_t last_fg = 0xFFFFFFFFu;
        uint32_t last_bg = 0xFFFFFFFFu;
        bool last_bold = false;

        for (int y = 0; y < h_; ++y) {
            if (y > 0) frame += "\r\n";
            for (int x = 0; x < w_; ++x) {
                const auto& c = cells_[static_cast<std::size_t>(y * w_ + x)];
                if (c.bold != last_bold) {
                    frame += c.bold ? "\x1b[1m" : "\x1b[22m";
                    last_bold = c.bold;
                }
                if (c.fg != last_fg) {
                    append_rgb(frame, true, c.fg);
                    last_fg = c.fg;
                }
                if (c.bg != last_bg) {
                    append_rgb(frame, false, c.bg);
                    last_bg = c.bg;
                }
                frame += c.ch;
            }
        }
        frame += "\x1b[0m";
        (void)::write(STDOUT_FILENO, frame.data(), frame.size());
    }

private:
    int w_ = 80;
    int h_ = 24;
    std::vector<Cell> cells_;
};

enum class RecState { Idle, Recording, Paused, Processing };

enum class ModalMode { None, Help, Metadata, QuickNote, Clarification, Glossary };

struct KeyEvent {
    enum Type { None, Char, Enter, Esc, Backspace, Tab, Up, Down, CtrlP, CtrlX } type = None;
    char ch = 0;
};

KeyEvent poll_key(int timeout_ms) {
    pollfd pfd{STDIN_FILENO, POLLIN, 0};
    if (::poll(&pfd, 1, timeout_ms) <= 0 || !(pfd.revents & POLLIN)) {
        return {};
    }
    char c = 0;
    if (::read(STDIN_FILENO, &c, 1) != 1) {
        return {};
    }
    if (c == '\r' || c == '\n') return {KeyEvent::Enter, 0};
    if (c == '\t') return {KeyEvent::Tab, 0};
    if (c == 127 || c == '\b') return {KeyEvent::Backspace, 0};
    if (c == 16) return {KeyEvent::CtrlP, 0};
    if (c == 24) return {KeyEvent::CtrlX, 0};
    if (c == 27) {
        pollfd epfd{STDIN_FILENO, POLLIN, 0};
        if (::poll(&epfd, 1, 15) <= 0) {
            return {KeyEvent::Esc, 0};
        }
        char seq[2]{};
        if (::read(STDIN_FILENO, &seq[0], 1) == 1 && seq[0] == '[') {
            if (::read(STDIN_FILENO, &seq[1], 1) == 1) {
                if (seq[1] == 'A') return {KeyEvent::Up, 0};
                if (seq[1] == 'B') return {KeyEvent::Down, 0};
            }
        }
        return {KeyEvent::Esc, 0};
    }
    if (static_cast<unsigned char>(c) >= 32 && static_cast<unsigned char>(c) < 127) {
        return {KeyEvent::Char, c};
    }
    return {};
}

class TuiApp {
public:
    explicit TuiApp(Config cfg) : cfg_(std::move(cfg)) {
        subject_ = "General";
        wave_bars_.assign(64, 0.02);
        refresh_vault(true);
        add_log("Archivist ready (" + cfg_.whisper_model + " · " + cfg_.ollama_model + ")");
    }

    ~TuiApp() {
        player_.stop();
        if (worker_.joinable()) {
            worker_.request_stop();
            worker_.join();
        }
    }

    int run() {
        const auto prev_level = spdlog::get_level();
        spdlog::set_level(spdlog::level::off);
        TermGuard term;

        std::signal(SIGWINCH, handle_sigwinch);
        std::signal(SIGINT, handle_sigint);

        update_size();
        bool quit = false;
        while (!quit && !g_sigint.load(std::memory_order_relaxed)) {
            if (g_resized.exchange(false, std::memory_order_relaxed)) {
                update_size();
            }
            {
                std::lock_guard lock(mu_);
                if (pending_vault_refresh_) {
                    pending_vault_refresh_ = false;
                    refresh_vault(true);
                }
            }
            sample_waveform();
            render();

            const KeyEvent ev = poll_key(33); // ~30 fps idle, smooth zero-CPU sleep
            if (ev.type != KeyEvent::None) {
                handle_key(ev, quit);
            }
        }

        spdlog::set_level(prev_level);
        return 0;
    }

private:
    struct ClarItem {
        std::string question;
        std::string ts;
        double start_sec = 0.0;
        double end_sec = 0.0;
        std::string answer;
    };

    struct GlossItem {
        std::string term;
        bool selected = true;
    };

    void update_size() {
        winsize ws{};
        if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
            screen_.resize(ws.ws_col, ws.ws_row);
        } else {
            screen_.resize(100, 30);
        }
    }

    void add_log(const std::string& msg) {
        std::lock_guard lock(mu_);
        logs_.push_back(now_hms() + "  " + msg);
        if (logs_.size() > 120) {
            logs_.erase(logs_.begin());
        }
    }

    void refresh_vault(bool select_first) {
        vault_items_ = vault::list_vault_entries(cfg_);
        if (select_first || selected_vault_idx_ >= static_cast<int>(vault_items_.size())) {
            selected_vault_idx_ = 0;
        }
        load_selected_preview();
    }

    void load_selected_preview() {
        preview_lines_.clear();
        preview_scroll_ = 0;
        if (selected_vault_idx_ < 0 || selected_vault_idx_ >= static_cast<int>(vault_items_.size())) {
            return;
        }
        const auto& item = vault_items_[static_cast<std::size_t>(selected_vault_idx_)];
        if (item.kind == "audio") {
            preview_lines_.push_back("# Audio Recording");
            preview_lines_.push_back(std::filesystem::path(item.path).filename().string());
            preview_lines_.push_back("");
            preview_lines_.push_back("Press O to transcribe & generate Obsidian note.");
            return;
        }
        std::ifstream ifs(item.path);
        if (!ifs) return;
        std::string line;
        bool in_fm = false;
        bool fm_checked = false;
        while (std::getline(ifs, line)) {
            if (!fm_checked) {
                fm_checked = true;
                if (line == "---") { in_fm = true; continue; }
            } else if (in_fm) {
                if (line == "---") in_fm = false;
                continue;
            }
            preview_lines_.push_back(line);
        }
    }

    void sample_waveform() {
        const double now = std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (rec_state_ == RecState::Recording) {
            const auto m = recorder_.metrics();
            const double val = std::clamp(m.rms_level / 100.0, 0.03, 1.0);
            wave_bars_.erase(wave_bars_.begin());
            wave_bars_.push_back(val);
            if (m.clipped) {
                clip_until_ = now + 1.5;
            }
        } else if (now - last_idle_tick_ > 0.08) {
            last_idle_tick_ = now;
            wave_bars_.erase(wave_bars_.begin());
            wave_bars_.push_back(0.02);
        }
    }

    void start_recording() {
        if (rec_state_ != RecState::Idle) {
            add_log("Already recording or processing.");
            return;
        }
        quick_notes_.clear();
        captured_slides_.clear();
        const auto tmp_wav = std::filesystem::temp_directory_path() / ("archivist_rec_" + timestamp_slug() + ".wav");
        auto res = recorder_.start(tmp_wav, cfg_.input_device, !cfg_.loopback_device.empty());
        if (!res) {
            add_log("Record error: " + res.error());
            return;
        }
        pending_audio_path_ = tmp_wav;
        rec_state_ = RecState::Recording;
        {
            std::lock_guard lock(mu_);
            pipe_step_ = 1;
            pipe_progress_ = 0.12f;
            pipe_stage_ = "Step 1/5: Recording 48 kHz audio...";
        }
        add_log("Recording started (" + subject_ + ").");
    }

    void toggle_pause() {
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

    void stop_and_analyze() {
        if (rec_state_ != RecState::Recording && rec_state_ != RecState::Paused) {
            return;
        }
        auto stopped = recorder_.stop();
        if (!stopped) {
            rec_state_ = RecState::Idle;
            add_log("Stop error: " + stopped.error());
            return;
        }
        const std::string subj = subject_.empty() ? "General" : subject_;
        const auto final_wav = cfg_.audio_dir() / (timestamp_slug() + "_" + sanitize_slug(subj) + ".wav");
        std::error_code ec;
        std::filesystem::create_directories(final_wav.parent_path(), ec);
        std::filesystem::rename(pending_audio_path_, final_wav, ec);
        if (ec) {
            std::filesystem::copy_file(pending_audio_path_, final_wav, std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::remove(pending_audio_path_, ec);
        }
        rec_state_ = RecState::Processing;
        run_pipeline_async(final_wav, subj, teacher_, quick_notes_, captured_slides_, false);
    }

    void capture_slide() {
        const double elapsed = recorder_.metrics().elapsed_sec;
        auto res = slides::capture_slide_screenshot(cfg_, elapsed, captured_slides_.size() + 1);
        if (!res) {
            add_log("Slide error: " + res.error());
            return;
        }
        captured_slides_.push_back(*res);
        add_log("Slide " + res->filename + " @ " + transcribe::format_ts(elapsed));
    }

    void process_selected_wav() {
        if (rec_state_ != RecState::Idle) {
            add_log("Wait until current task finishes.");
            return;
        }
        if (selected_vault_idx_ < 0 || selected_vault_idx_ >= static_cast<int>(vault_items_.size())) return;
        const auto& item = vault_items_[static_cast<std::size_t>(selected_vault_idx_)];
        if (item.kind != "audio") {
            add_log("Select a [WAV] item in Vault first.");
            return;
        }
        rec_state_ = RecState::Processing;
        run_pipeline_async(item.path, subject_.empty() ? "General" : subject_, teacher_, {}, {}, false);
    }

    void run_pipeline_async(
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
                std::lock_guard lock(mu_);
                pipe_step_ = 2;
                pipe_progress_ = 0.25f;
                pipe_stage_ = "Step 2/5: Transcribing with Whisper...";
            }

            const std::string prompt = glossary::build_whisper_initial_prompt(subject, teacher);
            auto tx = transcribe::transcribe_audio(
                cfg_, audio_path, prompt, force_retranscribe,
                [this](int pct, const std::string& st) {
                    std::lock_guard lock(mu_);
                    pipe_progress_ = 0.25f + (static_cast<float>(pct) / 100.0f) * 0.35f;
                    pipe_stage_ = "Step 2/5: " + st;
                });
            if (!tx) {
                add_log("Whisper error: " + tx.error());
                std::lock_guard lock(mu_);
                pipe_stage_ = "Error: " + tx.error();
                rec_state_ = RecState::Idle;
                return;
            }

            {
                std::lock_guard lock(mu_);
                pipe_step_ = 3;
                pipe_progress_ = 0.65f;
                pipe_stage_ = "Step 3/5: Analyzing with " + cfg_.ollama_model + "...";
            }

            const std::string slides_ctx = slides::format_slides_context(slides);
            auto analysis = notes::analyze_segments(
                cfg_, tx->segments, subject, tx->language, qnotes, slides_ctx,
                [this](const std::string& msg) {
                    std::lock_guard lock(mu_);
                    pipe_progress_ = 0.78f;
                    pipe_stage_ = "Step 3/5: " + msg;
                    logs_.push_back(now_hms() + "  " + msg);
                });
            if (!analysis) {
                add_log("Ollama error: " + analysis.error());
                std::lock_guard lock(mu_);
                pipe_stage_ = "Error: " + analysis.error();
                rec_state_ = RecState::Idle;
                return;
            }

            {
                std::lock_guard lock(mu_);
                pipe_step_ = 4;
                pipe_progress_ = 0.90f;
                pipe_stage_ = "Step 4/5: Vault RAG & Markdown...";
            }

            auto written = vault::write_obsidian_note(cfg_, *analysis, *tx, subject, teacher, audio_path, qnotes);
            if (!written) {
                add_log("Vault error: " + written.error());
                rec_state_ = RecState::Idle;
                return;
            }

            auto related = rag::find_related_and_index(cfg_, *written, analysis->title, analysis->structured.summary);
            if (!related.empty()) {
                auto updated = vault::write_obsidian_note(
                    cfg_, *analysis, *tx, subject, teacher, audio_path, qnotes, related, *written);
                if (updated) written = *updated;
            }

            auto candidate_terms = notes::extract_candidate_glossary_terms(
                cfg_, subject, analysis->structured.summary, glossary::load_glossary_terms(subject));

            {
                std::lock_guard lock(mu_);
                pipe_step_ = 5;
                pipe_progress_ = 1.0f;
                pipe_stage_ = "Step 5/5: Saved " + written->filename().string();
                logs_.push_back(now_hms() + "  Saved " + written->filename().string());
                pending_vault_refresh_ = true;
                pending_subject_ = subject;
                pending_teacher_ = teacher;
                pending_related_ = std::move(related);

                pending_glossary_.clear();
                for (const auto& t : candidate_terms) {
                    pending_glossary_.push_back({t, true});
                }

                if (!analysis->questions.empty()) {
                    pending_note_path_ = *written;
                    pending_audio_path_ = audio_path;
                    pending_tx_ = *tx;
                    pending_working_text_ = analysis->working_text;
                    pending_qnotes_ = qnotes;
                    pending_clarifications_.clear();
                    for (const auto& q : analysis->questions) {
                        const auto sec = q.ts ? notes::parse_ts_to_seconds(*q.ts) : std::nullopt;
                        pending_clarifications_.push_back(ClarItem{
                            .question = q.question,
                            .ts = q.ts.value_or(""),
                            .start_sec = sec ? std::max(0.0, *sec - 4.0) : 0.0,
                            .end_sec = sec ? (*sec + 8.0) : 12.0,
                            .answer = {},
                        });
                    }
                    clar_idx_ = 0;
                    modal_ = ModalMode::Clarification;
                } else if (!pending_glossary_.empty()) {
                    gloss_idx_ = 0;
                    modal_ = ModalMode::Glossary;
                }
            }
            rec_state_ = RecState::Idle;
        });
    }

    void submit_clarifications() {
        std::vector<std::pair<std::string, std::string>> pairs;
        for (const auto& c : pending_clarifications_) {
            if (!c.answer.empty()) {
                pairs.emplace_back(c.question, c.answer);
            }
        }
        player_.stop();
        modal_ = pending_glossary_.empty() ? ModalMode::None : ModalMode::Glossary;
        gloss_idx_ = 0;
        if (pairs.empty()) return;

        rec_state_ = RecState::Processing;
        if (worker_.joinable()) worker_.join();
        worker_ = std::jthread([this, pairs = std::move(pairs)](std::stop_token) {
            auto refined = notes::refine_with_clarifications(
                cfg_, pending_working_text_, pending_subject_, pending_tx_.language,
                pending_qnotes_, "", pairs,
                [this](const std::string& msg) {
                    std::lock_guard lock(mu_);
                    pipe_stage_ = "Refining: " + msg;
                });
            if (refined) {
                (void)vault::write_obsidian_note(
                    cfg_, *refined, pending_tx_, pending_subject_, pending_teacher_,
                    pending_audio_path_, pending_qnotes_, pending_related_, pending_note_path_);
                std::lock_guard lock(mu_);
                pipe_stage_ = "Done! Refined note saved.";
                pending_vault_refresh_ = true;
            }
            rec_state_ = RecState::Idle;
        });
    }

    void handle_key(const KeyEvent& ev, bool& quit) {
        if (modal_ == ModalMode::Help) {
            if (ev.type == KeyEvent::Esc || (ev.type == KeyEvent::Char && (ev.ch == '?' || ev.ch == 'q' || ev.ch == 'Q'))) {
                modal_ = ModalMode::None;
            }
            return;
        }

        if (modal_ == ModalMode::QuickNote) {
            if (ev.type == KeyEvent::Esc) {
                modal_ = ModalMode::None;
                quick_note_buf_.clear();
            } else if (ev.type == KeyEvent::Enter) {
                if (!quick_note_buf_.empty()) {
                    quick_notes_.push_back({recorder_.metrics().elapsed_sec, quick_note_buf_});
                    add_log("Quick note saved @ " + transcribe::format_ts(recorder_.metrics().elapsed_sec));
                    quick_note_buf_.clear();
                }
                modal_ = ModalMode::None;
            } else if (ev.type == KeyEvent::Backspace) {
                if (!quick_note_buf_.empty()) quick_note_buf_.pop_back();
            } else if (ev.type == KeyEvent::Char) {
                quick_note_buf_.push_back(ev.ch);
            }
            return;
        }

        if (modal_ == ModalMode::Metadata) {
            auto& target = (meta_field_ == 0) ? subject_edit_ : teacher_edit_;
            if (ev.type == KeyEvent::Esc) {
                modal_ = ModalMode::None;
            } else if (ev.type == KeyEvent::Tab || ev.type == KeyEvent::Up || ev.type == KeyEvent::Down) {
                meta_field_ = 1 - meta_field_;
            } else if (ev.type == KeyEvent::Enter) {
                subject_ = subject_edit_.empty() ? "General" : subject_edit_;
                teacher_ = teacher_edit_;
                modal_ = ModalMode::None;
                add_log("Metadata: " + subject_ + (teacher_.empty() ? "" : " · " + teacher_));
            } else if (ev.type == KeyEvent::Backspace) {
                if (!target.empty()) target.pop_back();
            } else if (ev.type == KeyEvent::Char) {
                target.push_back(ev.ch);
            }
            return;
        }

        if (modal_ == ModalMode::Clarification) {
            if (ev.type == KeyEvent::Esc) {
                player_.stop();
                modal_ = pending_glossary_.empty() ? ModalMode::None : ModalMode::Glossary;
                gloss_idx_ = 0;
            } else if (ev.type == KeyEvent::Enter) {
                submit_clarifications();
            } else if (ev.type == KeyEvent::Tab || ev.type == KeyEvent::Down) {
                if (!pending_clarifications_.empty())
                    clar_idx_ = (clar_idx_ + 1) % static_cast<int>(pending_clarifications_.size());
            } else if (ev.type == KeyEvent::Up) {
                if (!pending_clarifications_.empty())
                    clar_idx_ = (clar_idx_ - 1 + static_cast<int>(pending_clarifications_.size())) % static_cast<int>(pending_clarifications_.size());
            } else if (ev.type == KeyEvent::CtrlP) {
                if (!pending_clarifications_.empty() && std::filesystem::exists(pending_audio_path_)) {
                    const auto& c = pending_clarifications_[static_cast<std::size_t>(clar_idx_)];
                    (void)player_.play_range(pending_audio_path_, c.start_sec, c.end_sec);
                }
            } else if (ev.type == KeyEvent::CtrlX) {
                player_.stop();
            } else if (ev.type == KeyEvent::Backspace) {
                if (!pending_clarifications_.empty() && !pending_clarifications_[static_cast<std::size_t>(clar_idx_)].answer.empty()) {
                    pending_clarifications_[static_cast<std::size_t>(clar_idx_)].answer.pop_back();
                }
            } else if (ev.type == KeyEvent::Char && !pending_clarifications_.empty()) {
                pending_clarifications_[static_cast<std::size_t>(clar_idx_)].answer.push_back(ev.ch);
            }
            return;
        }

        if (modal_ == ModalMode::Glossary) {
            if (ev.type == KeyEvent::Esc) {
                modal_ = ModalMode::None;
                pending_glossary_.clear();
            } else if (ev.type == KeyEvent::Up && !pending_glossary_.empty()) {
                gloss_idx_ = (gloss_idx_ - 1 + static_cast<int>(pending_glossary_.size())) % static_cast<int>(pending_glossary_.size());
            } else if ((ev.type == KeyEvent::Down || ev.type == KeyEvent::Tab) && !pending_glossary_.empty()) {
                gloss_idx_ = (gloss_idx_ + 1) % static_cast<int>(pending_glossary_.size());
            } else if (ev.type == KeyEvent::Char && ev.ch == ' ' && !pending_glossary_.empty()) {
                pending_glossary_[static_cast<std::size_t>(gloss_idx_)].selected =
                    !pending_glossary_[static_cast<std::size_t>(gloss_idx_)].selected;
            } else if (ev.type == KeyEvent::Enter) {
                std::vector<std::string> chosen;
                for (const auto& g : pending_glossary_) {
                    if (g.selected) chosen.push_back(g.term);
                }
                auto added = glossary::append_glossary_terms(pending_subject_, chosen);
                if (added) add_log("Added " + std::to_string(*added) + " glossary term(s).");
                modal_ = ModalMode::None;
                pending_glossary_.clear();
            }
            return;
        }

        // Global shortcuts (when no modal/input active)
        if (ev.type == KeyEvent::Tab) {
            focus_preview_ = !focus_preview_;
            return;
        }
        if (ev.type == KeyEvent::Up) {
            nav_up();
            return;
        }
        if (ev.type == KeyEvent::Down) {
            nav_down();
            return;
        }
        if (ev.type != KeyEvent::Char) return;

        switch (ev.ch) {
            case 'r': case 'R': start_recording(); break;
            case 'p': case 'P': case ' ': toggle_pause(); break;
            case 's': case 'S': stop_and_analyze(); break;
            case 'c': case 'C': capture_slide(); break;
            case 'n': case 'N':
                quick_note_buf_.clear();
                modal_ = ModalMode::QuickNote;
                break;
            case 'e': case 'E':
                subject_edit_ = subject_;
                teacher_edit_ = teacher_;
                meta_field_ = 0;
                modal_ = ModalMode::Metadata;
                break;
            case 'o': case 'O': process_selected_wav(); break;
            case 'j': case 'J': nav_down(); break;
            case 'k': case 'K': nav_up(); break;
            case '?': modal_ = ModalMode::Help; break;
            case 'q': case 'Q': quit = true; break;
            default: break;
        }
    }

    void nav_down() {
        if (focus_preview_) {
            if (preview_scroll_ + 1 < static_cast<int>(preview_lines_.size())) ++preview_scroll_;
        } else if (!vault_items_.empty()) {
            selected_vault_idx_ = std::min(static_cast<int>(vault_items_.size()) - 1, selected_vault_idx_ + 1);
            load_selected_preview();
        }
    }

    void nav_up() {
        if (focus_preview_) {
            preview_scroll_ = std::max(0, preview_scroll_ - 1);
        } else if (!vault_items_.empty()) {
            selected_vault_idx_ = std::max(0, selected_vault_idx_ - 1);
            load_selected_preview();
        }
    }

    void render() {
        const int W = screen_.width();
        const int H = screen_.height();
        screen_.clear(pal::kBgBase);

        // Top sleek header bar (3 rows)
        const std::string title = "ARCHIVIST  " + subject_ + (teacher_.empty() ? "" : " · " + teacher_);
        const std::string right_badge = "● 48kHz  " + now_hms();
        const uint32_t hdr_dot = (rec_state_ == RecState::Recording) ? pal::kRed
                               : (rec_state_ == RecState::Processing) ? pal::kBlue
                               : pal::kGreen;
        screen_.draw_rounded_box(0, 0, W, 3, title, pal::kBorderDim, pal::kBgPanel, pal::kText, right_badge, hdr_dot);
        screen_.print(2, 1,
            " Whisper: " + cfg_.whisper_model + " (" + cfg_.language + ")   ·   LLM: " + cfg_.ollama_model +
            "   ·   Vault: " + cfg_.vault_dir().filename().string(),
            pal::kMuted, pal::kBgPanel, false, W - 4);

        // 2x2 Bento Grid
        const int body_y = 3;
        const int body_h = std::max(10, H - 4);
        const int top_h = body_h / 2;
        const int bot_h = body_h - top_h;
        const int left_w = W / 2;
        const int right_w = W - left_w;

        render_recorder_panel(0, body_y, left_w, top_h);
        render_pipeline_panel(left_w, body_y, right_w, top_h);
        render_notes_panel(0, body_y + top_h, left_w, bot_h);
        render_vault_panel(left_w, body_y + top_h, right_w, bot_h);

        // Bottom sleek keybar
        screen_.fill_rect(0, H - 1, W, 1, pal::kBgPanel);
        screen_.print(1, H - 1,
            " R Rec · P/Space Pause · S Stop · C Slide · N Note · E Meta · J/K Nav · O WAV · Tab Focus · ? Help · Q Quit",
            pal::kMuted, pal::kBgPanel, false, W - 2);

        if (modal_ != ModalMode::None) {
            render_modal();
        }

        screen_.flush();
    }

    void render_recorder_panel(int x, int y, int w, int h) {
        const auto m = recorder_.metrics();
        std::string badge = "IDLE";
        uint32_t badge_fg = pal::kMuted;
        uint32_t border_fg = pal::kBorderDim;
        if (rec_state_ == RecState::Recording) {
            badge = "● REC " + transcribe::format_ts(m.elapsed_sec);
            badge_fg = pal::kRed;
            border_fg = pal::kRed;
        } else if (rec_state_ == RecState::Paused) {
            badge = "⏸ PAUSED " + transcribe::format_ts(m.elapsed_sec);
            badge_fg = pal::kAmber;
            border_fg = pal::kAmber;
        } else if (rec_state_ == RecState::Processing) {
            badge = "◌ PROCESSING";
            badge_fg = pal::kBlue;
            border_fg = pal::kBlue;
        }

        screen_.draw_rounded_box(x, y, w, h, "1 · Recorder", border_fg, pal::kBgPanel, pal::kCyan, badge, badge_fg);

        const int wave_h = std::max(2, h - 4);
        screen_.draw_braille_wave(x + 2, y + 1, std::max(4, w - 4), wave_h, wave_bars_, pal::kBgPanel);

        // Sleek RMS + Peak meter at bottom of panel
        const int my = y + h - 2;
        const int bar_w = std::max(8, w - 26);
        const int filled = std::clamp(static_cast<int>(std::round((m.rms_level / 100.0) * bar_w)), 0, bar_w);
        screen_.print(x + 2, my, "RMS ", pal::kMuted, pal::kBgPanel);
        for (int i = 0; i < bar_w; ++i) {
            const uint32_t fg = (i < filled) ? (i > bar_w * 0.8 ? pal::kRed : i > bar_w * 0.55 ? pal::kAmber : pal::kGreen) : pal::kDim;
            screen_.put(x + 6 + i, my, i < filled ? "━" : "─", fg, pal::kBgPanel);
        }
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (now < clip_until_) {
            screen_.print(x + 7 + bar_w, my, " CLIP! ", pal::kText, pal::kRed, true);
        } else {
            char pk[20];
            std::snprintf(pk, sizeof(pk), " pk %.2f", m.peak);
            screen_.print(x + 7 + bar_w, my, pk, pal::kMuted, pal::kBgPanel);
        }
    }

    void render_pipeline_panel(int x, int y, int w, int h) {
        std::string stage;
        float prog = 0.0f;
        int step = 0;
        std::vector<std::string> logs_copy;
        {
            std::lock_guard lock(mu_);
            stage = pipe_stage_;
            prog = pipe_progress_;
            step = pipe_step_;
            logs_copy = logs_;
        }

        screen_.draw_rounded_box(x, y, w, h, "2 · Pipeline & Logs",
            step > 0 && step < 5 ? pal::kBlue : pal::kBorderDim, pal::kBgPanel, pal::kCyan);

        // 5-step pill stepper
        static constexpr const char* kSteps[5] = {"① Audio", "② Whisper", "③ LLM", "④ RAG", "⑤ Vault"};
        int sx = x + 2;
        for (int i = 0; i < 5; ++i) {
            const uint32_t fg = (step > i + 1) ? pal::kGreen : (step == i + 1) ? pal::kBlue : pal::kDim;
            sx += screen_.print(sx, y + 1, kSteps[i], fg, pal::kBgPanel, step == i + 1, x + w - 2 - sx);
            if (i < 4 && sx + 3 < x + w - 2) {
                sx += screen_.print(sx, y + 1, " ─ ", pal::kBorderDim, pal::kBgPanel);
            }
        }

        // Smooth progress bar
        const int bw = std::max(8, w - 14);
        const int filled = std::clamp(static_cast<int>(std::round(prog * bw)), 0, bw);
        for (int i = 0; i < bw; ++i) {
            screen_.put(x + 2 + i, y + 2, i < filled ? "━" : "─", i < filled ? pal::kBlue : pal::kDim, pal::kBgPanel);
        }
        char pct[12];
        std::snprintf(pct, sizeof(pct), " %3d%%", static_cast<int>(std::round(prog * 100.0f)));
        screen_.print(x + 2 + bw, y + 2, pct, pal::kText, pal::kBgPanel, true);

        screen_.print(x + 2, y + 3, stage, pal::kAmber, pal::kBgPanel, false, w - 4);

        const int log_rows = std::max(0, h - 5);
        const int start = std::max(0, static_cast<int>(logs_copy.size()) - log_rows);
        for (int r = 0; r < log_rows; ++r) {
            if (start + r < static_cast<int>(logs_copy.size())) {
                screen_.print(x + 2, y + 4 + r, logs_copy[static_cast<std::size_t>(start + r)], pal::kMuted, pal::kBgPanel, false, w - 4);
            }
        }
    }

    void render_notes_panel(int x, int y, int w, int h) {
        const bool editing = (modal_ == ModalMode::QuickNote);
        screen_.draw_rounded_box(x, y, w, h, "3 · Class Notes & Slides",
            editing ? pal::kAmber : pal::kBorderDim, pal::kBgPanel, pal::kCyan,
            "N Note · C Slide", pal::kDim);

        int row = y + 1;
        const int max_row = y + h - 3;
        if (quick_notes_.empty() && captured_slides_.empty()) {
            screen_.print(x + 2, row, "Press N for a quick note, or C to capture a slide.", pal::kDim, pal::kBgPanel, false, w - 4);
        } else {
            for (const auto& qn : quick_notes_) {
                if (row >= max_row) break;
                const std::string ts = "[" + transcribe::format_ts(qn.timestamp_sec) + "] ";
                const int used = screen_.print(x + 2, row, ts, pal::kAmber, pal::kBgPanel, true, w - 4);
                screen_.print(x + 2 + used, row, qn.text, pal::kText, pal::kBgPanel, false, w - 4 - used);
                ++row;
            }
            for (const auto& sl : captured_slides_) {
                if (row >= max_row) break;
                const std::string ts = "[" + transcribe::format_ts(sl.timestamp_sec) + " Slide] ";
                const int used = screen_.print(x + 2, row, ts, pal::kGreen, pal::kBgPanel, true, w - 4);
                const std::string txt = sl.ocr_text.empty() ? sl.filename : (sl.filename + ": " + sl.ocr_text);
                screen_.print(x + 2 + used, row, txt, pal::kMuted, pal::kBgPanel, false, w - 4 - used);
                ++row;
            }
        }

        // Bottom inline input bar
        const int iy = y + h - 2;
        if (editing) {
            screen_.fill_rect(x + 2, iy, w - 4, 1, pal::kBgElevated);
            screen_.print(x + 2, iy, "Note> " + quick_note_buf_ + "▏", pal::kText, pal::kBgElevated, false, w - 4);
        } else {
            screen_.print(x + 2, iy, "Press N to add timestamped quick note...", pal::kDim, pal::kBgPanel, false, w - 4);
        }
    }

    void render_vault_panel(int x, int y, int w, int h) {
        screen_.draw_rounded_box(x, y, w, h, "4 · Obsidian Vault",
            focus_preview_ ? pal::kBlue : pal::kBorderDim, pal::kBgPanel, pal::kCyan,
            focus_preview_ ? "Preview Focus" : "List Focus", pal::kMuted);

        const int list_w = std::clamp(w / 3, 18, 30);
        const int rows = std::max(1, h - 2);
        const int start = std::max(0, selected_vault_idx_ - rows + 2);

        for (int r = 0; r < rows; ++r) {
            const int idx = start + r;
            if (idx < static_cast<int>(vault_items_.size())) {
                const auto& item = vault_items_[static_cast<std::size_t>(idx)];
                const bool sel = (idx == selected_vault_idx_);
                const uint32_t bg = sel ? pal::kBgSelect : pal::kBgPanel;
                const uint32_t fg = sel ? pal::kText : (item.kind == "audio" ? pal::kAmber : pal::kMuted);
                if (sel) screen_.fill_rect(x + 1, y + 1 + r, list_w - 1, 1, bg);
                const std::string lbl = (item.kind == "audio" ? "♪ " : "• ") + item.name;
                screen_.print(x + 2, y + 1 + r, lbl, fg, bg, sel, list_w - 2);
            }
            screen_.put(x + list_w, y + 1 + r, "│", pal::kBorderDim, pal::kBgPanel);
        }

        const int px = x + list_w + 2;
        const int pw = std::max(4, w - list_w - 3);
        for (int r = 0; r < rows; ++r) {
            const int li = preview_scroll_ + r;
            if (li >= static_cast<int>(preview_lines_.size())) break;
            const std::string& line = preview_lines_[static_cast<std::size_t>(li)];
            if (line.rfind("# ", 0) == 0) {
                screen_.print(px, y + 1 + r, line.substr(2), pal::kText, pal::kBgPanel, true, pw);
            } else if (line.rfind("## ", 0) == 0) {
                screen_.print(px, y + 1 + r, line.substr(3), pal::kBlue, pal::kBgPanel, true, pw);
            } else if (line.rfind("> ", 0) == 0) {
                screen_.print(px, y + 1 + r, "│ " + line.substr(2), pal::kPurple, pal::kBgPanel, false, pw);
            } else if (line.rfind("- ", 0) == 0) {
                screen_.print(px, y + 1 + r, "• " + line.substr(2), pal::kCyan, pal::kBgPanel, false, pw);
            } else {
                screen_.print(px, y + 1 + r, line, pal::kMuted, pal::kBgPanel, false, pw);
            }
        }
    }

    void render_modal() {
        const int W = screen_.width();
        const int H = screen_.height();
        if (modal_ == ModalMode::QuickNote) return;

        const int mw = std::min(W - 4, 68);
        const int mh = std::min(H - 4, 18);
        const int mx = (W - mw) / 2;
        const int my = (H - mh) / 2;

        if (modal_ == ModalMode::Help) {
            screen_.draw_rounded_box(mx, my, mw, mh, "Keyboard Shortcuts", pal::kBlue, pal::kBgElevated, pal::kText, "Esc Close", pal::kMuted);
            static constexpr const char* kLines[] = {
                "R          Start 48 kHz recording (with loopback if configured)",
                "P / Space  Pause or resume recording",
                "S          Stop recording & run Whisper + Ollama + RAG",
                "C          Capture slide screenshot + Tesseract OCR",
                "N          Add timestamped quick note",
                "E          Edit Subject & Teacher metadata",
                "J / K      Navigate Vault list or scroll Markdown preview",
                "O          Transcribe & analyze selected [WAV] file",
                "Tab        Toggle Vault List / Markdown Preview focus",
                "?          Toggle this Help overlay",
                "Q          Quit Archivist",
            };
            for (int i = 0; i < 11 && i + 2 < mh - 1; ++i) {
                screen_.print(mx + 3, my + 2 + i, kLines[i], pal::kText, pal::kBgElevated, false, mw - 6);
            }
            return;
        }

        if (modal_ == ModalMode::Metadata) {
            screen_.draw_rounded_box(mx, my, mw, 10, "Lecture Metadata", pal::kBlue, pal::kBgElevated, pal::kText, "Enter Save", pal::kGreen);
            screen_.print(mx + 3, my + 2, "Subject:", meta_field_ == 0 ? pal::kBlue : pal::kMuted, pal::kBgElevated, meta_field_ == 0);
            screen_.fill_rect(mx + 13, my + 2, mw - 16, 1, pal::kBgPanel);
            screen_.print(mx + 14, my + 2, subject_edit_ + (meta_field_ == 0 ? "▏" : ""), pal::kText, pal::kBgPanel, false, mw - 18);

            screen_.print(mx + 3, my + 4, "Teacher:", meta_field_ == 1 ? pal::kBlue : pal::kMuted, pal::kBgElevated, meta_field_ == 1);
            screen_.fill_rect(mx + 13, my + 4, mw - 16, 1, pal::kBgPanel);
            screen_.print(mx + 14, my + 4, teacher_edit_ + (meta_field_ == 1 ? "▏" : ""), pal::kText, pal::kBgPanel, false, mw - 18);

            screen_.print(mx + 3, my + 7, "Tab Switch Field · Enter Save · Esc Cancel", pal::kDim, pal::kBgElevated, false, mw - 6);
            return;
        }

        if (modal_ == ModalMode::Clarification) {
            screen_.draw_rounded_box(mx, my, mw, mh, "AI Clarification", pal::kAmber, pal::kBgElevated, pal::kText, "Enter Refine · Esc Skip", pal::kMuted);
            if (pending_clarifications_.empty()) return;
            const auto& c = pending_clarifications_[static_cast<std::size_t>(clar_idx_)];
            screen_.print(mx + 3, my + 2, "Question " + std::to_string(clar_idx_ + 1) + "/" + std::to_string(pending_clarifications_.size()) +
                (c.ts.empty() ? "" : "  [" + c.ts + "]"), pal::kAmber, pal::kBgElevated, true, mw - 6);
            screen_.print(mx + 3, my + 4, c.question, pal::kText, pal::kBgElevated, false, mw - 6);
            screen_.print(mx + 3, my + 6, "Answer:", pal::kCyan, pal::kBgElevated);
            screen_.fill_rect(mx + 3, my + 7, mw - 6, 1, pal::kBgPanel);
            screen_.print(mx + 4, my + 7, c.answer + "▏", pal::kText, pal::kBgPanel, false, mw - 8);
            screen_.print(mx + 3, my + mh - 3, "Ctrl+P Play Audio Snippet · Ctrl+X Stop · Tab Next Question", pal::kDim, pal::kBgElevated, false, mw - 6);
            return;
        }

        if (modal_ == ModalMode::Glossary) {
            screen_.draw_rounded_box(mx, my, mw, mh, "Glossary Terms (" + pending_subject_ + ")", pal::kGreen, pal::kBgElevated, pal::kText, "Space Toggle · Enter Save", pal::kMuted);
            const int rows = mh - 4;
            for (int r = 0; r < rows && r < static_cast<int>(pending_glossary_.size()); ++r) {
                const auto& g = pending_glossary_[static_cast<std::size_t>(r)];
                const bool sel = (r == gloss_idx_);
                const uint32_t bg = sel ? pal::kBgSelect : pal::kBgElevated;
                if (sel) screen_.fill_rect(mx + 2, my + 2 + r, mw - 4, 1, bg);
                screen_.print(mx + 3, my + 2 + r, std::string(g.selected ? "[x] " : "[ ] ") + g.term,
                    g.selected ? pal::kGreen : pal::kMuted, bg, sel, mw - 6);
            }
        }
    }

    Config cfg_;
    Screen screen_;
    RecState rec_state_ = RecState::Idle;
    ModalMode modal_ = ModalMode::None;

    audio::AudioRecorder recorder_;
    audio::AudioPlayer player_;

    std::string subject_;
    std::string teacher_;
    std::string subject_edit_;
    std::string teacher_edit_;
    int meta_field_ = 0;
    std::string quick_note_buf_;

    std::vector<notes::QuickNote> quick_notes_;
    std::vector<slides::SlideCapture> captured_slides_;
    std::vector<double> wave_bars_;
    double last_idle_tick_ = 0.0;
    double clip_until_ = 0.0;

    std::vector<vault::VaultEntry> vault_items_;
    int selected_vault_idx_ = 0;
    std::vector<std::string> preview_lines_;
    bool focus_preview_ = false;
    int preview_scroll_ = 0;

    std::mutex mu_;
    std::string pipe_stage_ = "Idle";
    float pipe_progress_ = 0.0f;
    int pipe_step_ = 0;
    std::vector<std::string> logs_;
    bool pending_vault_refresh_ = false;

    std::filesystem::path pending_note_path_;
    std::filesystem::path pending_audio_path_;
    transcribe::TranscriptionResult pending_tx_;
    std::string pending_working_text_;
    std::string pending_subject_;
    std::string pending_teacher_;
    std::vector<notes::QuickNote> pending_qnotes_;
    std::vector<std::string> pending_related_;
    std::vector<ClarItem> pending_clarifications_;
    int clar_idx_ = 0;
    std::vector<GlossItem> pending_glossary_;
    int gloss_idx_ = 0;

    std::jthread worker_;
};

} // namespace

int run_tui(Config cfg) {
    TuiApp app(std::move(cfg));
    return app.run();
}

} // namespace archivist::ui
