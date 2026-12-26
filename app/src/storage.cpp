// Vitox 0.5.0.65: game storage (console / USB drive) - see storage.h.
#include "storage.h"

#include "common.h"
#include "library_install.h"
#include "usb_fs.h"

#include <miniz.h>
#include <vitox_homebrew_launcher.h>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <thread>

namespace vitox::storage {
namespace fs = std::filesystem;

namespace {
std::mutex g_m;
std::vector<Drive> g_drives;
std::wstring g_unreadable;
uint64_t g_version = 1;
bool g_chosen = false, g_usb = false;
uint32_t g_serial = 0;

bool on_disk(const fs::path &p) {
    std::error_code ec;
    return fs::exists(p, ec);
}
bool plain_id(const std::string &s) { // a TITLE_ID used as one folder name
    return s.size() == 9 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
}
} // namespace

void refresh() {
    std::vector<Drive> found;
    std::vector<usbfs::Entry> usb;
    std::wstring bad;
    HRESULT bad_hr = S_OK;
    try {
        for (auto const &d : winrt::Windows::Storage::KnownFolders::RemovableDevices().GetFoldersAsync().get()) {
            Drive x;
            x.root = d.Path();
            x.name = d.DisplayName();
            if (x.root.size() < 2 || x.root[1] != L':')
                continue;
            if (x.root.back() != L'\\')
                x.root += L'\\';
            // 0.5.0.70: paths on this drive go through the drive's StorageFolder from here on (usb_fs.h)
            HANDLE h = INVALID_HANDLE_VALUE;
            usbfs::Volume v;
            const auto be = usbfs::make_winrt_backend(winrt::get_abi(d), x.root);
            HRESULT hr = be ? be->folder(L"", FILE_READ_ATTRIBUTES | SYNCHRONIZE, &h) : E_NOINTERFACE;
            if (SUCCEEDED(hr) && !usbfs::volume(h, v))
                hr = E_FAIL;
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
            if (FAILED(hr)) { // (just removed, or not readable)
                if (bad.empty()) {
                    bad = x.name.empty() ? x.root : x.name;
                    bad_hr = hr;
                }
                continue;
            }
            x.serial = v.serial, x.file_system = v.file_system;
            x.free_bytes = v.free_bytes, x.total_bytes = v.total_bytes;
            const wchar_t letter = static_cast<wchar_t>(towupper(x.root[0]));
            if (letter >= L'A' && letter <= L'Z')
                usb.push_back({ letter, be, v.serial });
            found.push_back(std::move(x));
        }
    } catch (winrt::hresult_error const &e) {
        static std::atomic<bool> logged{ false };
        if (!logged.exchange(true))
            log_line(Log::Lifecycle, "storage: listing USB drives failed 0x%08lX", static_cast<unsigned long>(e.code()));
    }
    usbfs::set_drives(usb);
#if VITOX_USB_SIM
    if (found.empty()) { // DIAGNOSTIC build only: a folder on the app's own volume stands in for the drive
        Drive x;
        x.root = std::wstring(winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path()) + L"\\usb-sim\\";
        x.name = L"Simulated USB (test)";
        x.file_system = L"NTFS";
        x.serial = 0x51310001;
        std::error_code ec;
        fs::create_directories(x.root, ec);
        free_space(x.root, x.free_bytes);
        x.total_bytes = x.free_bytes;
        found.push_back(std::move(x));
    }
#endif
    std::vector<std::wstring> roots;
    std::vector<const wchar_t *> ptrs;
    for (const Drive &d : found)
        roots.push_back(d.vitox());
    for (const std::wstring &r : roots)
        ptrs.push_back(r.c_str());
    vitox_launcher_set_usb_roots(ptrs.data(), static_cast<unsigned>(ptrs.size()));
    std::lock_guard<std::mutex> lock(g_m);
    bool same = found.size() == g_drives.size();
    for (size_t i = 0; same && i < found.size(); ++i)
        same = found[i].root == g_drives[i].root && found[i].serial == g_drives[i].serial;
    if (!same) {
        ++g_version;
        log_line(Log::Lifecycle, "storage: %u USB drive(s)", static_cast<unsigned>(found.size()));
        for (const Drive &d : found)
            log_line(Log::Lifecycle, "storage:   %s '%s' %s serial %08X, %llu of %llu MiB free", narrow(d.root).c_str(), narrow(d.name).c_str(),
                narrow(d.file_system).c_str(), d.serial, d.free_bytes >> 20, d.total_bytes >> 20);
    }
    g_drives = std::move(found);
    if (bad != g_unreadable && !bad.empty()) // 0.6.0.7: once per drive, not every 4 seconds
        log_line(Log::Lifecycle, "storage: '%s' cannot be used: 0x%08lX", narrow(bad).c_str(), static_cast<unsigned long>(bad_hr));
    g_unreadable = std::move(bad);
}
std::wstring unreadable() {
    std::lock_guard<std::mutex> lock(g_m);
    return g_unreadable;
}

std::vector<Drive> drives() {
    std::lock_guard<std::mutex> lock(g_m);
    return g_drives;
}
uint64_t drives_version() {
    std::lock_guard<std::mutex> lock(g_m);
    return g_version;
}

bool chosen() {
    std::lock_guard<std::mutex> lock(g_m);
    return g_chosen;
}
bool usb() {
    std::lock_guard<std::mutex> lock(g_m);
    return g_usb;
}
void set_console() {
    std::lock_guard<std::mutex> lock(g_m);
    g_chosen = true;
    g_usb = false;
}
void set_usb(const Drive &d) {
    std::lock_guard<std::mutex> lock(g_m);
    g_chosen = g_usb = true;
    g_serial = d.serial;
}
std::wstring setting_text() {
    std::lock_guard<std::mutex> lock(g_m);
    if (!g_chosen)
        return {};
    if (!g_usb)
        return L"console";
    wchar_t b[24];
    swprintf_s(b, L"usb:%08X", g_serial);
    return b;
}
void set_from_text(const std::wstring &v) {
    std::lock_guard<std::mutex> lock(g_m);
    g_chosen = v == L"console" || (v.rfind(L"usb:", 0) == 0 && v.size() > 4);
    g_usb = g_chosen && v != L"console";
    g_serial = g_usb ? static_cast<uint32_t>(wcstoul(v.c_str() + 4, nullptr, 16)) : 0;
}
bool chosen_drive(Drive &out) {
    std::lock_guard<std::mutex> lock(g_m);
    if (!g_usb)
        return false;
    for (const Drive &d : g_drives)
        if (d.serial == g_serial) {
            out = d;
            return true;
        }
    return false;
}

bool free_space(const std::wstring &path, uint64_t &free_bytes) {
    fs::path p(path);
    std::error_code ec;
    while (!p.empty() && !fs::exists(p, ec) && p.has_relative_path())
        p = p.parent_path();
    ULARGE_INTEGER avail{}, total{}, all{};
    if (!GetDiskFreeSpaceExW(p.c_str(), &avail, &total, &all))
        return false;
    free_bytes = avail.QuadPart;
    return true;
}

std::wstring prepare(const Drive &d) {
    std::error_code ec;
    const fs::path games = fs::path(d.vitox()) / L"games", test = fs::path(d.vitox()) / L"write-test.tmp";
    fs::create_directories(games, ec);
    DWORD err = static_cast<DWORD>(ec.value());
    bool ok = !ec;
    if (ok) {
        static const char k[] = "Vitox";
        char b[sizeof(k)] = {};
        DWORD n = 0;
        HANDLE h = CreateFile2(test.c_str(), GENERIC_WRITE, 0, CREATE_ALWAYS, nullptr);
        ok = h != INVALID_HANDLE_VALUE && WriteFile(h, k, sizeof(k), &n, nullptr) && n == sizeof(k);
        err = ok ? 0 : GetLastError();
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        if (ok) {
            h = CreateFile2(test.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr);
            ok = h != INVALID_HANDLE_VALUE && ReadFile(h, b, sizeof(b), &n, nullptr) && memcmp(b, k, sizeof(k)) == 0;
            err = ok ? 0 : GetLastError();
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
        }
        fs::remove(test, ec);
    }
    log_line(Log::Lifecycle, "storage: prepare %s (%s, serial %08X) -> %s", narrow(d.root).c_str(), narrow(d.file_system).c_str(), d.serial, ok ? "OK" : win32_err(err).c_str());
    if (ok)
        return {};
    if (err == ERROR_WRITE_PROTECT)
        return L"This USB drive is write-protected.";
    if (err == ERROR_ACCESS_DENIED)
        return L"The console does not let Vitox write to this USB drive. Format it as NTFS or exFAT for media use, then try again.";
    if (err == ERROR_DISK_FULL)
        return L"This USB drive is full.";
    return L"This USB drive could not be used (" + widen(win32_err(err)) + L").";
}

// ================================================================ moving games
struct Mover::Impl {
    std::wstring dev;
    bool usb_target;
    Drive drv;
    mutable std::mutex m;
    MoveSnapshot s;
    std::thread worker;
    std::atomic<bool> stop{ false }, running{ false };
    std::atomic<uint64_t> done{ 0 };

