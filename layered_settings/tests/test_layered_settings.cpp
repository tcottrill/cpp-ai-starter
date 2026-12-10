// Unit tests for the layered ini store (layered_settings).
#include "microtest.h"
#include "../layered_settings.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using layset::Store;
namespace fs = std::filesystem;

static fs::path g_dir;

static std::string tmp(const char* name) { return (g_dir / name).string(); }

static void write_file(const std::string& path, const std::string& content)
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << content;
}

static std::string read_file(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void test_missing_file()
{
    Store s;
    s.Set("a", "b", "c");                       // must be emptied by Load
    CHECK(s.Load(tmp("does_not_exist.ini")));
    CHECK(s.Empty());
    CHECK_EQ(s.MalformedLines(), 0);
}

static void test_round_trip()
{
    Store s;
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            s.Set("sec" + std::to_string(i), "key" + std::to_string(k), "v" + std::to_string(i * 10 + k));
    std::string p = tmp("round.ini");
    CHECK(s.Save(p));
    CHECK(!fs::exists(p + ".tmp"));
    Store t;
    CHECK(t.Load(p));
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            CHECK(t.GetString("sec" + std::to_string(i), "key" + std::to_string(k)) == "v" + std::to_string(i * 10 + k));
    std::vector<std::string> names = t.Sections();
    CHECK_EQ((int)names.size(), 3);
    CHECK(names.size() == 3 && names[0] == "sec0" && names[1] == "sec1" && names[2] == "sec2");
}

static void test_unknown_data_preserved()
{
    std::string p = tmp("unknown.ini");
    write_file(p,
        "; top comment\n"
        "[mouse abc]\n"
        "counts_per_turn=1200\n"
        "[device X]\n"
        "# keep me\n"
        "cal.0.0=-0.93,0.02,0.97\n"
        "other=1\n");
    Store s;
    CHECK(s.Load(p));
    s.SetInt("device X", "other", 2);
    CHECK(s.Save(p));
    Store t;
    CHECK(t.Load(p));
    CHECK(t.GetString("mouse abc", "counts_per_turn") == "1200");
    CHECK(t.GetString("device X", "cal.0.0") == "-0.93,0.02,0.97");
    CHECK_EQ(t.GetInt("device X", "other", 0), 2);
    std::string raw = read_file(p);
    CHECK(raw.find("# keep me\n") != std::string::npos);
    CHECK(raw.find("; top comment\n") != std::string::npos);
    CHECK(raw.find("\r") == std::string::npos);
}

static void test_section_names()
{
    std::vector<std::string> names;
    names.push_back("device DI:{6F1D2B60-D5A0-11CF-BFC7-444553540000}");
    names.push_back("we]ird ;name= with spaces");
    names.push_back(std::string(256, 'n'));
    Store s;
    for (size_t i = 0; i < names.size(); ++i) s.Set(names[i], "k", "v" + std::to_string(i));
    std::string p = tmp("names.ini");
    CHECK(s.Save(p));
    Store t;
    CHECK(t.Load(p));
    CHECK_EQ(t.MalformedLines(), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        CHECK(t.HasSection(names[i]));
        CHECK(t.GetString(names[i], "k") == "v" + std::to_string(i));
    }
}

static void test_malformed()
{
    std::string p = tmp("bad.ini");
    write_file(p,
        "key=1\n"                               // before any section
        "[good]\n"
        "garbage\n"
        "=novalue\n"
        "a=1\n" + std::string(5000, 'x') + "\n"
        "[good2]\n"
        "b=2\n");
    Store s;
    CHECK(s.Load(p));
    CHECK_EQ(s.MalformedLines(), 4);
    CHECK_EQ(s.GetInt("good", "a", 0), 1);
    CHECK_EQ(s.GetInt("good2", "b", 0), 2);
    CHECK(!s.Has("good", "key"));
}

static void test_typed_getters()
{
    Store s;
    s.Set("s", "deadzone", "abc");
    s.Set("s", "big", "1e999");
    s.Set("s", "nan", "nan");
    s.Set("s", "inf", "inf");
    s.Set("s", "half", "0.25");
    s.Set("s", "ovf", "99999999999");
    CHECK_EQ(s.GetInt("s", "deadzone", 7), 7);
    CHECK_EQ(s.GetInt("s", "missing", 9), 9);
    CHECK_EQ(s.GetInt("s", "ovf", 3), 3);
    CHECK(s.GetFloat("s", "big", 0.5f) == 0.5f);
    CHECK(s.GetFloat("s", "nan", 0.5f) == 0.5f);
    CHECK(s.GetFloat("s", "inf", 0.5f) == 0.5f);
    CHECK(s.GetFloat("s", "deadzone", 0.5f) == 0.5f);
    CHECK(s.GetFloat("s", "half", 0.0f) == 0.25f);

    std::string p = tmp("pad.ini");
    write_file(p, "[s]\nx= 12 \n");
    Store t;
    CHECK(t.Load(p));
    CHECK_EQ(t.GetInt("s", "x", 0), 12);
}

static void test_resolve()
{
    Store s;
    s.Set("game g gamepad", "deadzone", "30");
    s.Set("device D", "deadzone", "20");
    s.Set("device D", "only_dev", "5");
    std::vector<std::string> chain;
    chain.push_back("game g gamepad");
    chain.push_back("device D");
    chain.push_back("missing");
    std::string v;
    CHECK(s.Resolve("deadzone", chain, &v));
    CHECK(v == "30");
    CHECK(s.Resolve("only_dev", chain, &v));
    CHECK(v == "5");
    v = "untouched";
    CHECK(!s.Resolve("nothing", chain, &v));
    CHECK(v == "untouched");
    CHECK(s.Resolve("deadzone", chain, nullptr));
}

static void test_erase()
{
    Store s;
    s.Set("a", "k", "1");
    s.Set("b", "k", "2");
    s.Erase("a", "k");
    std::string p = tmp("erase.ini");
    CHECK(s.Save(p));
    CHECK(read_file(p).find("[a]") == std::string::npos);
    CHECK(read_file(p).find("[b]") != std::string::npos);
    s.EraseSection("zzz");                     // no-op
    CHECK(s.HasSection("b"));
    s.EraseSection("b");
    CHECK(!s.HasSection("b"));
    s.Erase("nosuch", "k");                    // no-op
}

static void test_save_failure()
{
    Store s;
    s.Set("a", "k", "1");
    fs::path bad = g_dir / "no_such_folder" / "x.ini";
    CHECK(!s.Save(bad.string()));
    CHECK(!fs::exists(g_dir / "no_such_folder"));
    CHECK(!fs::exists(bad.string() + ".tmp"));

    // An existing file stays untouched when the temp file cannot be created.
    std::string p = tmp("keep.ini");
    write_file(p, "[old]\nk=1\n");
    fs::create_directory(p + ".tmp");          // a directory squats on the temp name
    CHECK(!s.Save(p));
    CHECK(read_file(p) == "[old]\nk=1\n");
    fs::remove(p + ".tmp");
}

static void test_crlf()
{
    std::string a = tmp("lf.ini"), b = tmp("crlf.ini");
    write_file(a, "[s]\nk=v\nn=3\n; c\n[t]\nz=1\n");
    write_file(b, "[s]\r\nk=v\r\nn=3\r\n; c\r\n[t]\r\nz=1\r\n");
    Store x, y;
    CHECK(x.Load(a));
    CHECK(y.Load(b));
    CHECK(y.GetString("s", "k") == "v");
    CHECK_EQ(y.GetInt("s", "n", 0), 3);
    CHECK_EQ(y.GetInt("t", "z", 0), 1);
    CHECK_EQ(y.MalformedLines(), 0);
    CHECK(x.Sections() == y.Sections());
    std::string out = tmp("crlf_out.ini");
    CHECK(y.Save(out));
    CHECK(read_file(out) == read_file(a));
}

static void test_value_semicolon_and_equals()
{
    std::string p = tmp("semi.ini");
    write_file(p, "[s]\n  name = A;B=C  \n");
    Store s;
    CHECK(s.Load(p));
    CHECK(s.GetString("s", "name") == "A;B=C");
}

static void test_set_sanitises()
{
    Store s;
    s.Set("dev\nice]\n[evil", "k\n[x]", "v\r\nother=1");
    std::string p = tmp("forge.ini");
    CHECK(s.Save(p));
    Store t;
    CHECK(t.Load(p));
    CHECK_EQ(t.MalformedLines(), 0);
    CHECK_EQ((int)t.Sections().size(), 1);
    CHECK(!t.HasSection("evil") && !t.HasSection("x"));
    CHECK(!t.Has("dev ice] [evil", "other"));

    Store e;
    e.Set("s", "a=b", "1");
    e.Set("s", ";k", "1");
    std::string p2 = tmp("keys.ini");
    CHECK(e.Save(p2));
    Store u;
    CHECK(u.Load(p2));
    CHECK_EQ(u.GetInt("s", "a_b", 0), 1);
    CHECK_EQ(u.GetInt("s", "_;k", 0), 1);

    Store n;
    n.Set("", "k", "v");
    n.Set("s", "", "v");
    n.Set("  ", "k", "v");
    CHECK(n.Empty());
}

static void test_keys()
{
    Store s;
    CHECK(s.Keys("nope").empty());
    s.Set("a", "z", "1");
    s.Set("a", "b", "2");
    s.Set("a", "m", "3");
    s.Set("other", "q", "9");
    std::vector<std::string> k = s.Keys("a");
    CHECK(k.size() == 3 && k[0] == "z" && k[1] == "b" && k[2] == "m");
    s.Set("a", "b", "5");   // overwrite keeps order and count
    CHECK(s.Keys("a").size() == 3);

    const std::string p = tmp("keys.ini");
    write_file(p, "[c]\n; comment\nx=1\n# another\ny=2\n");
    Store l;
    CHECK(l.Load(p));
    k = l.Keys("c");
    CHECK(k.size() == 2 && k[0] == "x" && k[1] == "y");

    l.Erase("c", "x");
    l.Erase("c", "y");
    CHECK(l.Keys("c").empty());
    CHECK(l.HasSection("c"));
}

static void run_all()
{
    g_dir = fs::temp_directory_path() / "aae_layered_settings_test";
    fs::remove_all(g_dir);
    fs::create_directories(g_dir);
    test_missing_file();
    test_round_trip();
    test_unknown_data_preserved();
    test_section_names();
    test_malformed();
    test_typed_getters();
    test_resolve();
    test_erase();
    test_save_failure();
    test_crlf();
    test_value_semicolon_and_equals();
    test_set_sanitises();
    test_keys();
    std::error_code ec;
    fs::remove_all(g_dir, ec);
}

TEST_MAIN()
