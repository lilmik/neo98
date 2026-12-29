// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <filesystem>
#include <string>

namespace N98Drives {
// A machine owns C, C.registry and an optional writable sibling D. Do not
// mount a host link, or look outside a machine for arbitrary test roots.
inline std::string Data(const char *system)
{
    namespace fs = std::filesystem;
    if (!system || !*system) return {};
    fs::path c(system);
    if (!c.has_filename()) c = c.parent_path();
    if (c.filename() != "C") return {};
    const auto d = c.parent_path() / "D";
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(d, ec)) ? d.string() : std::string{};
}
}
