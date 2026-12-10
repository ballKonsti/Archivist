#include "archivist/slides.h"
#include "archivist/transcribe.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace archivist::slides {

namespace {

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

bool binary_in_path(const char* name) {
#ifdef _WIN32
    (void)name;
    return false;
#else
    const char* path_env = std::getenv("PATH");
    if (!path_env) {
        return false;
    }
    std::stringstream ss(path_env);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        const auto full = std::filesystem::path(dir) / name;
        if (::access(full.c_str(), X_OK) == 0) {
            return true;
        }
    }
    return false;
#endif
}

bool spawn_and_wait(const char* bin, const std::vector<std::string>& args) {
#ifdef _WIN32
    (void)bin;
    (void)args;
    return false;
#else
    const pid_t pid = ::fork();
    if (pid == 0) {
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(bin));
        for (const auto& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);
        ::execvp(bin, argv.data());
        ::_exit(127);
    }
    if (pid < 0) {
        return false;
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

} // namespace

tl::expected<SlideCapture, std::string> capture_slide_screenshot(
    const Config& cfg,
    double elapsed_sec,
    std::size_t index) {
    const auto slides_dir = cfg.vault_dir() / ".archivist" / "slides";
    std::error_code ec;
    std::filesystem::create_directories(slides_dir, ec);
    if (ec) {
        return tl::unexpected("Failed to create slides dir: " + ec.message());
    }

    char idx_buf[8];
    std::snprintf(idx_buf, sizeof(idx_buf), "%02zu", index);
    const std::string filename = timestamp_slug() + "_slide_" + idx_buf + ".png";
    const auto out_path = slides_dir / filename;
    const std::string out_str = out_path.string();

    bool ok = false;
    if (binary_in_path("grim")) {
        ok = spawn_and_wait("grim", {out_str});
    } else if (binary_in_path("scrot")) {
        ok = spawn_and_wait("scrot", {out_str});
    } else if (binary_in_path("gdbus")) {
        ok = spawn_and_wait("gdbus", {
            "call", "--session",
            "--dest", "org.freedesktop.portal.Desktop",
            "--object-path", "/org/freedesktop/portal/desktop",
            "--method", "org.freedesktop.portal.Screenshot.Screenshot",
            "", "{}",
        });
    }

    if (!ok || !std::filesystem::exists(out_path)) {
        return tl::unexpected("Screenshot failed (install grim on Wayland or scrot on X11)");
    }

    return SlideCapture{
        .path = out_str,
        .filename = filename,
        .timestamp_sec = elapsed_sec,
        .ocr_text = run_tesseract_ocr(out_path),
    };
}

std::string run_tesseract_ocr(const std::filesystem::path& image_path) {
    if (!binary_in_path("tesseract") || !std::filesystem::exists(image_path)) {
        return {};
    }
    const auto txt_base = std::filesystem::path(image_path.string() + ".ocr");
    if (!spawn_and_wait("tesseract", {image_path.string(), txt_base.string(), "-l", "deu+eng"})) {
        return {};
    }
    const auto txt_file = std::filesystem::path(txt_base.string() + ".txt");
    FILE* f = std::fopen(txt_file.c_str(), "rb");
    if (!f) {
        return {};
    }
    std::string out;
    char buf[1024];
    while (std::size_t n = std::fread(buf, 1, sizeof(buf), f)) {
        out.append(buf, n);
    }
    std::fclose(f);
    std::error_code ec;
    std::filesystem::remove(txt_file, ec);
    return out;
}

std::string format_slides_context(const std::vector<SlideCapture>& slides) {
    std::string out;
    for (const auto& s : slides) {
        if (s.ocr_text.empty()) {
            continue;
        }
        if (!out.empty()) {
            out += "\n\n";
        }
        out += "[Slide @ " + transcribe::format_ts(s.timestamp_sec) + "]\n" + s.ocr_text;
    }
    return out;
}

} // namespace archivist::slides
