// SPDX-License-Identifier: MIT
#pragma once
#include <filesystem>
#include <string>
namespace AtomicFile {
bool Write(const std::filesystem::path& destination, const std::string& bytes, std::string& error);
}
