#include "archivist/archivist_core.h"
#include "archivist/config.h"
#include "archivist_ui/tui.h"

#include <iostream>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>

namespace {

void print_usage() {
    std::cout
        << "Archivist v" << archivist_version() << "\n"
        << "Usage:\n"
        << "  archivist --headless --version\n"
        << "  archivist --headless <lecture.wav> --out <note.md> [--subject <name>] [--teacher <name>] [--force]\n";
}

} // namespace

int main(int argc, char** argv) {
    bool headless = false;
    bool show_version = false;
    bool force = false;
    std::string wav_path;
    std::string out_path;
    std::string subject = "General";
    std::string teacher;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--headless") {
            headless = true;
        } else if (arg == "--version" || arg == "-V") {
            show_version = true;
        } else if (arg == "--force") {
            force = true;
        } else if (arg == "--out" && i + 1 < argc) {
            out_path = argv[++i];
        } else if (arg == "--subject" && i + 1 < argc) {
            subject = argv[++i];
        } else if (arg == "--teacher" && i + 1 < argc) {
            teacher = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        } else if (!arg.starts_with('-')) {
            wav_path = std::string(arg);
        }
    }

    if (show_version) {
        std::cout << "archivist " << archivist_version() << " (headless core)\n";
        return 0;
    }

    if (!headless) {
        auto cfg = archivist::load_config();
        if (!cfg) {
            std::cerr << "Config error: " << cfg.error() << "\n";
            return 1;
        }
        return archivist::ui::run_tui(*cfg);
    }

    if (wav_path.empty() || out_path.empty()) {
        std::cerr << "Error: --headless requires <lecture.wav> and --out <note.md>\n";
        return 2;
    }

    auto cfg = archivist::load_config();
    if (!cfg) {
        std::cerr << "Config error: " << cfg.error() << "\n";
        return 1;
    }

    auto* handle = archivist_create(nullptr);
    const int rc = archivist_run_headless(
        handle,
        wav_path.c_str(),
        out_path.c_str(),
        subject.c_str(),
        teacher.c_str(),
        force ? 1 : 0);
    if (rc != 0) {
        std::cerr << "Error: " << archivist_last_error(handle) << "\n";
    }
    archivist_destroy(handle);
    return rc;
}
