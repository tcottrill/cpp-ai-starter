// Self-contained tests for the shared ini-file library. No framework.
// Build and run: tests\build_and_run.bat [c++17|c++20]

#include "iniFile.h"

#include <chrono>
#include <clocale>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <string>

namespace fs = std::filesystem;

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ++g_failed; \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

static int g_log_calls = 0;
static void count_log(const char*) { ++g_log_calls; }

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

static void write_bytes(const std::string& path, const std::string& bytes) {
    std::ofstream f(make_path(path), std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), (std::streamsize)bytes.size());
}

static std::string read_bytes(const std::string& path) {
    std::ifstream f(make_path(path), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// Same bytes with CR removed: the library writes CRLF on Windows (text mode), LF elsewhere.
static std::string read_lf(const std::string& path) {
    std::string s = read_bytes(path);
    std::string r;
    for (char c : s)
        if (c != '\r') r += c;
    return r;
}

static bool exists(const std::string& path) { return fs::exists(make_path(path)); }

static fs::path g_dir;

static std::string P(const char* name) { return to_utf8(g_dir / name); }

static std::string fresh(const char* name) {
    const std::string p = P(name);
    std::error_code ec;
    fs::remove(make_path(p), ec);
    fs::remove(make_path(p + ".tmp"), ec);
    SetIniFile(p.c_str());
    return p;
}

static std::string gs(const char* sec, const char* key, const char* def = "") {
    char* s = get_config_string(sec, key, def);
    std::string r = s;
    delete[] s;
    return r;
}

// ---------------------------------------------------------------- tests

static void t_roundtrip() {
    const std::string f = fresh("roundtrip.ini");
    CHECK(set_config_int("a", "i", 42));
    CHECK(set_config_float("a", "f", 2.5f));
    CHECK(set_config_bool("a", "b", true));
    CHECK(set_config_string("a", "s", "hello world"));
    CHECK(set_config_int(std::string("b"), std::string("i2"), -7));
    CHECK(set_config_float(std::string("b"), std::string("f2"), -0.25f));
    CHECK(set_config_bool(std::string("b"), std::string("b2"), false));
    CHECK(set_config_string(std::string("b"), std::string("s2"), std::string("two words")));
    ReloadIniFile();
    CHECK(get_config_int("a", "i", 0) == 42);
    CHECK(get_config_float("a", "f", 0) == 2.5f);
    CHECK(get_config_bool("a", "b", false) == true);
    CHECK(gs("a", "s") == "hello world");
    CHECK(get_config_int(std::string("b"), std::string("i2"), 0) == -7);
    CHECK(get_config_float(std::string("b"), std::string("f2"), 0) == -0.25f);
    CHECK(get_config_bool(std::string("b"), std::string("b2"), true) == false);
    CHECK(get_config_string(std::string("b"), std::string("s2"), std::string("")) == "two words");
    CHECK(get_config_int("a", "missing", 99) == 99);
    CHECK(gs("a", "missing", "dflt") == "dflt");
    CHECK(get_config_bool("a", "missing", true) == true);
    CHECK(read_lf(f) == "[a]\ni=42\nf=2.5\nb=True\ns=hello world\n\n[b]\ni2=-7\nf2=-0.25\nb2=False\ns2=two words\n");
    // Case-sensitive names.
    CHECK(get_config_int("A", "i", -1) == -1);
    CHECK(get_config_int("a", "I", -1) == -1);
    // Bool spellings.
    write_bytes(f, "[s]\na=TRUE\nb=Yes\nc=ON\nd=1\ne=off\nf=0\ng=2\nh=\n");
    ReloadIniFile();
    CHECK(get_config_bool("s", "a", false));
    CHECK(get_config_bool("s", "b", false));
    CHECK(get_config_bool("s", "c", false));
    CHECK(get_config_bool("s", "d", false));
    CHECK(!get_config_bool("s", "e", true));
    CHECK(!get_config_bool("s", "f", true));
    CHECK(!get_config_bool("s", "g", true));
    CHECK(!get_config_bool("s", "h", true));
}

static void t_section_order() {
    const std::string f = fresh("order.ini");
    write_bytes(f, "[zeta]\nz=1\n\n[alpha]\na=1\n\n[mid]\nm=1\n");
    ReloadIniFile();
    CHECK(set_config_int("alpha", "b", 2));
    CHECK(read_lf(f) == "[zeta]\nz=1\n\n[alpha]\na=1\nb=2\n\n[mid]\nm=1\n");
    CHECK(set_config_int("new", "n", 3));
    CHECK(read_lf(f) == "[zeta]\nz=1\n\n[alpha]\na=1\nb=2\n\n[mid]\nm=1\n\n[new]\nn=3\n");
}

static void t_comment_attached() {
    const std::string f = fresh("comment.ini");
    write_bytes(f, "[a]\nx=1\n# about b\n[b]\ny=2\n");
    ReloadIniFile();
    CHECK(set_config_int("a", "added", 5));
    CHECK(read_lf(f) == "[a]\nx=1\nadded=5\n# about b\n[b]\ny=2\n");
    // Section with no keys: new key goes before the first blank line.
    write_bytes(f, "[e]\n# note\n\n[g]\nk=1\n");
    ReloadIniFile();
    CHECK(set_config_int("e", "n", 1));
    CHECK(read_lf(f) == "[e]\n# note\nn=1\n\n[g]\nk=1\n");
    // Unnamed leading section stays first and has no header.
    write_bytes(f, "# header comment\n\n[s]\nk=1\n");
    ReloadIniFile();
    CHECK(set_config_int("s", "j", 2));
    // A comment block followed by a blank line keeps that blank line (it is a file
    // header, not a comment attached to [s]).
    CHECK(read_lf(f) == "# header comment\n\n[s]\nk=1\nj=2\n");
    write_bytes(f, "k0=1\n\n[s]\nk=1\n");
    ReloadIniFile();
    CHECK(set_config_int("s", "j", 2));
    CHECK(read_lf(f) == "k0=1\n\n[s]\nk=1\nj=2\n");
}

static void t_idempotent() {
    const std::string f = fresh("idem.ini");
    write_bytes(f,
        "; leading comment\n\n\n"
        "[one]\r\nk=1\r\n\r\n\r\n; comment for two\r\n[two]\r\nk=2\r\nbad key=3\r\njunk line\r\n\r\nafter=4\r\n\r\n\r\n"
        "[one]\r\nextra=5\r\n[empty]\r\n[three]\r\nk=3\r\n\r\n");
    ReloadIniFile();
    CHECK(set_config_int("two", "q", 1));
    const std::string s0 = read_bytes(f);
    // The repeated [one] block merges into the first, appended after its existing lines.
    CHECK(read_lf(f) ==
        "; leading comment\n\n"
        "[one]\nk=1\n\n\n; comment for two\nextra=5\n\n[two]\nk=2\nbad key=3\njunk line\n\nafter=4\nq=1\n\n[empty]\n\n[three]\nk=3\n");
    for (int i = 0; i < 5; ++i) {
        ReloadIniFile();
        CHECK(set_config_int("two", "q", 2));   // force a save from the reloaded state
        CHECK(set_config_int("two", "q", 1));
        CHECK(read_bytes(f) == s0);
        CHECK(read_bytes(f).size() == s0.size());
    }
}

static void t_crlf_bom() {
    const std::string f = fresh("crlf.ini");
    write_bytes(f, "[sec]\r\nspeed=5\r\nname=Bob Smith\r\n");
    ReloadIniFile();
    CHECK(has_config_section("sec"));
    CHECK(get_config_int("sec", "speed", 0) == 5);
    CHECK(gs("sec", "name") == "Bob Smith");

    write_bytes(f, "\xEF\xBB\xBF[sec]\nk=v\nn=3\n");
    ReloadIniFile();
    CHECK(has_config_section("sec"));
    CHECK(gs("sec", "k") == "v");
    CHECK(get_config_int("sec", "n", 0) == 3);
    CHECK(set_config_int("sec", "m", 4));
    const std::string out = read_bytes(f);
    CHECK(out.size() >= 3 && (unsigned char)out[0] == '[');   // no BOM written back
    CHECK(read_lf(f) == "[sec]\nk=v\nn=3\nm=4\n");
}

static void t_special_values() {
    const std::string f = fresh("special.ini");
    const std::string dev = "\\\\?\\HID#VID_D209&PID_0306#7&1a2b;x";
    CHECK(set_config_string("dev", "path", dev.c_str()));
    CHECK(set_config_string("dev", "semi", "a;b"));
    CHECK(set_config_string("dev", "hash", "a#b"));
    CHECK(set_config_string("dev", "eq", "a=b=c"));
    CHECK(set_config_string("dev", "spaces", "x  y   z"));
    CHECK(set_config_string("dev", "padded", "  pad \t"));
    CHECK(set_config_string("dev", "empty", ""));
    ReloadIniFile();
    CHECK(gs("dev", "path") == dev);
    CHECK(gs("dev", "semi") == "a;b");
    CHECK(gs("dev", "hash") == "a#b");
    CHECK(gs("dev", "eq") == "a=b=c");
    CHECK(gs("dev", "spaces") == "x  y   z");
    CHECK(gs("dev", "padded", "none") == "pad");
    CHECK(gs("dev", "empty", "none") == "");
    CHECK(read_lf(f).find("path=" + dev + "\n") != std::string::npos);
}

static void t_duplicates() {
    const std::string f = fresh("dup.ini");
    write_bytes(f, "[s]\nk=1\nj=9\nk=2\n");
    ReloadIniFile();
    CHECK(get_config_int("s", "k", 0) == 2);
    CHECK(set_config_int("s", "j", 8));
    CHECK(read_lf(f) == "[s]\nk=2\nj=8\n");
}

static void t_float_locale() {
    const std::string f = fresh("locale.ini");
    bool set = false;
    const char* names[] = { "de-DE", "de_DE.UTF-8" };
    for (const char* n : names) {
        if (std::setlocale(LC_ALL, n)) { set = true; break; }
    }
    for (const char* n : names) {
        try {
            std::locale::global(std::locale(n));
            set = true;
            break;
        } catch (...) {
        }
    }
    if (set) {
        CHECK(set_config_float("s", "half", 0.5f));
        ReloadIniFile();
        CHECK(get_config_float("s", "half", 0) == 0.5f);
        CHECK(read_lf(f).find("half=0.5\n") != std::string::npos);
        write_bytes(f, "[s]\nv=1.25\n");
        ReloadIniFile();
        CHECK(get_config_float("s", "v", 0) == 1.25f);
    } else {
        std::printf("SKIPPED: no comma-decimal locale (de-DE, de_DE.UTF-8) available\n");
    }
    std::setlocale(LC_ALL, "C");
    std::locale::global(std::locale::classic());
}

static void t_float_formats() {
    const std::string f = fresh("floats.ini");
    CHECK(set_config_float("s", "small", 1e-7f));
    CHECK(set_config_float("s", "hundred", 100.0f));
    CHECK(set_config_float(std::string("s"), std::string("half"), 0.5f));
    CHECK(set_config_float("s", "neg", -3.75f));
    ReloadIniFile();
    CHECK(get_config_float("s", "small", 0) == 1e-7f);
    CHECK(get_config_float("s", "missing", 1e-7f) == 1e-7f);
    const std::string t = read_lf(f);
    CHECK(t.find("small=0.0000001\n") != std::string::npos);
    CHECK(t.find("hundred=100\n") != std::string::npos);
    CHECK(t.find("half=0.5\n") != std::string::npos);
    CHECK(t.find("neg=-3.75\n") != std::string::npos);
}

static void t_legacy_numbers() {
    const std::string f = fresh("legacy.ini");
    write_bytes(f, "[s]\nspeed=5 ; fast\nx=abc\nplus=+7\nneg=  -3x\nbig=99999999999\nsmall=-99999999999\nfl=2.5 # c\nempty=\nplusminus=+-5\n"
                   "round = true ;(Win10/11 Rounded Corners)\noff = False\t# note\nnotbool = truex ; no\n");
    ReloadIniFile();
    // A bool reads its first word, like the numbers, so a trailing note is harmless.
    CHECK(get_config_bool("s", "round", false) == true);
    CHECK(get_config_bool("s", "off", true) == false);
    CHECK(get_config_bool("s", "notbool", true) == false);
    CHECK(get_config_int("s", "speed", 0) == 5);
    CHECK(get_config_float("s", "speed", 0) == 5.0f);
    CHECK(get_config_int("s", "x", 9) == 0);
    CHECK(get_config_float("s", "x", 9) == 0.0f);
    CHECK(get_config_int("s", "plus", 0) == 7);
    CHECK(get_config_int("s", "neg", 0) == -3);
    CHECK(get_config_int("s", "big", 0) == 2147483647);
    CHECK(get_config_int("s", "small", 0) == (-2147483647 - 1));
    CHECK(get_config_float("s", "fl", 0) == 2.5f);
    CHECK(get_config_int("s", "empty", 9) == 0);
    CHECK(get_config_int("s", "plusminus", 9) == 0);
}

static void t_nulls() {
    const std::string f = fresh("nulls.ini");
    CHECK(get_config_int(nullptr, nullptr, 7) == 7);
    CHECK(get_config_float(nullptr, nullptr, 1.5f) == 1.5f);
    CHECK(get_config_bool(nullptr, nullptr, true) == true);
    CHECK(gs(nullptr, nullptr, nullptr) == "");
    CHECK(!has_config_section(static_cast<const char*>(nullptr)));
    CHECK(set_config_string("s", nullptr, "v") == false);
    CHECK(set_config_string("s", "k", nullptr) == true);
    CHECK(gs("s", "k", "dflt") == "");
    CHECK(set_config_string(nullptr, "top", "v") == true);   // null section => unnamed ""
    ReloadIniFile();
    CHECK(gs("", "top") == "v");
    CHECK(read_lf(f) == "top=v\n\n[s]\nk=\n");
}

static void t_rejected() {
    const std::string f = fresh("reject.ini");
    CHECK(set_config_string("s", "ok", "1"));
    const std::string before = read_bytes(f);
    CHECK(!set_config_string("s", "bad key", "v"));
    CHECK(!set_config_string("s", "bad\tkey", "v"));
    CHECK(!set_config_string("s", "a=b", "v"));
    CHECK(!set_config_string("s", "", "v"));
    CHECK(!set_config_string("s", ";k", "v"));
    CHECK(!set_config_string("s", "#k", "v"));
    CHECK(!set_config_string("s", "[k", "v"));
    CHECK(!set_config_string("s", "k\nx", "v"));
    CHECK(!set_config_string("s", "k", "line1\nline2"));
    CHECK(!set_config_string("s", "k", "line1\rline2"));
    CHECK(!set_config_string("bad\nsection", "k", "v"));
    CHECK(!set_config_string(std::string("s"), std::string("bad key"), std::string("v")));
    CHECK(!set_config_int("s", "has space", 1));
    CHECK(read_bytes(f) == before);
    ReloadIniFile();
    CHECK(get_config_int("s", "ok", 0) == 1);
    CHECK(!has_config_section("bad\nsection"));
}

static void t_batching() {
    const std::string f = fresh("batch.ini");
    CHECK(set_config_int("s", "a", 1));
    const std::string b0 = read_bytes(f);

    ini_begin_batch();
    CHECK(set_config_int("s", "a", 2));
    CHECK(set_config_int("s", "b", 3));
    CHECK(read_bytes(f) == b0);
    CHECK(get_config_int("s", "a", 0) == 2);   // memory already updated
    CHECK(ini_end_batch());
    CHECK(read_lf(f) == "[s]\na=2\nb=3\n");
    const std::string b1 = read_bytes(f);

    // Nested: only the outermost end writes.
    ini_begin_batch();
    ini_begin_batch();
    CHECK(set_config_int("s", "c", 4));
    CHECK(ini_end_batch());
    CHECK(read_bytes(f) == b1);
    CHECK(set_config_int("s", "d", 5));
    CHECK(read_bytes(f) == b1);
    CHECK(ini_end_batch());
    CHECK(read_lf(f) == "[s]\na=2\nb=3\nc=4\nd=5\n");
    const std::string b2 = read_bytes(f);

    // RAII.
    {
        IniBatch batch;
        CHECK(set_config_int("s", "e", 6));
        CHECK(read_bytes(f) == b2);
    }
    CHECK(read_lf(f) == "[s]\na=2\nb=3\nc=4\nd=5\ne=6\n");

    // Nothing dirty: end returns true and writes nothing. Unbalanced end is harmless.
    std::error_code ec;
    fs::remove(make_path(f), ec);
    ini_begin_batch();
    CHECK(ini_end_batch());
    CHECK(!exists(f));
    CHECK(ini_end_batch());
    CHECK(!exists(f));

    // Pending batched changes are saved to the CURRENT file by SetIniFile / Reload.
    const std::string g = fresh("batch2.ini");
    const std::string h = P("batch3.ini");
    ini_begin_batch();
    CHECK(set_config_int("p", "k", 1));
    SetIniFile(h.c_str());
    CHECK(exists(g));
    CHECK(read_lf(g) == "[p]\nk=1\n");
    CHECK(get_config_int("p", "k", 0) == 0);   // new file is empty
    CHECK(set_config_int("p", "z", 2));        // still inside the batch
    CHECK(!exists(h));
    ReloadIniFile();                           // saves h first, then reloads
    CHECK(exists(h));
    CHECK(get_config_int("p", "z", 0) == 2);
    CHECK(ini_end_batch());
}

static void t_identical_value() {
    const std::string f = fresh("same.ini");
    CHECK(set_config_int("s", "x", 1));
    CHECK(exists(f));
    std::error_code ec;
    fs::remove(make_path(f), ec);
    CHECK(set_config_int("s", "x", 1));
    CHECK(!exists(f));
    CHECK(set_config_string("s", "x", " 1 "));   // trims to the identical value
    CHECK(!exists(f));
    CHECK(set_config_int("s", "x", 2));
    CHECK(exists(f));
}

static void t_save_failure() {
    const std::string bad = to_utf8(g_dir / "no_such_dir" / "x.ini");
    SetIniFile(bad.c_str());
    g_log_calls = 0;
    CHECK(set_config_int("s", "k", 1) == false);
    CHECK(g_log_calls > 0);
    CHECK(!exists(bad));
    CHECK(!exists(bad + ".tmp"));
    // Batch end reports the failure too.
    g_log_calls = 0;
    ini_begin_batch();
    CHECK(set_config_int("s", "k2", 2));
    CHECK(ini_end_batch() == false);
    CHECK(g_log_calls > 0);
    // Rejected write logs as well.
    g_log_calls = 0;
    CHECK(!set_config_string("s", "bad key", "v"));
    CHECK(g_log_calls == 1);
    // Move on to a good file (the pending change is attempted against the bad path first).
    fresh("after_fail.ini");
    CHECK(set_config_int("s", "k", 3));
}

static void t_non_ascii_path() {
    const std::string name = std::string("t\xC3\xAB") + "st_" + "\xE6\x97\xA5" + "\xE6\x9C\xAC";
    const std::string dir = to_utf8(g_dir) + "/" + name;
    fs::create_directories(make_path(dir));
    const std::string f = dir + "/x.ini";
    SetIniFile(f.c_str());
    CHECK(set_config_string("s", "k", "v"));
    CHECK(exists(f));
    CHECK(!exists(f + ".tmp"));
    ReloadIniFile();
    CHECK(gs("s", "k") == "v");
    // A fresh load from disk, via switching files, also works.
    fresh("elsewhere.ini");
    SetIniFile(f.c_str());
    CHECK(gs("s", "k") == "v");
}

#ifdef _WIN32
// Older callers pass an ANSI-code-page path (std::filesystem::path::string()).
static void t_ansi_path() {
    const fs::path dir = g_dir / L"ansë";
    std::string ansi;
    try {
        fs::create_directories(dir);
        ansi = (dir / "a.ini").string();
    } catch (...) {
        std::printf("SKIPPED: ANSI code page cannot represent the test folder name\n");
        return;
    }
    SetIniFile(ansi.c_str());
    CHECK(set_config_string("s", "k", "v"));
    CHECK(fs::exists(dir / "a.ini"));
    fresh("elsewhere2.ini");
    SetIniFile(ansi.c_str());
    CHECK(gs("s", "k") == "v");
}
#endif

static void t_case_insensitive() {
    const std::string f = fresh("case.ini");
    write_bytes(f, "[Video]\nWidth=640\n\n[video]\nHEIGHT=480\nwidth=800\n\n[Other]\nk=1\n");
    ReloadIniFile();
    // Default: case-sensitive, so these are two sections and two keys.
    CHECK(get_config_int("Video", "Width", 0) == 640);
    CHECK(get_config_int("video", "width", 0) == 800);
    CHECK(get_config_int("VIDEO", "WIDTH", -1) == -1);

    ini_set_case_insensitive(true);   // reloads the current file
    // The two blocks merge into the first; the later width wins; file spelling is kept.
    CHECK(get_config_int("VIDEO", "WIDTH", -1) == 800);
    CHECK(get_config_int("video", "height", -1) == 480);
    CHECK(has_config_section("OTHER"));
    CHECK(!has_config_section("absent"));
    CHECK(set_config_int("vIdEo", "HEIGHT", 600));     // updates, does not add
    CHECK(set_config_int("VIDEO", "NewKey", 1));       // new key keeps the caller's spelling
    CHECK(set_config_string("other", "K", "Value"));   // values are not folded
    // (The blank line that separated the two blocks is now mid-section, so it stays.)
    CHECK(read_lf(f) == "[Video]\nWidth=800\n\nHEIGHT=600\nNewKey=1\n\n[Other]\nk=Value\n");
    CHECK(set_config_int("OTHER", "k", 5) && get_config_int("Other", "K", 0) == 5);
    // Stays on across SetIniFile.
    const std::string g = fresh("case2.ini");
    CHECK(set_config_int("Sec", "Key", 3));
    CHECK(get_config_int("sec", "key", 0) == 3);

    ini_set_case_insensitive(false);
    CHECK(get_config_int("sec", "key", -1) == -1);
    CHECK(get_config_int("Sec", "Key", -1) == 3);
    (void)g;
}

static void t_sections() {
    const std::string f = fresh("sections.ini");
    write_bytes(f, "[empty]\n[full]\nk=1\n");
    ReloadIniFile();
    CHECK(has_config_section("empty"));
    CHECK(has_config_section(std::string("full")));
    CHECK(!has_config_section("absent"));
    CHECK(!has_config_section(std::string("absent")));
    CHECK(!has_config_section("Empty"));   // case-sensitive
}

static void t_switch_files() {
    const std::string a = fresh("swA.ini");
    CHECK(set_config_int("s", "ka", 1));
    const std::string b = fresh("swB.ini");
    CHECK(get_config_int("s", "ka", -1) == -1);
    CHECK(set_config_int("s", "kb", 2));
    SetIniFile(a.c_str());
    CHECK(get_config_int("s", "ka", -1) == 1);
    CHECK(get_config_int("s", "kb", -1) == -1);
    SetIniFile(b.c_str());
    CHECK(get_config_int("s", "kb", -1) == 2);
    CHECK(get_config_int("s", "ka", -1) == -1);
    CHECK(read_lf(a) == "[s]\nka=1\n");
    CHECK(read_lf(b) == "[s]\nkb=2\n");
    // Missing file: empty data, not an error.
    const std::string c = fresh("swC_missing.ini");
    CHECK(!has_config_section("s"));
    CHECK(!exists(c));
}

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    g_dir = fs::temp_directory_path() / ("inifile_tests_" + std::to_string((long long)stamp));
    fs::create_directories(g_dir);
    ini_set_log_callback(count_log);

    t_roundtrip();
    t_section_order();
    t_comment_attached();
    t_idempotent();
    t_crlf_bom();
    t_special_values();
    t_duplicates();
    t_float_locale();
    t_float_formats();
    t_legacy_numbers();
    t_nulls();
    t_rejected();
    t_batching();
    t_identical_value();
    t_save_failure();
    t_non_ascii_path();
#ifdef _WIN32
    t_ansi_path();
#endif
    t_sections();
    t_switch_files();
    t_case_insensitive();

    SetIniFile("");
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
