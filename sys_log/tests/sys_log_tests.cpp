// Self-contained tests for the shared sys_log library. No framework.
// Build and run: tests\build_and_run.bat [c++17|c++20]
//
// The logger is a process-wide singleton, so the cases run in a deliberate
// order and close the log between them. The pre-open case must run first:
// it needs a process that has never opened a log file.
//
// Run with "--child <path>", the program is the helper for the "exit without
// close" case: it opens <path>, writes 100 lines and returns from main without
// calling Log::close().

#include "sys_log.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

static int g_checks = 0;
static int g_failed = 0;
static const char* g_argv0 = "";

// Only used from the main thread; worker threads never CHECK.
#define CHECK(cond) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ++g_failed; \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

// ---------------------------------------------------------------- helpers

static fs::path make_path(const std::string& utf8) {
#if defined(__cpp_lib_char8_t)
    const std::u8string u(utf8.begin(), utf8.end());
    return fs::path(u);
#else
    return fs::u8path(utf8);
#endif
}

static std::string to_utf8(const fs::path& p) {
#if defined(__cpp_lib_char8_t)
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
#else
    return p.u8string();
#endif
}

// Whole file, with CR removed (the logger writes CRLF on Windows).
static std::string read_text(const std::string& utf8Path) {
    std::ifstream f(make_path(utf8Path), std::ios::binary);
    std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string out;
    out.reserve(all.size());
    for (char c : all)
        if (c != '\r') out += c;
    return out;
}

static std::vector<std::string> read_lines(const std::string& utf8Path) {
    const std::string text = read_text(utf8Path);
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            lines.push_back(text.substr(start));   // unterminated last line
            break;
        }
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

static bool contains(const std::vector<std::string>& lines, const std::string& needle) {
    for (const std::string& line : lines)
        if (line.find(needle) != std::string::npos) return true;
    return false;
}

static int count_containing(const std::vector<std::string>& lines, const std::string& needle) {
    int n = 0;
    for (const std::string& line : lines)
        if (line.find(needle) != std::string::npos) ++n;
    return n;
}

// Every run of decimal digits in line from position pos on, in order.
static std::vector<long> ints_after(const std::string& line, std::size_t pos) {
    std::vector<long> numbers;
    for (std::size_t i = pos; i < line.size();) {
        if (line[i] < '0' || line[i] > '9') { ++i; continue; }
        long value = 0;
        while (i < line.size() && line[i] >= '0' && line[i] <= '9')
            value = value * 10 + (line[i++] - '0');
        numbers.push_back(value);
    }
    return numbers;
}

