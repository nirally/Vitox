// Vitox 0.0.33.0: first-run firmware setup - see firmware_setup.h.
#include "firmware_setup.h"
#include "common.h"
#include <vitox_firmware_stage.h>
#include <bcrypt.h>
#include <fileapifromapp.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.FileProperties.h>
#include <winrt/Windows.Storage.Search.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Web.Http.Filters.h>
#include <winrt/Windows.Web.Http.Headers.h>
#include <winrt/Windows.Web.Http.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>
#include <vector>

namespace vitox::firmware {
namespace fs = std::filesystem;

namespace {
const PackageInfo kPkgs[kPackages] = {
    { L"PS Vita System Software", L"PSVUPDAT.PUP", L"Firmware 3.74 (PSVUPDAT.PUP) from the official PlayStation website",
        "6EF6DC8DA6DB026F28647713E473486D770087A605C52A8D751BFCA7478386CF", nullptr,
        L"http://dus01.psv.update.playstation.net/update/psv/image/2022_0209/rel_f2c7b12fe85496ec88a0391b514d6e3b/PSVUPDAT.PUP", 133834240 },
    { L"Pre-installed Firmware Package", L"PREINST.PUP", L"Firmware 3.74 pre-installed apps package (pd0)",
        "339D1439EB329CFBD1A936F0A1563458E0555EF52975486B2844E24B6049E33E", nullptr,
        L"http://dus01.psp2.update.playstation.net/update/psp2/image/2022_0209/pre_efd1ef6c1cc2fe92e72e9e783e421237/PSP2UPDAT.PUP?dest=us", 128798720 },
    { L"System Font Package", L"FONTPKG.PUP", L"Firmware font package (sa0) - the system fonts games use for text",
        "F372D306A7F2711125BEA29AA75CBCB1EB19724E9648478FBA07B8D655B37344",
        "C3C03FC7363DD573D90E5157629BF11551F434B283CC898D9FFC71DD716B791C", // 0.0.33.1: Sony's 2022 font package (the download)
        L"http://dus01.psp2.update.playstation.net/update/psp2/image/2022_0209/sd_59dcf059d3328fb67be7e51f8aa33418/PSP2UPDAT.PUP?dest=us", 56778752 },
};

std::wstring hex(const uint8_t *d, size_t n) {
    static const wchar_t *k = L"0123456789ABCDEF";
    std::wstring s;
    for (size_t i = 0; i < n; ++i)
        s += k[d[i] >> 4], s += k[d[i] & 15];
    return s;
}

bool sha_matches(int i, const std::wstring &sha) {
    return !sha.empty() && (sha == widen(kPkgs[i].sha256) || (kPkgs[i].sha256_alt && sha == widen(kPkgs[i].sha256_alt)));
}

void fw_log(const char *line) { log_line(Log::Lifecycle, "firmware: %s", line); }
void fw_mem(const char *) {}
} // namespace

const PackageInfo &package(int i) { return kPkgs[i]; }

std::wstring root(const std::wstring &dev_root) {
    static const bool test = [] {
        try {
            return std::wstring(winrt::Windows::ApplicationModel::Package::Current().Id().Name()) == L"Vitox.FirmwareTest";
        } catch (...) {
            return false;
        }
    }();
    return test ? dev_root + L"\\fwtest" : dev_root;
}

bool installed(const std::wstring &dev_root) {
    std::error_code ec;
    return fs::exists(fs::path(root(dev_root)) / L"firmware-staging" / L"stage-complete.txt", ec);
}

struct Setup::Impl {
    std::wstring dev, fw;
    std::mutex m;
    Snapshot s;
    std::thread worker;
    std::atomic<bool> stop{ false };
    std::atomic<bool> cancelled{ false }; // a download the user stopped

    void set(Phase p, const std::wstring &msg) {
        std::lock_guard<std::mutex> lock(m);
        s.phase = p;
        s.message = msg;
        ++s.version;
    }
    fs::path input() const { return fs::path(fw) / L"firmware-staging" / L"input"; }

