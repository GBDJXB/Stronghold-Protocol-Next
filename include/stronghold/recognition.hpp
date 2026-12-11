#pragma once
#include "stronghold/capture.hpp"

namespace stronghold {
struct PackageFrame { std::string package_id; int index = 0; };
// Historical archive data only: source QPC timestamps are not current-process freshness.
struct LoadedCapture {
    std::string id;
    fs::path directory;
    Capture capture;
    std::string metadata_json;
    std::optional<PackageFrame> package_frame;
};
LoadedCapture load_capture_archive(const fs::path& directory);
LoadedCapture load_arkocr_frame(const fs::path& package_directory, int index);
}