    fs::path console_dlc(const std::string &tid) const { return fs::path(dev) / L"vita-fs" / L"ux0" / L"addcont" / widen(tid); }
    fs::path usb_dlc(const std::string &tid) const { return fs::path(drv.vitox()) / L"dlc" / widen(tid); }
    fs::path dlc_from(const std::string &tid) const { return usb_target ? console_dlc(tid) : usb_dlc(tid); }
    fs::path dlc_to(const std::string &tid) const { return usb_target ? usb_dlc(tid) : console_dlc(tid); }
    fs::path game_to(const std::string &tid) const {
        return usb_target ? fs::path(drv.vitox()) / L"games" / widen(tid) : fs::path(dev) / L"app-staging" / widen(tid);
    }
    // 0.6: an encrypted game does not start without its license, so the license goes where the game goes
    fs::path console_license(const std::string &tid) const { return fs::path(dev) / L"vita-fs" / L"ux0" / L"license" / widen(tid); }
    fs::path usb_license(const std::string &tid) const { return fs::path(drv.vitox()) / L"license" / widen(tid); }
    fs::path work() const { return usb_target ? fs::path(drv.vitox()) / L".work" : fs::path(dev) / L".vitox-install"; }

    void join() {
        if (worker.joinable())
            worker.join();
    }
    template <typename F>
    void run(F f) {
        join();
        running = true;
        worker = std::thread([this, f] {
            try {
                f();
            } catch (std::exception const &e) { // (no other user of the state is left behind: every step cleans up by error code)
                log_line(Log::Lifecycle, "storage: move worker failed: %s", e.what());
                std::lock_guard<std::mutex> lock(m);
                s.phase = MovePhase::Done;
                ++s.version;
            }
            running = false;
        });
    }

