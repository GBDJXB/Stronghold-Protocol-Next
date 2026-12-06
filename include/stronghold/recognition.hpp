#pragma once
#include "stronghold/capture.hpp"

namespace stronghold {
enum class ArchiveFormat { WgcRecord, ArkocrFrame };
// Historical archive data only: source QPC timestamps are not current-process freshness.
struct LoadedCapture {
    std::string id;
    fs::path directory;
    Capture capture;
    std::string metadata_json;
    ArchiveFormat format = ArchiveFormat::WgcRecord;
};
LoadedCapture load_capture_archive(const fs::path& directory);
LoadedCapture load_arkocr_frame(const fs::path& package_directory, int index);
}
