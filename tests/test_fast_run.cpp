// Fast run: list files and the temporary card (core/fast_run).
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "core/fast_run.h"
#include "core/fat_image.h"
#include "tests/testing.h"

namespace fs = std::filesystem;
using namespace osca;

namespace {

// A folder with some files, deleted at the end of the test.
struct Folder {
    fs::path dir = fs::path("test_fast_run_dir");
    Folder() { clean(); fs::create_directories(dir); }
    ~Folder() { clean(); }
    void clean() { std::error_code ec; fs::remove_all(dir, ec); }
    std::string file(const std::string& name, const std::string& text) {
        const fs::path p = dir / name;
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << text;
        return p.string();
    }
};

std::map<std::string, std::string> card_files(FatImage& fat, uint32_t dir, const std::string& prefix) {
    std::map<std::string, std::string> r;
    std::vector<FatImage::Entry> list;
    std::string err;
    CHECK(fat.list(dir, &list, &err));
    for (const auto& e : list) {
        if (e.dir) {
            for (const auto& f : card_files(fat, e.cluster, prefix + e.short_name + "/")) r.insert(f);
        } else {
            std::vector<uint8_t> d;
            CHECK(fat.read_file(e, &d, &err));
            CHECK(e.name == e.short_name);  // no long names, no lower case
            r[prefix + e.short_name] = std::string(d.begin(), d.end());
        }
    }
    return r;
}

std::string plan_error(const std::string& path) {
    FastRunPlan plan;
    std::string err;
    return plan_fast_run(path, "", &plan, &err) ? "" : err;
}

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST(fat_format_sizes) {
    const char* path = "test_format.img";
    for (uint32_t mb : {16u, 32u, 100u, 700u, 2047u}) {
        std::string err;
        CHECK(FatImage::format(path, mb, "OSCA", &err));
        CHECK(fs::file_size(path) == static_cast<uint64_t>(mb) * 1024 * 1024);
        FatImage fat;
        CHECK(fat.open(path, false, &err));
        CHECK(fat.fat_bits() == 16);
        CHECK(fat.label() == "OSCA");
        CHECK(fat.free_bytes() > static_cast<uint64_t>(mb - 2) * 1024 * 1024);
        CHECK(fat.add_file(0, "A.BIN", std::vector<uint8_t>(70000, 7), 0, 0, &err));
        std::vector<FatImage::Entry> list;
        CHECK(fat.list(0, &list, &err) && list.size() == 1);
    }
    std::string err;
    CHECK(!FatImage::format(path, 15, "OSCA", &err));
    CHECK(!FatImage::format(path, 2048, "OSCA", &err));
    std::remove(path);
}

TEST(fast_run_program) {
    Folder d;
    const std::string flx = d.file("demo.flx", "prog");
    d.file("other.bin", "no");
    FastRunPlan p;
    std::string err;
    CHECK(plan_fast_run(flx, " 40 X ", &p, &err));
    CHECK(p.items.size() == 1 && p.program == "DEMO.FLX" && p.command() == "demo 40 X" && p.symbols.empty());
    d.file("demo.symbol", "");
    CHECK(plan_fast_run(flx, "", &p, &err) && has(p.symbols, "demo.symbol") && p.command() == "demo");
    d.file("demo.sym", "");
    CHECK(plan_fast_run(flx, "", &p, &err) && has(p.symbols, "demo.sym") && !has(p.symbols, "demo.symbol"));

    CHECK(has(plan_error((d.dir / "none.flx").string()), "not found"));
    CHECK(has(plan_error(d.file("long-name-demo.flx", "")), "8.3"));
    CHECK(has(plan_error(d.file("dir.flx", "")), "built into FLOS"));
    CHECK(!plan_fast_run(flx, std::string(60, 'x'), &p, &err) && has(err, "longer"));
    CHECK(fast_run_file("a/B.FLS") && fast_run_file("x.Exe") && !fast_run_file("x.img") && !fast_run_file("a.flx/b"));
}

TEST(fast_run_list) {
    Folder d;
    d.file("p/my build/demo.flx", "prog");
    d.file("p/my build/demo.sym", "");
    d.file("p/font.bin", "font");
    d.file("p/gfx/a.bin", "a");
    d.file("p/gfx/B.BIN", "b");
    d.file("p/gfx/notes-that-are-long.txt", "x");
    d.file("p/music/one.mod", "1");
    d.file("p/music/sub/two.mod", "2");
    d.file("p/music/.hidden", "x");
    d.file("shared/sine.bin", "sine");
    d.file("shared/one.fnt", "f1");
    d.file("shared/two.fnt", "f2");
    d.file("cmds/HELP.FLX", "help");
    d.file("cmds/SET.FLX", "set");
    d.file("cmds/README.TXT", "x");
    d.file("p/myset.flx", "own");
    const std::string fls = d.file("p/demo.fls",
        "\xEF\xBB\xBF; comment\r\n\r\n"
        "my build/demo.flx 40   ; the program\r\n"
        "font.bin\r\n"
        "./gfx/*.bin\r\n"
        "gfx\\a.bin ; twice is fine\r\n"
        "music/\r\n"
        "../shared/sine.bin = data/wave.bin\r\n"
        "../shared/*.fnt = /fonts\r\n"
        "myset.flx = commands/set.flx\r\n"
        "font.bin = copies/");
    FastRunPlan p;
    std::string err;
    CHECK(plan_fast_run(fls, "", &p, &err));
    CHECK(err.empty());
    CHECK(p.program == "DEMO.FLX" && p.command() == "demo 40" && has(p.symbols, "demo.sym"));
    FastRunPlan q;
    CHECK(plan_fast_run(fls, "50", &q, &err) && q.command() == "demo 50");

    TempCard card;
    CHECK(card.create(p, (d.dir / "cmds").string(), &err));
    const std::string first = card.path();
    {
        FatImage fat;
        CHECK(fat.open(first, true, &err));
        const std::map<std::string, std::string> want = {
            {"DEMO.FLX", "prog"}, {"FONT.BIN", "font"}, {"GFX/A.BIN", "a"}, {"GFX/B.BIN", "b"},
            {"MUSIC/ONE.MOD", "1"}, {"MUSIC/SUB/TWO.MOD", "2"}, {"DATA/WAVE.BIN", "sine"},
            {"FONTS/ONE.FNT", "f1"}, {"FONTS/TWO.FNT", "f2"}, {"COMMANDS/SET.FLX", "own"},
            {"COMMANDS/HELP.FLX", "help"}, {"COPIES/FONT.BIN", "font"}};
        CHECK(card_files(fat, 0, "") == want);
    }
    // A failed rebuild keeps the old card; a good one replaces it.
    FastRunPlan broken = p;
    broken.items[1].host += ".gone";
    CHECK(!card.create(broken, "", &err) && card.path() == first && fs::exists(first));
    CHECK(card.create(p, "", &err) && card.path() != first && fs::exists(first));
    card.remove_old();
    CHECK(!fs::exists(first) && fs::exists(card.path()));
    const std::string second = card.path();
    card.remove();
    CHECK(!fs::exists(second));
}

TEST(fast_run_list_errors) {
    Folder d;
    d.file("demo.flx", "prog");
    d.file("a.bin", "a");
    d.file("gfx/a.bin", "a2");
    d.file("gfx/long-picture-name.bin", "x");
    auto error = [&](const std::string& lines) { return plan_error(d.file("t.fls", "demo.flx\n" + lines)); };
    CHECK(error("a.bin").empty());
    CHECK(has(error("a.bin\nmissing.bin"), "t.fls line 3: not found"));
    CHECK(has(error("*.xyz"), "line 2: no file matches"));
    CHECK(has(error("gfx/*.bin"), "\"long-picture-name.bin\" is not an 8.3 name"));
    CHECK(has(error("gfx/"), "8.3"));
    CHECK(error("gfx/long-picture-name.bin = gfx/pic.bin").empty());
    CHECK(has(error("gfx/a.bin = a.bin\na.bin"), "line 3: two files would be A.BIN"));
    CHECK(has(error("a.bin = gfx\ngfx/a.bin"), "both a file and a folder"));
    CHECK(has(error("../x/*.bin"), "= data/"));
    CHECK(has(error("a.bin ="), "after '='"));
    CHECK(has(error("a.bin = ../b.bin"), "not a path on the card"));
    CHECK(has(error("g*/a.bin"), "last part"));
    CHECK(has(plan_error(d.file("t.fls", "a.bin\ndemo.flx")), "line 1: the first entry must be the program"));
    CHECK(has(plan_error(d.file("t.fls", "; nothing\n")), "no program"));
    CHECK(has(plan_error((d.dir / "none.fls").string()), "Can't read"));
}
