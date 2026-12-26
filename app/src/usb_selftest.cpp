// DIAGNOSTIC (compiled into the app only with msbuild /p:VitoxUsbSelftest=1, and into the PC test): everything Vitox does
// with files, on a USB drive path. `dir` must not exist; it is created and removed again.
#pragma warning(disable : 4996) // the C runtime functions named here are the ones the program itself uses
#include "common.h"

#include <boost/filesystem.hpp>
#include <boost/filesystem/fstream.hpp>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sys/stat.h>

namespace vitox {
int usb_selftest(const std::wstring &dir, const std::wstring &local) {
    namespace fs = std::filesystem;
    namespace bfs = boost::filesystem;
    using clk = std::chrono::steady_clock;
    const auto say = [](const std::string &s) { log_line(Log::Fs, "[usb selftest] %s", s.c_str()); };
    int bad = 0, n = 0;
    auto t0 = clk::now();
    const auto ms = [&] { return std::chrono::duration<double, std::milli>(clk::now() - t0).count(); };
    const auto check = [&](const char *what, bool ok, const std::string &more = {}) {
        ++n;
        bad += !ok;
        char b[64];
        snprintf(b, sizeof(b), " (%.1f ms)", ms());
        say(std::string(ok ? "PASS " : "**FAIL** ") + what + b + (more.empty() ? "" : " " + more));
        t0 = clk::now();
    };
    const fs::path d(dir), loc = fs::path(local) / L"usb-selftest";
    std::error_code ec;
    const bool parent = fs::exists(d.parent_path(), ec);
    if (d.filename() == L".selftest" && fs::exists(d, ec)) { // of an earlier run of this test
        const auto k = fs::remove_all(d, ec);
        check("std: remove_all of an earlier session's folder", !ec && !fs::exists(d, ec), std::to_string(k) + " " + ec.message());
    }
    if (fs::exists(d, ec)) {
        say("the test folder already exists: nothing done");
        return -1;
    }
    check("std: a missing folder does not exist", !fs::exists(d, ec) && !ec, ec.message());
    try {
        const std::string bin = [] { std::string s(300001, 0); unsigned x = 1; for (char &c : s) c = static_cast<char>((x = x * 1103515245u + 12345u) >> 16); return s; }();
        const auto slurp = [](const fs::path &p) { std::ifstream f(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); };
        fs::remove_all(loc, ec);
        fs::create_directories(loc, ec);
        ec.clear();
        check("std: create_directories, nested", fs::create_directories(d / L"a" / L"b" / L"c", ec) && !ec, ec.message());
        check("std: again is no error", !fs::create_directories(d / L"a" / L"b" / L"c", ec) && !ec, ec.message());
        check("std: is_directory", fs::is_directory(d / L"a/b", ec) && !fs::is_regular_file(d / L"a", ec) && !ec);
        { std::ofstream f(d / L"a" / L"one.bin", std::ios::binary | std::ios::trunc); f << bin; }
        check("ofstream write", fs::file_size(d / L"a" / L"one.bin", ec) == bin.size() && !ec, ec.message());
        check("ifstream read back", slurp(d / L"a" / L"one.bin") == bin);
        { std::ifstream f(d / L"a" / L"one.bin", std::ios::binary | std::ios::ate); check("ifstream ate + tellg", f && static_cast<size_t>(f.tellg()) == bin.size()); }
        { std::ofstream f(d / L"a" / L"one.bin", std::ios::binary | std::ios::app); f << "tail"; }
        check("ofstream append", slurp(d / L"a" / L"one.bin") == bin + "tail");
        { std::ofstream f((d / L"a" / L"text.txt").string()); f << "l1\nl2\n"; }
        { std::ifstream f((d / L"a" / L"text.txt").string()); std::string x, y; std::getline(f, x); std::getline(f, y); check("char paths, text mode", x == "l1" && y == "l2" && fs::file_size(d / L"a" / L"text.txt") == 8); }
        { std::ifstream f(d / L"a" / L"none.bin", std::ios::binary); check("ifstream of a missing file fails", !f); }
        {
            FILE *f = _wfopen((d / L"a/one.bin").c_str(), L"rb");
            char b[8] = {};
            const bool ok = f && _fseeki64(f, 300000, SEEK_SET) == 0 && fread(b, 1, 5, f) == 5 && b[0] == bin[300000] && memcmp(b + 1, "tail", 4) == 0 && _ftelli64(f) == 300005;
            check("_wfopen, forward slash, seek, read", ok);
            if (f) fclose(f);
            f = fopen((d / L"a" / L"one.bin").string().c_str(), "r+b");
            const bool w = f && fwrite("XY", 1, 2, f) == 2 && fclose(f) == 0;
            check("fopen r+b changes in place", w && slurp(d / L"a" / L"one.bin").substr(0, 3) == "XY" + bin.substr(2, 1));
            errno = 0;
            f = _wfopen((d / L"nodir" / L"x").c_str(), L"rb");
            check("_wfopen of a missing file: ENOENT", !f && errno == ENOENT);
        }
        { struct _stat64 st{}; check("_wstat64", _wstat64((d / L"a" / L"one.bin").c_str(), &st) == 0 && st.st_size == 300005 && (st.st_mode & _S_IFREG) && st.st_mtime > 1700000000); }
        { std::set<std::wstring> s; for (auto &e : fs::directory_iterator(d / L"a", ec)) s.insert(e.path().filename().wstring()); check("std: directory_iterator", !ec && s == std::set<std::wstring>{ L"b", L"one.bin", L"text.txt" }, ec.message()); }
        { int k = 0; for (auto &e : fs::recursive_directory_iterator(d, ec)) k += e.is_directory() ? 100 : 1; check("std: recursive_directory_iterator", !ec && k == 302, std::to_string(k)); }
        { fs::directory_iterator it(d / L"nope", ec); check("std: listing a missing folder fails", static_cast<bool>(ec), ec.message()); ec.clear(); }
        fs::copy_file(d / L"a" / L"one.bin", loc / L"copy.bin", ec);
        check("std: copy_file USB -> console", !ec && fs::file_size(loc / L"copy.bin") == 300005, ec.message());
        fs::copy_file(loc / L"copy.bin", d / L"a" / L"b" / L"back.bin", ec);
        check("std: copy_file console -> USB", !ec && slurp(d / L"a" / L"b" / L"back.bin") == slurp(loc / L"copy.bin"), ec.message());
        fs::copy_file(d / L"a" / L"text.txt", d / L"a" / L"b" / L"back.bin", ec);
        check("std: copy_file refuses to overwrite", static_cast<bool>(ec), ec.message());
        ec.clear();
        fs::copy_file(d / L"a" / L"text.txt", d / L"a" / L"b" / L"back.bin", fs::copy_options::overwrite_existing, ec);
        check("std: copy_file overwrite", !ec && fs::file_size(d / L"a" / L"b" / L"back.bin") == 8, ec.message());
        fs::rename(d / L"a" / L"text.txt", d / L"a" / L"b" / L"moved.txt", ec);
        check("std: rename a file into another folder", !ec && fs::exists(d / L"a" / L"b" / L"moved.txt") && !fs::exists(d / L"a" / L"text.txt"), ec.message());
        fs::rename(d / L"a" / L"b" / L"moved.txt", d / L"a" / L"b" / L"back.bin", ec);
        check("std: rename over an existing file", !ec && !fs::exists(d / L"a" / L"b" / L"moved.txt") && fs::file_size(d / L"a" / L"b" / L"back.bin") == 8, ec.message());
        fs::rename(d / L"a", d / L"z", ec);
        check("std: rename a folder", !ec && fs::exists(d / L"z" / L"b" / L"back.bin") && !fs::exists(d / L"a"), ec.message());
        fs::create_directories(d / L"a", ec);
        fs::rename(d / L"z", d / L"a" / L"z2", ec);
        check("std: move a folder into a folder", !ec && fs::exists(d / L"a" / L"z2" / L"one.bin"), ec.message());
        { const auto c = fs::weakly_canonical(d / L"a" / L"." / L"z2" / L".." / L"z2" / L"one.bin", ec); check("std: weakly_canonical", !ec && _wcsicmp(c.c_str(), (d / L"a" / L"z2" / L"one.bin").c_str()) == 0, ec.message() + " " + narrow(c.wstring())); }
        { const auto sp = fs::space(d, ec); check("std: space", !ec && sp.available > 0 && sp.capacity >= sp.available, std::to_string(sp.available >> 20) + " MiB free " + ec.message()); }
        // the emulator core: boost::filesystem
        const bfs::path q(d.wstring());
        boost::system::error_code be;
        check("boost: exists / is_directory / missing", bfs::exists(q, be) && bfs::is_directory(q / "a", be) && !bfs::exists(q / "nix", be) && bfs::is_regular_file(q / "a/z2/one.bin", be));
        check("boost: file_size", bfs::file_size(q / "a/z2/one.bin", be) == 300005 && !be, be.message());
        { int k = 0; for (bfs::recursive_directory_iterator it(q, be), e; !be && it != e; it.increment(be)) k += bfs::is_directory(it->status()) ? 100 : 1; check("boost: recursive_directory_iterator", !be && k == 402, std::to_string(k) + " " + be.message()); }
        check("boost: create_directories", bfs::create_directories(q / "bb/cc", be) && !be, be.message());
        { bfs::ofstream f(q / "bb/cc/x.bin", std::ios::binary); f << "12345"; }
        { bfs::ifstream f(q / "bb/cc/x.bin", std::ios::binary); std::string s; f >> s; check("boost: fstream", s == "12345"); }
        bfs::rename(q / "bb/cc/x.bin", q / "bb/y.bin", be);
        check("boost: rename", !be && bfs::exists(q / "bb/y.bin"), be.message());
        { const auto w = bfs::weakly_canonical(q / "bb/../bb/y.bin", be); check("boost: weakly_canonical", !be && w.filename() == "y.bin", be.message() + " " + w.string()); }
        check("boost: remove", bfs::remove(q / "bb/y.bin", be) && !be && !bfs::exists(q / "bb/y.bin"), be.message());
        check("boost: remove_all", bfs::remove_all(q / "bb", be) >= 2 && !be && !bfs::exists(q / "bb"), be.message());
        // removal and speed
        check("std: remove a folder that is not empty fails", !fs::remove(d / L"a", ec) && ec, ec.message());
        ec.clear();
        fs::create_directories(d / L"many", ec);
        t0 = clk::now();
        int made = 0;
        for (int i = 0; i < 200; ++i) { std::ofstream f(d / L"many" / (std::to_wstring(i) + L".bin"), std::ios::binary); made += static_cast<bool>(f << i); }
        check("200 files created", made == 200);
        int got = 0;
        for (int i = 0; i < 200; ++i) { std::ifstream f(d / L"many" / (std::to_wstring(i) + L".bin"), std::ios::binary); int v = -1; f >> v; got += v == i; }
        check("200 files opened and read", got == 200);
        check("200 x exists", [&] { for (int i = 0; i < 200; ++i) if (!fs::exists(d / L"many" / (std::to_wstring(i) + L".bin"), ec)) return false; return true; }());
        { const auto k = fs::remove_all(d / L"many", ec); check("std: remove_all of 200 files", !ec && k == 201 && !fs::exists(d / L"many", ec), std::to_string(k) + " " + ec.message()); }
    } catch (std::exception const &e) {
        check("no exception", false, e.what());
    }
    ec.clear();
    fs::remove_all(d, ec);
    check("clean-up", !ec && !fs::exists(d, ec), ec.message());
    fs::remove_all(loc, ec);
    if (!parent && d.has_relative_path() && d.parent_path() != d.root_path())
        fs::remove(d.parent_path(), ec); // (only when empty)
    say(std::string(bad ? "RESULT FAIL " : "RESULT PASS ") + std::to_string(n - bad) + "/" + std::to_string(n));
    return bad;
}
} // namespace vitox
