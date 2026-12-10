#pragma once

#include "archivist/config.h"

#include <filesystem>
#include <string>
#include <tl/expected.hpp>
#include <vector>

namespace archivist::slides {

struct SlideCapture {
    std::string path;
    std::string filename;
    double timestamp_sec = 0.0;
    std::string ocr_text;
};

[[nodiscard]] tl::expected<SlideCapture, std::string> capture_slide_screenshot(
    const Config& cfg,
    double elapsed_sec,
    std::size_t index);

[[nodiscard]] std::string run_tesseract_ocr(const std::filesystem::path& image_path);
[[nodiscard]] std::string format_slides_context(const std::vector<SlideCapture>& slides);

} // namespace archivist::slides
