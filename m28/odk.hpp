#pragma once
#include "status.hpp"
#include <filesystem>

namespace m28 {
// Metadata only. Never treat a 32-byte file as proof of a valid key.
inline Reason inspectInput(const std::filesystem::path& path) {
    if (path.empty()) return Reason::NoOdk;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return Reason::MissingFile;
    const auto bytes = std::filesystem::file_size(path, ec);
    if (ec) return Reason::MissingFile;
    return bytes == 32 ? Reason::ProviderUnavailable : Reason::InvalidLength;
}
}