    void measure() {
        for (size_t i = 0;; ++i) {
            std::wstring from;
            std::string tid;
            {
                std::lock_guard<std::mutex> lock(m);
                if (i >= s.items.size() || stop)
                    break;
                from = s.items[i].from, tid = s.items[i].title_id;
            }
            const uint64_t b = install::dir_size(from) + install::dir_size(dlc_from(tid).wstring());
            std::lock_guard<std::mutex> lock(m);
            s.items[i].bytes = b;
            ++s.version;
        }
        std::lock_guard<std::mutex> lock(m);
        s.phase = MovePhase::Ready;
        ++s.version;
    }

    // one file: copy with a checksum, then read it back from the drive itself (not from Windows' cache) and compare
    std::wstring copy_file(const fs::path &src, const fs::path &dst, void *buf, DWORD block) {
        CREATEFILE2_EXTENDED_PARAMETERS seq{ sizeof(seq) }, raw{ sizeof(raw) };
        seq.dwFileAttributes = raw.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
        seq.dwFileFlags = FILE_FLAG_SEQUENTIAL_SCAN;
        raw.dwFileFlags = FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN;
        const std::wstring name = src.filename().wstring();
        const HANDLE in = CreateFile2(src.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &seq);
        if (in == INVALID_HANDLE_VALUE)
            return L"could not read " + name + L" (" + widen(win32_err(GetLastError())) + L")";
        const HANDLE out = CreateFile2(dst.c_str(), GENERIC_WRITE, 0, CREATE_ALWAYS, &seq);
        if (out == INVALID_HANDLE_VALUE) {
            const DWORD e = GetLastError();
            CloseHandle(in);
            return L"could not create " + name + L" (" + widen(win32_err(e)) + L")";
        }
        std::wstring err;
        mz_ulong crc = MZ_CRC32_INIT;
        uint64_t size = 0;
        for (;;) {
            DWORD n = 0, w = 0;
            if (stop) {
                err = L"cancelled";
                break;
            }
            if (!ReadFile(in, buf, block, &n, nullptr)) {
                err = L"reading " + name + L" failed (" + widen(win32_err(GetLastError())) + L")";
                break;
            }
            if (!n)
                break;
            crc = mz_crc32(crc, static_cast<const unsigned char *>(buf), n);
            if (!WriteFile(out, buf, n, &w, nullptr) || w != n) {
                err = L"writing " + name + L" failed (" + widen(win32_err(GetLastError())) + L")";
                break;
            }
            size += n;
            done += n;
        }
        if (err.empty() && !FlushFileBuffers(out))
            err = L"writing " + name + L" failed (" + widen(win32_err(GetLastError())) + L")";
        CloseHandle(in);
        if (!CloseHandle(out) && err.empty())
            err = L"writing " + name + L" failed";
        if (!err.empty())
            return err;
        HANDLE chk = CreateFile2(dst.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &raw);
        if (chk == INVALID_HANDLE_VALUE)
            chk = CreateFile2(dst.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &seq);
        if (chk == INVALID_HANDLE_VALUE)
            return L"could not check " + name + L" (" + widen(win32_err(GetLastError())) + L")";
        mz_ulong crc2 = MZ_CRC32_INIT;
        uint64_t size2 = 0;
        while (size2 < size) {
            DWORD n = 0;
            if (stop) {
                err = L"cancelled";
                break;
            }
            if (!ReadFile(chk, buf, block, &n, nullptr)) {
                err = L"checking " + name + L" failed (" + widen(win32_err(GetLastError())) + L")";
                break;
            }
            if (!n)
                break;
            crc2 = mz_crc32(crc2, static_cast<const unsigned char *>(buf), n);
            size2 += n;
            done += n;
        }
        CloseHandle(chk);
        if (err.empty() && (size2 != size || crc2 != crc)) {
            log_line(Log::Lifecycle, "storage: '%s' came back different: %llu of %llu B, crc %08lX, written %08lX", narrow(name).c_str(), size2, size,
                static_cast<unsigned long>(crc2), static_cast<unsigned long>(crc));
            err = usb_target ? L"this USB drive may be faulty (" + name + L" was not stored correctly)" : name + L" was not stored correctly on the Xbox";
        }
        return err;
    }

