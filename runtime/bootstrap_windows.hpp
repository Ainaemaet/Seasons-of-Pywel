#pragma once

#include <filesystem>

namespace pywel {

enum class HostStatus {
    matching_disk_profile,
    other_process,
    unreadable,
    wrong_size,
    different_profile,
    crypto_error,
};

HostStatus inspect_game_file(const std::filesystem::path& image);
const char* describe_host(HostStatus status) noexcept;

}  // namespace pywel
