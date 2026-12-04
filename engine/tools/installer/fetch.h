// SPDX-License-Identifier: GPL-3.0-or-later
//
// Downloading and unpacking the compiler without Windows' curl.exe and
// tar.exe: Proton/Wine (Steam Deck) has neither. Windows only.

#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace installer {

namespace fs = std::filesystem;

// Downloads `url` into `file` (following redirects). A part of the file left by
// an interrupted download is resumed when the server allows it, else replaced.
// `progress` gets the fraction done, when the size is known.
bool download_file(const std::string& url, const fs::path& file, const std::function<void(double)>& progress,
                   std::string* error);

// Unpacks the zip `archive` into the folder `into`, leaving out the entries
// matching one of `exclude` (patterns as tar's --exclude: '*' matches any
// characters, '/' too).
bool unzip_file(const fs::path& archive, const fs::path& into, const std::vector<std::string>& exclude,
                const std::function<void(double)>& progress, std::string* error);

// Whether `path` matches `pattern` ('*' any characters, '?' one).
bool matches_pattern(const std::string& pattern, const std::string& path);

}  // namespace installer