    // copies src to dst while hashing it; returns the SHA-256 (empty on a read/write error)
    std::wstring copy_hash(const std::wstring &src, const fs::path &dst) {
        HANDLE in = CreateFileFromAppW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (in == INVALID_HANDLE_VALUE)
            return L"";
        HANDLE out = CreateFileFromAppW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE) {
            CloseHandle(in);
            return L"";
        }
        BCRYPT_HASH_HANDLE h = nullptr;
        BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0);
        std::vector<uint8_t> buf(4 << 20);
        bool ok = h != nullptr;
        DWORD got = 0;
        while (ok && !stop && ReadFile(in, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr) && got) {
            DWORD put = 0;
            ok = WriteFile(out, buf.data(), got, &put, nullptr) && put == got && BCryptHashData(h, buf.data(), got, 0) == 0;
            std::lock_guard<std::mutex> lock(m);
            s.done_bytes += got;
            ++s.version;
        }
        uint8_t dig[32] = {};
        ok = ok && !stop && BCryptFinishHash(h, dig, 32, 0) == 0;
        if (h)
            BCryptDestroyHash(h);
        CloseHandle(in);
        CloseHandle(out);
        return ok ? hex(dig, 32) : L"";
    }

    void run() {
        using namespace winrt::Windows::Storage;
        std::error_code ec;
        fs::create_directories(input(), ec);
        set(Phase::Scanning, L"Looking for .PUP files on the USB drives…");
        struct Found {
            std::wstring path, name;
            uint64_t size = 0;
        };
        std::vector<Found> pups;
        unsigned drives = 0;
        try {
            for (StorageFolder const &d : KnownFolders::RemovableDevices().GetFoldersAsync().get()) {
                ++drives;
                Search::QueryOptions opts(Search::CommonFileQuery::DefaultQuery, winrt::single_threaded_vector<winrt::hstring>({ L".pup" }));
                opts.FolderDepth(Search::FolderDepth::Deep);
                opts.IndexerOption(Search::IndexerOption::DoNotUseIndexer);
                for (auto const &f : d.CreateFileQueryWithOptions(opts).GetFilesAsync(0, 64).get()) {
                    Found x{ std::wstring(f.Path()), std::wstring(f.Name()) };
                    try {
                        x.size = f.GetBasicPropertiesAsync().get().Size();
                    } catch (...) {
                    }
                    pups.push_back(x);
                }
            }
        } catch (winrt::hresult_error const &e) {
            log_line(Log::Lifecycle, "firmware: USB scan failed 0x%08lX", static_cast<unsigned long>(e.code()));
        }
        log_line(Log::Lifecycle, "firmware: %u drive(s), %u .PUP file(s)", drives, static_cast<unsigned>(pups.size()));
        {
            std::lock_guard<std::mutex> lock(m);
            s.drives = drives;
            s.pups_seen = static_cast<unsigned>(pups.size());
            s.total_bytes = 0;
            for (const Found &f : pups)
                s.total_bytes += f.size;
        }
        if (pups.empty()) {
            set(Phase::Failed, drives == 0 ? L"No USB drive found. Connect a USB drive with the .PUP files, then press X to try again."
                                           : L"No .PUP files on the USB drive. Copy the three firmware files to it, then press X to try again.");
            return;
        }
        set(Phase::Copying, L"Checking and copying the firmware files…");
        for (const Found &f : pups) {
            if (stop)
                return;
            {
                std::lock_guard<std::mutex> lock(m);
                s.current = f.name;
                ++s.version;
            }
            const fs::path tmp = input() / L"incoming.tmp";
            const std::wstring sha = copy_hash(f.path, tmp);
            int match = -1;
            for (int i = 0; i < kPackages; ++i)
                if (sha_matches(i, sha))
                    match = i;
            log_line(Log::Lifecycle, "firmware: %s SHA-256 %s -> %s", narrow(f.name).c_str(), narrow(sha).c_str(),
                match >= 0 ? narrow(kPkgs[match].file).c_str() : "not a required package");
            if (match >= 0) {
                fs::rename(tmp, input() / kPkgs[match].file, ec);
                std::lock_guard<std::mutex> lock(m);
                s.have[match] = !ec;
                ++s.version;
            } else {
                fs::remove(tmp, ec);
            }
        }
        {
            std::lock_guard<std::mutex> lock(m);
            for (int i = 0; i < kPackages; ++i)
                if (!s.have[i]) {
                    s.phase = Phase::Failed;
                    s.message = L"Some firmware files are missing or are a different version (see the list). Add them to the USB drive, then press X to try again.";
                    ++s.version;
                    return;
                }
            s.current.clear();
        }
        install_staged();
    }

    // the three verified packages are in input(): Vita3K's real install_pup
    void install_staged() {
        std::error_code ec;
        set(Phase::Installing, L"Installing the firmware… this takes about a minute.");
        const VitoxCoreHost host{ &fw_log, &fw_mem };
        const VitoxFirmwareStageResult r = vitox_firmware_stage_run(&host, fw.c_str());
        const bool ok = r.requested && r.selftest && r.hashes && r.installed && r.partitions && r.libpgf && r.fonts && r.contained;
        log_line(Log::Lifecycle, "firmware: install %s (files=%u bytes=%llu)", ok ? "PASS" : "FAIL", r.files, static_cast<unsigned long long>(r.bytes));
        if (ok) {
            fs::remove_all(input(), ec); // the packages are installed; the copies are not needed
            set(Phase::Done, L"The firmware is installed. Vitox is ready.");
        } else {
            if (r.requested && r.selftest && !r.hashes) { // a stored package is damaged: get all of them again
                fs::remove_all(input(), ec);
                std::lock_guard<std::mutex> lock(m);
                for (bool &h : s.have)
                    h = false;
            }
            set(Phase::Failed, L"The firmware could not be installed. Please try again.");
        }
    }

    // ---------------------------------------------------------------- 0.5.0.64: download from Sony's update servers
    bool halted() const { return stop || cancelled; }

    // waits for a WinRT operation in short steps so that Cancel and closing the app work at once; false = halted,
    // timed out (hr 0x80072EE2) or failed
    template <typename Op>
    bool wait_op(Op const &op, unsigned timeout_s, winrt::hresult &hr) {
        using winrt::Windows::Foundation::AsyncStatus;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
        // (one completion handler per operation: C++/WinRT's own wait_for cannot be called repeatedly)
        const std::shared_ptr<void> ev(CreateEventW(nullptr, TRUE, FALSE, nullptr), [](HANDLE e) { if (e) CloseHandle(e); });
        op.Completed([ev](auto const &, AsyncStatus) { SetEvent(ev.get()); });
        while (WaitForSingleObject(ev.get(), 200) == WAIT_TIMEOUT) {
            if (halted() || std::chrono::steady_clock::now() > end) {
                op.Cancel();
                hr = static_cast<winrt::hresult>(halted() ? 0x800704C7 : 0x80072EE2);
                return false;
            }
        }
        if (op.Status() == AsyncStatus::Completed)
            return true;
        hr = op.ErrorCode();
        return false;
    }

    // downloads package i to dst, hashing it on the way; a dropped connection is resumed. Returns the SHA-256, or
    // empty with `why` set.
    std::wstring download(winrt::Windows::Web::Http::HttpClient const &client, int i, const fs::path &dst, std::wstring &why) {
        using namespace winrt::Windows::Web::Http;
        using namespace winrt::Windows::Storage::Streams;
        constexpr int k_attempts = 5; // in a row without any progress
        const PackageInfo &p = kPkgs[i];
        const HANDLE out = CreateFileFromAppW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE) {
            why = L"The console's storage could not be written.";
            return L"";
        }
        BCRYPT_HASH_HANDLE h = nullptr;
        bool hash_ok = BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0) == 0;
        uint64_t got = 0;
        bool fatal = false;
        const auto report = [&](uint64_t n) {
            std::lock_guard<std::mutex> lock(m);
            s.done_bytes = s.done_bytes - s.got[i] + n;
            s.got[i] = n;
            ++s.version;
        };
        for (int attempt = 0; hash_ok && !fatal && got < p.size && attempt < k_attempts && !halted(); ++attempt) {
            for (int w = 0; attempt && w < attempt * 10 && !halted(); ++w) // 1 s, 2 s, ... before trying again
                Sleep(100);
            if (halted())
                break;
            const uint64_t from = got;
            winrt::hresult hr{ 0 };
            int status = 0;
            try {
                HttpRequestMessage req(HttpMethod::Get(), winrt::Windows::Foundation::Uri(p.url));
                if (got)
                    req.Headers().TryAppendWithoutValidation(L"Range", winrt::hstring(L"bytes=" + std::to_wstring(got) + L"-"));
                auto send = client.SendRequestAsync(req, HttpCompletionOption::ResponseHeadersRead);
                if (wait_op(send, 30, hr)) {
                    const HttpResponseMessage resp = send.GetResults();
                    status = static_cast<int>(resp.StatusCode());
                    if (got && status == 200) { // the server ignored the range: from the start again
                        got = 0;
                        BCryptDestroyHash(h);
                        h = nullptr;
                        hash_ok = BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0) == 0;
                        SetFilePointer(out, 0, nullptr, FILE_BEGIN);
                        SetEndOfFile(out);
                        report(0);
                    }
                    if (hash_ok && (status == 200 || status == 206)) {
                        auto open = resp.Content().ReadAsInputStreamAsync();
                        if (wait_op(open, 30, hr)) {
                            const IInputStream in = open.GetResults();
                            while (got < p.size && !halted()) {
                                auto rd = in.ReadAsync(Buffer(1 << 20), 1 << 20, InputStreamOptions::Partial);
                                if (!wait_op(rd, 30, hr))
                                    break;
                                const IBuffer b = rd.GetResults();
                                const uint32_t n = b.Length();
                                if (!n)
                                    break; // the connection closed early: resumed by the next attempt
                                DWORD put = 0;
                                if (got + n > p.size) {
                                    fatal = true;
                                    why = L"Sony's server sent a different file than expected.";
                                    break;
                                }
                                if (!WriteFile(out, b.data(), n, &put, nullptr) || put != n || BCryptHashData(h, b.data(), n, 0) != 0) {
                                    fatal = true;
                                    why = L"The console's storage could not be written. Check the free space.";
                                    break;
                                }
                                got += n;
                                report(got);
                            }
                            in.Close();
                        }
                    }
                }
            } catch (winrt::hresult_error const &e) {
                hr = e.code();
            }
            if (got < p.size)
                log_line(Log::Lifecycle, "firmware: download %s attempt %d stopped at %llu of %llu B (http %d, hr 0x%08lX)", narrow(p.file).c_str(), attempt + 1,
                    static_cast<unsigned long long>(got), static_cast<unsigned long long>(p.size), status, static_cast<unsigned long>(hr));
            if (why.empty() || !fatal)
                why = status >= 400 ? L"Sony's server refused the download (HTTP " + std::to_wstring(status) + L")."
                                    : std::wstring(L"The download stopped. Check the console's internet connection.");
            if (got > from)
                attempt = 0; // progress was made: a long download may be interrupted more than k_attempts times
        }
        uint8_t dig[32] = {};
        const bool ok = hash_ok && !fatal && !halted() && got == p.size && BCryptFinishHash(h, dig, 32, 0) == 0;
        if (h)
            BCryptDestroyHash(h);
        CloseHandle(out);
        return ok ? hex(dig, 32) : L"";
    }

    void run_download() {
        using namespace winrt::Windows::Web::Http;
        std::error_code ec;
        fs::create_directories(input(), ec);
        uint64_t need = 0;
        {
            std::lock_guard<std::mutex> lock(m);
            s.done_bytes = s.total_bytes = 0;
            s.bytes_per_s = 0;
            for (int i = 0; i < kPackages; ++i) {
                s.got[i] = 0;
                if (!s.have[i])
                    need += kPkgs[i].size;
            }
            s.total_bytes = need;
        }
        // the download, plus what the firmware takes once it is unpacked
        constexpr uint64_t k_unpacked = 700ull << 20;
        ULARGE_INTEGER avail{}, total{}, free_all{};
        if (GetDiskFreeSpaceExW(input().c_str(), &avail, &total, &free_all) && avail.QuadPart < need + k_unpacked) {
            log_line(Log::Lifecycle, "firmware: download refused, %llu MiB free", avail.QuadPart >> 20);
            set(Phase::Failed, L"Not enough free space on the console: about 1 GB is needed. Free some space, then try again.");
            return;
        }
        set(Phase::Downloading, L"Downloading from Sony's update server…");
        const auto t0 = std::chrono::steady_clock::now();
        std::atomic<bool> finished{ false };
        std::thread meter([&] { // the speed shown: the average of the last 3 s
            uint64_t hist[7] = {};
            for (unsigned n = 0; !finished; ++n) {
                {
                    std::lock_guard<std::mutex> lock(m);
                    std::rotate(hist, hist + 1, hist + 7);
                    hist[6] = s.done_bytes;
                    const unsigned span = (std::min)(n, 6u);
                    s.bytes_per_s = span && hist[6] >= hist[6 - span] ? static_cast<double>(hist[6] - hist[6 - span]) / (span * 0.5) : 0;
                    ++s.version;
                }
                for (int i = 0; i < 10 && !finished; ++i)
                    Sleep(50);
            }
        });
        std::wstring why;
        bool all = true;
        try {
            Filters::HttpBaseProtocolFilter filter;
            filter.CacheControl().ReadBehavior(Filters::HttpCacheReadBehavior::NoCache); // no second copy in the app's web cache
            filter.CacheControl().WriteBehavior(Filters::HttpCacheWriteBehavior::NoCache);
            filter.AllowUI(false);
            const HttpClient client(filter);
            for (int i = 0; i < kPackages && all; ++i) {
                {
                    std::lock_guard<std::mutex> lock(m);
                    if (s.have[i])
                        continue;
                    s.active = i;
                    ++s.version;
                }
                const fs::path tmp = input() / L"incoming.tmp";
                why.clear();
                const std::wstring sha = download(client, i, tmp, why);
                bool ok = sha_matches(i, sha);
                if (!sha.empty()) {
                    log_line(Log::Lifecycle, "firmware: downloaded %s SHA-256 %s -> %s", narrow(kPkgs[i].file).c_str(), narrow(sha).c_str(), ok ? "MATCH" : "MISMATCH");
                    if (!ok)
                        why = L"A downloaded file was damaged and was not used.";
                }
                if (ok) {
                    fs::rename(tmp, input() / kPkgs[i].file, ec);
                    ok = !ec;
                    if (!ok)
                        why = L"The console's storage could not be written.";
                }
                if (!ok)
                    fs::remove(tmp, ec);
                std::lock_guard<std::mutex> lock(m);
                s.have[i] = ok;
                all = ok;
                ++s.version;
            }
        } catch (winrt::hresult_error const &e) {
            all = false;
            why = L"The download could not be started.";
            log_line(Log::Lifecycle, "firmware: download failed 0x%08lX", static_cast<unsigned long>(e.code()));
        }
        finished = true;
        meter.join();
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        log_line(Log::Lifecycle, "firmware: download %s in %.1f s", all ? "PASS" : cancelled ? "cancelled" : "FAIL", secs);
        {
            std::lock_guard<std::mutex> lock(m);
            s.active = -1;
            s.cancelling = false;
            ++s.version;
        }
        if (stop)
            return;
        if (all)
            install_staged();
        else
            set(Phase::Failed, cancelled ? std::wstring(L"Download cancelled. Files marked READY are kept.") : why + L" Files marked READY are kept; try again, or use a USB drive.");
    }

    void begin(bool from_sony) {
        if (worker.joinable()) {
            {
                std::lock_guard<std::mutex> lock(m);
                if (s.phase != Phase::Failed && s.phase != Phase::Done)
                    return;
            }
            worker.join();
        }
        cancelled = false;
        {
            std::lock_guard<std::mutex> lock(m);
            s.phase = from_sony ? Phase::Downloading : Phase::Scanning; // busy from now on: a second press does nothing
            s.done_bytes = s.total_bytes = 0;
            s.message.clear();
            s.current.clear();
            s.cancelling = false;
            ++s.version;
        }
        worker = std::thread([this, from_sony] {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            try {
                from_sony ? run_download() : run();
            } catch (winrt::hresult_error const &e) {
                log_line(Log::Lifecycle, "firmware: worker failed 0x%08lX", static_cast<unsigned long>(e.code()));
                set(Phase::Failed, L"Something went wrong. Please try again.");
            } catch (std::exception const &e) {
                log_line(Log::Lifecycle, "firmware: worker failed: %s", e.what());
                set(Phase::Failed, L"Something went wrong. Please try again.");
            }
            winrt::uninit_apartment();
        });
    }
};

Setup::Setup(std::wstring dev_root) : impl_(std::make_unique<Impl>()) {
    impl_->dev = dev_root;
    impl_->fw = root(dev_root);
    std::error_code ec;
    for (int i = 0; i < kPackages; ++i)
        impl_->s.have[i] = installed(dev_root) || fs::exists(impl_->input() / kPkgs[i].file, ec);
}

Setup::~Setup() {
    impl_->stop = true;
    if (impl_->worker.joinable())
        impl_->worker.join();
}

void Setup::start() { impl_->begin(false); }
void Setup::start_download() { impl_->begin(true); }
void Setup::cancel() {
    std::lock_guard<std::mutex> lock(impl_->m);
    if (impl_->s.phase != Phase::Downloading)
        return;
    impl_->cancelled = true;
    impl_->s.cancelling = true;
    ++impl_->s.version;
}

bool Setup::poll(uint64_t have, Snapshot &out) {
    std::lock_guard<std::mutex> lock(impl_->m);
    if (impl_->s.version == have && have != 0)
        return false;
    out = impl_->s;
    return true;
}

} // namespace vitox::firmware
