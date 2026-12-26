// DIAGNOSTIC (msbuild /p:VitoxUsbSelftest=2 only): games on a real USB drive, one step per start of Vitox. 1 choose USB,
// move, play; 2 play after a restart; 3 move back; 4 move + uninstall from the drive; 5 install an archive onto the drive.
// The test app must be in app-staging (harness app-push); no other title is ever offered or touched.
#pragma warning(disable : 4996)
#include "common.h"
#include "library_install.h"
#include "storage.h"

#include <miniz.h>
#include <vitox_homebrew_launcher.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <thread>
#include <winrt/Windows.Foundation.h>

namespace vitox {
// DIAGNOSTIC build only (msbuild /p:VitoxUsbSelftest=2): the launcher's USB flow with the test app, one step per start.
constexpr char k_test_app[] = "PCSX00006";
// step 5: an archive of the test app is installed onto the drive with the real installer, compared, and removed again
void usb_install_test(const std::wstring &ls) {
    namespace fs = std::filesystem;
    const auto say = [](const char *f, auto... a) { log_line(Log::Lifecycle, f, a...); };
    std::error_code ec;
    storage::refresh();
    const auto drives = storage::drives();
    const fs::path src = fs::path(kDevRoot) / L"app-staging" / widen(k_test_app);
    if (drives.size() != 1 || !fs::exists(src / L"eboot.bin", ec)) {
        say("[usb install test] needs one drive and the test app on the console");
        return;
    }
    const fs::path dir = fs::path(drives[0].vitox()) / L".selftest", zip = dir / L"install-test.zip";
    std::map<std::string, uint32_t> want;
    const auto slurp = [](const fs::path &p) { std::ifstream f(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); };
    const auto crc = [](const std::string &s) { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char *>(s.data()), s.size())); };
    {
        mz_zip_archive z{};
        mz_zip_writer_init_heap(&z, 0, 48u << 20);
        const auto add = [&](const std::string &rel, const std::string &data, mz_uint level) {
            want[rel] = crc(data);
            mz_zip_writer_add_mem(&z, (std::string(k_test_app) + "/" + rel).c_str(), data.data(), data.size(), level);
        };
        for (const auto &e : fs::recursive_directory_iterator(src, ec))
            if (e.is_regular_file())
                add(e.path().lexically_relative(src).generic_string(), slurp(e.path()), MZ_NO_COMPRESSION);
        for (int i = 0; i < 300; ++i)
            add("data/many/d" + std::to_string(i % 7) + "/f" + std::to_string(i) + ".bin", std::string(static_cast<size_t>(i) * 97, static_cast<char>(i)), 6);
        void *p = nullptr;
        size_t n = 0;
        mz_zip_writer_finalize_heap_archive(&z, &p, &n);
        fs::create_directories(dir, ec);
        std::ofstream(zip, std::ios::binary).write(static_cast<const char *>(p), static_cast<std::streamsize>(n));
        say("[usb install test] archive written: %zu file(s), %zu B, on the drive %llu B", want.size(), n, static_cast<unsigned long long>(fs::file_size(zip, ec)));
        mz_free(p);
        mz_zip_writer_end(&z);
    }
    install::uninstall(kDevRoot, ls, "app-staging", k_test_app, k_test_app, false, true, nullptr);
    storage::set_usb(drives[0]);
    {
        install::Installer in(kDevRoot);
        install::Snapshot s;
        const auto wait = [&](install::Phase a, install::Phase b) {
            const auto t0 = GetTickCount64();
            while (GetTickCount64() - t0 < 120000) {
                in.poll(s.version, s);
                if ((s.phase == a || s.phase == b) && !in.busy())
                    return GetTickCount64() - t0;
                Sleep(5);
            }
            return 0ull;
        };
        in.scan();
        unsigned long long t = wait(install::Phase::Files, install::Phase::Done);
        size_t at = SIZE_MAX;
        for (size_t i = 0; i < s.files.size(); ++i)
            if (s.files[i].name == L"install-test.zip")
                at = i;
        say("[usb install test] scan %llu ms, test archive found %d", t, at != SIZE_MAX);
        if (at != SIZE_MAX) {
            in.analyze(at);
            t = wait(install::Phase::Confirm, install::Phase::Done);
            say("[usb install test] analysed in %llu ms: %zu item(s) usb=%d dest '%s' space_ok=%d | %s", t, s.items.size(), !s.items.empty() && s.items[0].usb,
                s.items.empty() ? "" : narrow(s.items[0].dest).c_str(), s.space_ok, narrow(s.message).c_str());
            if (s.phase == install::Phase::Confirm) {
                in.install();
                t = wait(install::Phase::Done, install::Phase::Done);
                say("[usb install test] installed %u failed %u in %llu ms | %s", s.installed, s.failed, t, s.items.empty() ? "" : narrow(s.items[0].result).c_str());
            }
        }
        in.close();
    }
    const fs::path got = fs::path(drives[0].vitox()) / L"games" / widen(k_test_app);
    size_t same = 0, extra = 0;
    for (const auto &e : fs::recursive_directory_iterator(got, ec))
        if (e.is_regular_file()) {
            const auto it = want.find(e.path().lexically_relative(got).generic_string());
            it != want.end() && it->second == crc(slurp(e.path())) ? ++same : ++extra;
        }
    say("[usb install test] on the drive: %zu of %zu file(s) identical, %zu other", same, want.size(), extra);
    uint64_t freed = 0;
    const std::wstring err = install::uninstall(kDevRoot, ls, "usb", k_test_app, k_test_app, false, true, &freed);
    fs::remove_all(dir, ec);
    std::string left;
    for (const auto &e : fs::recursive_directory_iterator(drives[0].vitox(), ec))
        left += " " + e.path().filename().string();
    say("[usb install test] uninstall '%s' freed %llu | left in Vitox's folder:%s", narrow(err).c_str(), static_cast<unsigned long long>(freed), left.c_str());
    graphics_set_resolution_multiplier(2.0f); // the user's value: these tests made the crash guard change it
    for (const wchar_t *f : { L"usbtest-stage.txt", L"usbtest-script.txt", L"usbtest-last.txt" })
        fs::remove(fs::path(ls) / f, ec);
    say("[usb install test] %s", err.empty() && same == want.size() && !extra ? "RESULT PASS" : "RESULT FAIL");
}
void usb_ui_test(const std::wstring &ls, VitoxLaunchConfig &cfg) {
    namespace fs = std::filesystem;
    const fs::path d(ls), stage_f = d / L"usbtest-stage.txt", script = d / L"usbtest-script.txt", last = d / L"launcher_last.txt", keep = d / L"usbtest-last.txt";
    int stage = 0;
    std::ifstream(stage_f) >> stage;
    ++stage;
    std::ofstream(stage_f) << stage;
    std::error_code ec;
    if (stage == 1 && fs::exists(last, ec))
        fs::copy_file(last, keep, fs::copy_options::overwrite_existing, ec);
    static const char *const k_scripts[] = {
        "9000 DOWN\n13000 A\n20000 A\n32000 A\n40000 A\n", // USB, move, done, play
        "9000 A\n", // played from the drive after a restart
        "3000 RB\n4500 DOWN\n5000 DOWN\n5500 DOWN\n6000 DOWN\n6500 DOWN\n7500 A\n8500 DOWN\n9000 DOWN\n9500 DOWN\n12500 A\n16500 UP\n17500 A\n21500 A\n28500 A\n33000 B\n34000 LB\n" // back
    };
    log_line(Log::Lifecycle, "[usb ui test] step %d", stage);
    if (stage <= 3) {
        std::ofstream(script) << k_scripts[stage - 1];
        strcpy_s(cfg.app, k_test_app);
        strcpy_s(cfg.ui_script, "built-in");
        return;
    }
    if (stage > 4) {
        std::thread([ls] {
            winrt::init_apartment();
            Sleep(4000); // (after the launcher's own start: settings loaded, first scan done)
            try {
                usb_install_test(ls);
            } catch (std::exception const &e) {
                log_line(Log::Lifecycle, "[usb install test] exception %s", e.what());
            }
            winrt::uninit_apartment();
        }).detach();
        return;
    }
    std::thread([ls, d, script, last, keep] { // move and uninstall without the UI: only ever this one title
        winrt::init_apartment();
        std::error_code ec;
        storage::refresh();
        const auto drives = storage::drives();
        const fs::path from = fs::path(kDevRoot) / L"app-staging" / widen(k_test_app);
        if (drives.size() == 1 && fs::exists(from, ec)) {
            storage::MoveItem it;
            it.title_id = k_test_app, it.title = L"test", it.from = from.wstring();
            storage::MoveSnapshot s;
            {
                storage::Mover m(kDevRoot, true, drives[0], { it });
                for (uint64_t v = 0; s.phase == storage::MovePhase::Measuring; Sleep(20))
                    if (m.poll(v, s))
                        v = s.version;
                m.start();
                for (uint64_t v = 0; s.phase != storage::MovePhase::Done; Sleep(20))
                    if (m.poll(v, s))
                        v = s.version;
            }
            const fs::path on_usb = fs::path(drives[0].vitox()) / L"games" / widen(k_test_app);
            log_line(Log::Lifecycle, "[usb ui test] moved %u failed %u | on USB %d, on console %d", s.moved, s.failed, fs::exists(on_usb, ec), fs::exists(from, ec));
            uint64_t freed = 0;
            const std::wstring err = install::uninstall(kDevRoot, ls, "usb", k_test_app, k_test_app, false, true, &freed);
            log_line(Log::Lifecycle, "[usb ui test] uninstall '%s' freed %llu | on USB %d, on console %d", narrow(err).c_str(), static_cast<unsigned long long>(freed),
                fs::exists(on_usb, ec), fs::exists(from, ec));
        } else {
            log_line(Log::Lifecycle, "[usb ui test] nothing to do: %zu drive(s)", drives.size());
        }
        if (fs::exists(keep, ec))
            fs::copy_file(keep, last, fs::copy_options::overwrite_existing, ec);
        else
            fs::remove(last, ec);
        fs::remove(keep, ec);
        fs::remove(script, ec);
        log_line(Log::Lifecycle, "[usb ui test] done");
        winrt::uninit_apartment();
    }).detach();
}
} // namespace vitox