    std::wstring copy_tree(const fs::path &from, const fs::path &to, void *buf, DWORD block) {
        std::error_code ec;
        fs::create_directories(to, ec);
        if (ec)
            return L"could not create a folder (" + widen(ec.message()) + L")";
        for (auto it = fs::recursive_directory_iterator(from, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (stop)
                return L"cancelled";
            std::error_code e2;
            const fs::path rel = it->path().lexically_relative(from);
            if (it->is_directory(e2)) {
                fs::create_directories(to / rel, e2);
                if (e2)
                    return L"could not create a folder (" + widen(e2.message()) + L")";
                continue;
            }
            if (e2 || !it->is_regular_file(e2) || e2)
                return L"could not read " + rel.wstring();
            {
                std::lock_guard<std::mutex> lock(m);
                s.current = rel.wstring();
                ++s.version;
            }
            if (std::wstring err = copy_file(it->path(), to / rel, buf, block); !err.empty())
                return err;
        }
        return ec ? L"could not read the game's folder (" + widen(ec.message()) + L")" : L"";
    }

    // empty = moved; `note` = moved, but something of the original could not be deleted
    std::wstring move_one(const MoveItem &it, void *buf, DWORD block, std::wstring &note) {
        if (!plain_id(it.title_id) || fs::path(it.from).filename() != widen(it.title_id))
            return L"its folder does not have the game's ID";
        const fs::path from = it.from, dfrom = dlc_from(it.title_id), to = game_to(it.title_id), dto = dlc_to(it.title_id);
        const fs::path w = work(), wg = w / L"game", wd = w / L"dlc", old = w / L"old";
        std::error_code ec;
        fs::remove_all(w, ec);
        const bool dlc = on_disk(dfrom);
        std::wstring err = copy_tree(from, wg, buf, block);
        if (err.empty() && dlc)
            err = copy_tree(dfrom, wd, buf, block);
        if (err.empty() && !on_disk(wg / L"eboot.bin"))
            err = L"the copy is incomplete";
        const fs::path lfrom = usb_target ? console_license(it.title_id) : usb_license(it.title_id);
        if (err.empty() && on_disk(lfrom)) {
            err = copy_tree(lfrom, usb_target ? usb_license(it.title_id) : console_license(it.title_id), buf, block);
            log_line(Log::Lifecycle, "storage: %s license: %s", it.title_id.c_str(), err.empty() ? "copied" : narrow(err).c_str());
        }
        // everything is on the target and checked: into place
        if (err.empty()) {
            fs::create_directories(to.parent_path(), ec);
            ec.clear();
            const bool had = on_disk(to); // an older copy left there
            if (had)
                fs::rename(to, old, ec);
            if (!ec)
                fs::rename(wg, to, ec);
            if (ec) {
                err = L"the game could not be put in place (" + widen(ec.message()) + L")";
                std::error_code e2;
                if (had && !on_disk(to))
                    fs::rename(old, to, e2);
            }
        }
        if (err.empty() && dlc) {
            std::error_code e2;
            fs::create_directories(dto, e2);
            for (auto d = fs::directory_iterator(wd, e2); !e2 && d != fs::directory_iterator(); d.increment(e2)) {
                std::error_code e3;
                const fs::path dst = dto / d->path().filename();
                fs::remove_all(dst, e3); // the same DLC already there: replaced
                e3.clear();
                fs::rename(d->path(), dst, e3);
                if (e3)
                    e2 = e3;
                if (e2)
                    break;
            }
            if (e2) { // the game itself is complete on the target; its DLC stays where it was
                note = L"Moved, but its DLC stayed where it was (" + widen(e2.message()) + L")";
                log_line(Log::Lifecycle, "storage: %s DLC: %s", it.title_id.c_str(), e2.message().c_str());
            }
        }
        std::error_code e4;
        fs::remove_all(w, e4);
        if (!err.empty())
            return err;
        // the original (and the launcher's own linked copy of it in ux0:app, which would keep the space in use)
        std::vector<fs::path> gone{ from };
        if (dlc && note.empty())
            gone.push_back(dfrom);
        if (usb_target)
            gone.push_back(fs::path(dev) / L"vita-fs" / L"ux0" / L"app" / widen(it.title_id));
        else
            gone.push_back(lfrom);
        // renamed away in one step first: a deletion that stops halfway must never leave a damaged copy where the library
        // looks. When that is not possible (a file is open) the original simply stays complete.
        const fs::path trash = usb_target ? fs::path(dev) / L".vitox-install" / L"moved" : fs::path(drv.vitox()) / L".work" / L"moved";
        std::error_code e5;
        fs::remove_all(trash, e5);
        fs::create_directories(trash, e5);
        int n = 0;
        for (const fs::path &p : gone) {
            if (!on_disk(p))
                continue;
            for (int t = 0; t < 4; ++t) { // something may still have a file open for a moment
                e5.clear();
                fs::rename(p, trash / std::to_wstring(n), e5);
                if (!e5)
                    break;
                Sleep(300);
            }
            ++n;
            if (e5) {
                log_line(Log::Lifecycle, "storage: %s: could not remove '%s': %s", it.title_id.c_str(), narrow(p.wstring()).c_str(), e5.message().c_str());
                if (note.empty())
                    note = L"Copied, but the old copy is in use and was not deleted";
            }
        }
        fs::remove_all(trash.parent_path(), e5); // (what is left is removed the next time the installer opens)
        return {};
    }

    void move_all() {
        std::vector<MoveItem> items;
        {
            std::lock_guard<std::mutex> lock(m);
            items = s.items;
            s.phase = MovePhase::Moving;
            s.total_bytes = 0;
            for (const MoveItem &i : items)
                if (i.selected)
                    s.total_bytes += i.bytes * 2;
            ++s.version;
        }
        constexpr DWORD k_block = 4u << 20;
        void *buf = VirtualAlloc(nullptr, k_block, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); // page aligned for unbuffered reads
        uint64_t base = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            if (!items[i].selected)
                continue;
            {
                std::lock_guard<std::mutex> lock(m);
                s.active = static_cast<int>(i);
                ++s.version;
            }
            const auto t0 = GetTickCount64();
            std::wstring note;
            uint64_t avail = 0;
            const std::wstring err = !buf ? L"not enough memory"
                : stop                   ? L"cancelled"
                : free_space(work().wstring(), avail) && avail < items[i].bytes + (64ull << 20)
                ? L"not enough free space (" + install::format_bytes(items[i].bytes) + L" needed, " + install::format_bytes(avail) + L" free)"
                : move_one(items[i], buf, k_block, note);
            log_line(Log::Lifecycle, "storage: move %s to %s: %s (%llu B in %llu ms)%s%s", items[i].title_id.c_str(), usb_target ? "USB" : "console",
                err.empty() ? "OK" : "FAILED", static_cast<unsigned long long>(items[i].bytes), static_cast<unsigned long long>(GetTickCount64() - t0),
                err.empty() && note.empty() ? "" : " | ", narrow(err.empty() ? note : err).c_str());
            base += items[i].bytes * 2;
            done = base;
            std::lock_guard<std::mutex> lock(m);
            MoveItem &x = s.items[i];
            x.done = true;
            x.ok = err.empty();
            x.result = !err.empty() ? (err == L"cancelled" ? L"Not moved (cancelled)" : L"Not moved: " + err) : note.empty() ? L"Moved" : note;
            ++(x.ok ? s.moved : s.failed);
            ++s.version;
        }
        if (buf)
            VirtualFree(buf, 0, MEM_RELEASE);
        std::lock_guard<std::mutex> lock(m);
        s.active = -1;
        s.current.clear();
        s.cancelled = stop;
        s.cancelling = false;
        s.phase = MovePhase::Done;
        ++s.version;
    }
};

Mover::Mover(std::wstring dev_root, bool to_usb, Drive drive, std::vector<MoveItem> items) : impl_(std::make_unique<Impl>()) {
    impl_->dev = std::move(dev_root);
    impl_->usb_target = to_usb;
    impl_->drv = std::move(drive);
    impl_->s.items = std::move(items);
    impl_->s.version = 1;
    impl_->run([p = impl_.get()] { p->measure(); });
}
Mover::~Mover() {
    impl_->stop = true;
    impl_->join();
}
void Mover::toggle(size_t i) {
    std::lock_guard<std::mutex> lock(impl_->m);
    if (impl_->s.phase <= MovePhase::Ready && i < impl_->s.items.size()) {
        impl_->s.items[i].selected = !impl_->s.items[i].selected;
        ++impl_->s.version;
    }
}
void Mover::start() {
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        if (impl_->s.phase != MovePhase::Ready)
            return;
        impl_->s.phase = MovePhase::Moving;
        ++impl_->s.version;
    }
    impl_->run([p = impl_.get()] { p->move_all(); });
}
void Mover::cancel() {
    std::lock_guard<std::mutex> lock(impl_->m);
    if (impl_->s.phase != MovePhase::Moving)
        return;
    impl_->stop = true;
    impl_->s.cancelling = true;
    ++impl_->s.version;
}
bool Mover::busy() const {
    std::lock_guard<std::mutex> lock(impl_->m);
    return impl_->s.phase == MovePhase::Moving;
}
bool Mover::poll(uint64_t have, MoveSnapshot &out) {
    std::lock_guard<std::mutex> lock(impl_->m);
    if (impl_->s.version == have && impl_->s.phase != MovePhase::Moving)
        return false;
    out = impl_->s;
    out.done_bytes = impl_->done;
    return true;
}
bool Mover::to_usb() const { return impl_->usb_target; }
const Drive &Mover::drive() const { return impl_->drv; }

} // namespace vitox::storage
