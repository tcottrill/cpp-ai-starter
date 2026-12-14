// SPDX-License-Identifier: MIT
#include "atomic_file.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

bool AtomicFile::Write(const std::filesystem::path& destination, const std::string& bytes, std::string& error) {
    static std::atomic<unsigned long> serial{0};
    auto temporary = destination;
    temporary += ".tmp." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "." + std::to_string(++serial);
#ifdef _WIN32
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { error = "Cannot create temporary level file"; return false; }
    size_t offset = 0; bool ok = true;
    while (offset < bytes.size()) {
        DWORD written = 0;
        DWORD count = static_cast<DWORD>((std::min)(bytes.size() - offset, size_t(1024 * 1024)));
        if (!WriteFile(file, bytes.data() + offset,count,&written,nullptr) || written == 0) { ok = false; break; }
        offset += written;
    }
    ok = ok && FlushFileBuffers(file); CloseHandle(file);
    if (ok) ok = MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    int file = open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (file < 0) { error = "Cannot create temporary level file"; return false; }
    size_t offset = 0; bool ok = true;
    while (offset < bytes.size()) {
        auto written = write(file,bytes.data() + offset,bytes.size() - offset);
        if (written <= 0) { ok = false; break; } offset += static_cast<size_t>(written);
    }
    ok = ok && fsync(file) == 0; close(file);
    if (ok) ok = rename(temporary.c_str(),destination.c_str()) == 0;
#endif
    if (!ok) { std::error_code ignored; std::filesystem::remove(temporary,ignored); error = "Cannot atomically save level"; return false; }
    error.clear(); return true;
}