static std::string base_of(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Runs body on its own thread and ends the whole program if it does not finish:
// a hang in the logger must fail the run, not freeze it.
template <class F>
static void run_with_timeout(const char* what, int limitSeconds, F body) {
    std::atomic<bool> done{ false };
    std::thread worker([&] { body(); done = true; });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(limitSeconds);
    while (!done && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (!done) {
        std::printf("HANG: %s did not finish within %d s\n", what, limitSeconds);
        std::fflush(stdout);
        std::_Exit(2);
    }
    worker.join();
}

// Log::write called through a function pointer: GCC drops the format attribute
// on the pointer, so deliberately odd arguments (a null format) compile clean.
using WriteFn = void (*)(Log::Level, const char*, const char*, int, const char*, ...);
static const WriteFn g_write = &Log::write;

// ---------------------------------------------------------------- cases

// Must run first: the logger has never been opened in this process.
static void test_pre_open_cap(const std::string& dir) {
    Log::setLevel(Log::Level::Info);
    LOG_DEBUG("below the level, never queued");
    for (int i = 0; i < 5000; ++i) LOG_INFO("early message %d", i);

    const std::string path = dir + "/preopen.log";
    CHECK(LogOpen(path));
    LOG_INFO("after open");
    LogClose();
    Log::setLevel(Log::Level::Debug);

    const std::vector<std::string> lines = read_lines(path);
    CHECK(count_containing(lines, "early message") == 4096);
    CHECK(contains(lines, "904 earlier message(s) dropped"));
    CHECK(contains(lines, "after open"));
    CHECK(!contains(lines, "below the level"));
    // The notice follows the kept messages and precedes later ones.
    CHECK(lines.size() == 4098);
    if (lines.size() == 4098) {
        CHECK(lines[0].find("early message 0") != std::string::npos);
        CHECK(lines[4095].find("early message 4095") != std::string::npos);
        CHECK(lines[4096] == "WARN  (sys_log) - 904 earlier message(s) dropped while no log file was open");
        CHECK(lines[4097].find("after open") != std::string::npos);
    }
}

static void test_line_format(const std::string& dir) {
    const std::string fn = __func__;
    const std::string file = base_of(__FILE__);
    const std::string path = dir + "/format.log";
    CHECK(LogOpen(path));
    Log::setTimestampsEnabled(false);

    const int lDebug = __LINE__ + 1;
    LOG_DEBUG("debug %d", 1);
    const int lInfo = __LINE__ + 1;
    LOG_INFO("info %s", "two");
    const int lWarn = __LINE__ + 1;
    LOG_WARN("warn %c", '3');
    const int lError = __LINE__ + 1;
    LOG_ERROR("error no args");
    Log::write(Log::Level::Info, "C:\\some\\dir\\win_style.cpp", "f1", 7, "backslash");
    Log::write(Log::Level::Info, "/some/dir/posix_style.h", "f2", 8, "slash");
    Log::write(Log::Level::Info, "plain.c", "f3", 9, "no directory");

    Log::setTimestampsEnabled(true);
    const int lStamped = __LINE__ + 1;
    LOG_WARN("stamped");
    Log::setTimestampsEnabled(false);
    LogClose();

    const std::vector<std::string> lines = read_lines(path);
    CHECK(lines.size() == 8);
    if (lines.size() != 8) return;
    const std::string where = " (" + file + ":";
    CHECK(lines[0] == "DEBUG" + where + std::to_string(lDebug) + " " + fn + ") - debug 1");
    CHECK(lines[1] == "INFO " + where + std::to_string(lInfo) + " " + fn + ") - info two");
    CHECK(lines[2] == "WARN " + where + std::to_string(lWarn) + " " + fn + ") - warn 3");
    CHECK(lines[3] == "ERROR" + where + std::to_string(lError) + " " + fn + ") - error no args");
    CHECK(lines[4] == "INFO  (win_style.cpp:7 f1) - backslash");
    CHECK(lines[5] == "INFO  (posix_style.h:8 f2) - slash");
    CHECK(lines[6] == "INFO  (plain.c:9 f3) - no directory");

    // "[YYYY-MM-DD HH:MM:SS.mmm] " is 26 characters.
    static const std::regex stamp(R"(\[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}\] )");
    const std::string& stamped = lines[7];
    CHECK(stamped.size() > 26);
    if (stamped.size() > 26) {
        CHECK(std::regex_match(stamped.substr(0, 26), stamp));
        CHECK(stamped.substr(26) == "WARN " + where + std::to_string(lStamped) + " " + fn + ") - stamped");
    }
}

static void test_reopen_and_threads(const std::string& dir) {
    const std::string first = dir + "/reopen_first.log";
    const std::string second = dir + "/reopen_second.log";
    CHECK(LogOpen(first));
    LOG_INFO("before reopen");
    // Reopening an active logger must drain and join the old writer.
    CHECK(LogOpen(second));
    std::vector<std::thread> writers;
    for (int t = 0; t < 4; ++t)
        writers.emplace_back([t] { for (int i = 0; i < 500; ++i) LOG_INFO("worker %d item %d", t, i); });
    for (std::thread& t : writers) t.join();
    LogClose();
    LogClose();   // idempotent

    const std::vector<std::string> a = read_lines(first);
    CHECK(a.size() == 1 && contains(a, "before reopen"));

    const std::vector<std::string> b = read_lines(second);
    CHECK(count_containing(b, "worker ") == 2000);
    CHECK(!contains(b, "before reopen"));
    int next[4] = { 0, 0, 0, 0 };
    bool ordered = true;
    for (const std::string& line : b) {
        const std::size_t pos = line.find("worker ");
        const std::vector<long> n = ints_after(line, pos);   // thread, item
        if (pos == std::string::npos || n.size() != 2 || n[0] < 0 || n[0] > 3 || n[1] != next[n[0]]++) {
            ordered = false;
            break;
        }
    }
    CHECK(ordered);
}

static void test_long_messages(const std::string& dir) {
    const std::string path = dir + "/long.log";
    CHECK(LogOpen(path));
    const std::string ten(10000, 'x');
    const std::string hundred(100000, 'y');
    LOG_INFO("%s", ten.c_str());
    LOG_INFO("%s", hundred.c_str());
    LogClose();

    const std::vector<std::string> lines = read_lines(path);
    CHECK(lines.size() == 2);
    if (lines.size() != 2) return;
    const std::size_t prefix = lines[0].find(" - ") + 3;
    CHECK(prefix > 3);
    CHECK(lines[0].size() == prefix + 10000);
    CHECK(lines[0].substr(prefix) == ten);
    CHECK(lines[1].size() == prefix + 65536 + std::strlen(" ...[truncated]"));
    CHECK(lines[1].substr(prefix, 65536) == hundred.substr(0, 65536));
    CHECK(lines[1].substr(lines[1].size() - 15) == " ...[truncated]");
}

static void test_null_arguments(const std::string& dir) {
    const std::string path = dir + "/null.log";
    CHECK(LogOpen(path));
    g_write(Log::Level::Info, "a.cpp", "fn", 1, nullptr);
    g_write(Log::Level::Info, nullptr, "fn", 2, "null file");
    g_write(Log::Level::Info, "a.cpp", nullptr, 3, "null function");
    g_write(Log::Level::Info, nullptr, nullptr, 4, "both null");
    LogClose();

    const std::vector<std::string> lines = read_lines(path);
    CHECK(lines.size() == 3);
    if (lines.size() != 3) return;
    CHECK(lines[0] == "INFO  (:2 fn) - null file");
    CHECK(lines[1] == "INFO  (a.cpp:3 ) - null function");
    CHECK(lines[2] == "INFO  (:4 ) - both null");
}

static void test_flush(const std::string& dir) {
    const std::string path = dir + "/flush.log";
    CHECK(LogOpen(path));
    bool allVisible = true;
    for (int i = 0; i < 50; ++i) {
        LOG_INFO("flushed %d", i);
        Log::flush();
        // A second reader sees the line while the log is still open.
        if (!contains(read_lines(path), "flushed " + std::to_string(i))) allVisible = false;
    }
    CHECK(allVisible);
    LogClose();

    // No writer running: returns at once.
    run_with_timeout("flush() with no writer", 10, [] { Log::flush(); });
    CHECK(true);

    // flush() racing close() from another thread must not hang.
    const std::string racePath = dir + "/flush_race.log";
    run_with_timeout("flush racing close", 120, [&] {
        for (int i = 0; i < 200; ++i) {
            Log::open(racePath);
            LOG_INFO("race %d", i);
            std::thread flusher([] { Log::flush(); });
            Log::close();
            flusher.join();
        }
    });
    const std::vector<std::string> lines = read_lines(racePath);
    CHECK(lines.size() == 1 && contains(lines, "race 199"));
}

static void test_error_state_preserved(const std::string& dir) {
    CHECK(LogOpen(dir + "/errno.log"));
    errno = 12345;
    LOG_INFO("errno check");
    CHECK(errno == 12345);
    errno = 12345;
    const std::string big(5000, 'z');   // exercises the heap formatting path
    LOG_INFO("%s", big.c_str());
    CHECK(errno == 12345);
    Log::setLevel(Log::Level::Error);
    errno = 12345;
    LOG_INFO("filtered");
    CHECK(errno == 12345);
    Log::setLevel(Log::Level::Debug);
#ifdef _WIN32
    SetLastError(4321);
    LOG_INFO("last error check");
    CHECK(GetLastError() == 4321);
#endif
    LogClose();
}

static void test_levels(const std::string& dir) {
    CHECK(Log::getLevel() == Log::Level::Debug);
    Log::setLevel(Log::Level::Warn);
    CHECK(Log::getLevel() == Log::Level::Warn);

    const std::string path = dir + "/levels.log";
    CHECK(LogOpen(path));
    LOG_DEBUG("level debug");
    LOG_INFO("level info");
    LOG_WARN("level warn");
    LOG_ERROR("level error");
    LogClose();
    const std::vector<std::string> lines = read_lines(path);
    CHECK(lines.size() == 2 && contains(lines, "level warn") && contains(lines, "level error"));

    Log::setLevel(Log::Level::Off);
    CHECK(Log::getLevel() == Log::Level::Off);
    CHECK(LogOpen(path));
    LOG_DEBUG("off debug");
    LOG_ERROR("off error");
    Log::write(Log::Level::Off, "a.cpp", "fn", 1, "off itself");
    LogClose();
    CHECK(read_text(path).empty());

    Log::setLevel(Log::Level::Debug);
    CHECK(LogOpen(path));
    Log::write(Log::Level::Off, "a.cpp", "fn", 1, "off itself");
    LogClose();
    CHECK(read_text(path).empty());
}

static void test_after_close_queued(const std::string& dir) {
    CHECK(LogOpen(dir + "/after_close_a.log"));
    LogClose();
    LOG_INFO("queued after close one");
    LOG_ERROR("queued after close two");
    const std::string path = dir + "/after_close_b.log";
    CHECK(LogOpen(path));
    LOG_INFO("then written");
    LogClose();

    const std::vector<std::string> lines = read_lines(path);
    CHECK(lines.size() == 3);
    if (lines.size() != 3) return;
    CHECK(lines[0].find("queued after close one") != std::string::npos);
    CHECK(lines[1].find("queued after close two") != std::string::npos);
    CHECK(lines[2].find("then written") != std::string::npos);
    CHECK(read_lines(dir + "/after_close_a.log").empty());
}

static void test_open_failure(const std::string& dir) {
    bool opened = true;
    run_with_timeout("open on a bad path", 30, [&] {
        opened = Log::open(dir + "/no_such_directory/x.log");
        LOG_INFO("while closed");
    });
    CHECK(!opened);
    Log::close();   // closing a logger that never opened is harmless

    const std::string path = dir + "/after_failure.log";
    CHECK(LogOpen(path));
    LOG_INFO("after failed open");
    LogClose();
    const std::vector<std::string> lines = read_lines(path);
    CHECK(contains(lines, "while closed"));
    CHECK(contains(lines, "after failed open"));
}

static void test_paths(const std::string& dir) {
    // "lög_日本" as UTF-8 bytes.
    const std::string name = "l\xC3\xB6g_\xE6\x97\xA5\xE6\x9C\xAC.log";
    const std::string utf8Path = dir + "/" + name;
    CHECK(LogOpen(utf8Path));
    LOG_INFO("non-ASCII path");
    LogClose();
    CHECK(contains(read_lines(utf8Path), "non-ASCII path"));
    CHECK(fs::exists(make_path(utf8Path)));

#ifdef _WIN32
    // Older callers pass path::string(), which is ANSI on Windows. "lög_ansi"
    // is a byte string that is not well-formed UTF-8 in most code pages.
    const fs::path ansiTarget = make_path(dir) / make_path("l\xC3\xB6g_ansi.log");
    std::string ansi;
    bool representable = true;
    try {
        ansi = ansiTarget.string();
    } catch (...) {
        representable = false;
    }
    if (representable && ansi.find('?') != std::string::npos) representable = false;
    if (!representable) {
        std::printf("SKIPPED: ANSI path case (the ANSI code page cannot represent the name)\n");
    } else {
        CHECK(LogOpen(ansi));
        LOG_INFO("ANSI path");
        LogClose();
        CHECK(fs::exists(ansiTarget));
        CHECK(contains(read_lines(to_utf8(ansiTarget)), "ANSI path"));
    }
#endif
}

static void test_backlog_cap(const std::string& dir, std::size_t cap) {
    const std::string path = dir + "/backlog_" + std::to_string(cap) + ".log";
    Log::setMaxQueuedMessages(cap);
    CHECK(LogOpen(path));
    std::vector<std::thread> writers;
    for (int t = 0; t < 4; ++t)
        writers.emplace_back([t] { for (int i = 0; i < 5000; ++i) LOG_INFO("cap %d %d", t, i); });
    for (std::thread& t : writers) t.join();
    LogClose();
    Log::setMaxQueuedMessages(65536);

    long written = 0, dropped = 0;
    for (const std::string& line : read_lines(path)) {
        if (line.find(") - cap ") != std::string::npos) {
            ++written;
        } else if (line.find("(sys_log) - ") == 6 && line.find(" message(s) dropped: log queue full") != std::string::npos) {
            const std::vector<long> n = ints_after(line, 6);
            if (n.size() == 1) dropped += n[0];
        }
    }
    std::printf("  backlog cap %zu: %ld written, %ld dropped\n", cap, written, dropped);
    CHECK(written + dropped == 20000);
    CHECK(written >= 1);
}

static void test_exit_without_close(const std::string& dir) {
    const std::string path = dir + "/child.log";
    std::string command = std::string("\"") + g_argv0 + "\" --child \"" + path + "\"";
#ifdef _WIN32
    command = "\"" + command + "\"";   // cmd /c strips one pair of outer quotes
#endif
    const int rc = std::system(command.c_str());
    CHECK(rc == 0);
    const std::vector<std::string> lines = read_lines(path);
    CHECK(lines.size() == 100);
    CHECK(count_containing(lines, "child line ") == 100);
}

static void test_stress(const std::string& dir) {
    const std::string path = dir + "/stress.log";
    // 160,000 messages can outrun the writer for a while; a deep backlog cap
    // keeps this case about throughput and completeness, not about dropping.
    Log::setMaxQueuedMessages(1000000);
    Log::setTimestampsEnabled(true);
    CHECK(LogOpen(path));
    std::vector<std::thread> writers;
    for (int t = 0; t < 8; ++t)
        writers.emplace_back([t] { for (int i = 0; i < 20000; ++i) LOG_INFO("stress %d %d", t, i); });
    for (std::thread& t : writers) t.join();
    LogClose();
    Log::setTimestampsEnabled(false);
    Log::setMaxQueuedMessages(65536);

    const std::vector<std::string> lines = read_lines(path);
    CHECK(lines.size() == 160000);
    int next[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    bool ordered = true;
    for (const std::string& line : lines) {
        const std::size_t pos = line.find(") - stress ");
        const std::vector<long> n = ints_after(line, pos);   // thread, item
        if (pos == std::string::npos || line[0] != '[' ||
            n.size() != 2 || n[0] < 0 || n[0] > 7 || n[1] != next[n[0]]++) {
            ordered = false;
            break;
        }
    }
    CHECK(ordered);
}

// ---------------------------------------------------------------- main

int main(int argc, char** argv) {
    g_argv0 = argc > 0 ? argv[0] : "";
    Log::setConsoleOutputEnabled(false);

    if (argc == 3 && std::strcmp(argv[1], "--child") == 0) {
        if (!LogOpen(argv[2])) return 1;
        for (int i = 0; i < 100; ++i) LOG_INFO("child line %d", i);
        return 0;   // deliberately no Log::close(): the atexit hook must drain
    }

    std::error_code ec;
    const fs::path dirPath = fs::temp_directory_path() /
        ("sys_log_tests_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dirPath, ec);
    const std::string dir = to_utf8(dirPath);
    CHECK(fs::is_directory(dirPath));

    test_pre_open_cap(dir);   // must stay first
    test_line_format(dir);
    test_reopen_and_threads(dir);
    test_long_messages(dir);
    test_null_arguments(dir);
    test_flush(dir);
    test_error_state_preserved(dir);
    test_levels(dir);
    test_after_close_queued(dir);
    test_open_failure(dir);
    test_paths(dir);
    test_backlog_cap(dir, 1);
    test_backlog_cap(dir, 0);   // 0 is treated as 1
    test_exit_without_close(dir);
    test_stress(dir);

    fs::remove_all(dirPath, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
