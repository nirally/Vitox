// Vitox 0.5.0.70: files on a USB drive for the whole program - see usb_fs.h.
#pragma warning(disable : 4996) // the C runtime functions named here are the ones the program itself uses
#include "usb_fs.h"

#include "common.h"

#include <fcntl.h>
#include <fileapifromapp.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#include <unknwn.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <thread>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>

// (windowsstoragecom.h does not compile for the app partition)
struct __declspec(uuid("df19938f-5462-48a0-be65-d2a3271a08d6")) __declspec(novtable) IVitoxFolderHandles : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Create(LPCWSTR name, DWORD creation, DWORD access, DWORD sharing, DWORD options, IUnknown *oplock, HANDLE *out) = 0;
};
struct __declspec(uuid("5ca296b2-2c25-4d22-b785-b885c8201e6a")) __declspec(novtable) IVitoxItemHandle : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Create(DWORD access, DWORD sharing, DWORD options, IUnknown *oplock, HANDLE *out) = 0;
};

namespace vitox::usbfs {
namespace {

// ================================================================ the connected drives
std::shared_mutex g_dm;
std::vector<Entry> g_drives;
std::atomic<uint32_t> g_mask{ 0 }; // bit per drive letter: other paths cost one comparison

// "E:\a/b\.\c" -> letter E, "a\b\c". false = not on a registered USB drive.
bool usb_path(const wchar_t *p, std::shared_ptr<Backend> &be, std::wstring &rel, wchar_t *letter = nullptr) {
    const uint32_t mask = g_mask.load(std::memory_order_acquire);
    if (!mask || !p)
        return false;
    if (wcsncmp(p, L"\\\\?\\", 4) == 0)
        p += 4;
    const wchar_t c = p[0] >= L'a' && p[0] <= L'z' ? static_cast<wchar_t>(p[0] - 32) : p[0];
    if (c < L'A' || c > L'Z' || p[1] != L':' || !(mask & (1u << (c - L'A'))) || (p[2] && p[2] != L'\\' && p[2] != L'/'))
        return false;
    rel.clear();
    std::vector<size_t> starts; // of the components in rel, for ".."
    for (const wchar_t *s = p + 2; *s;) {
        while (*s == L'\\' || *s == L'/')
            ++s;
        const wchar_t *e = s;
        while (*e && *e != L'\\' && *e != L'/')
            ++e;
        const size_t n = static_cast<size_t>(e - s);
        if (n == 2 && s[0] == L'.' && s[1] == L'.') {
            if (!starts.empty()) {
                rel.resize(starts.back());
                starts.pop_back();
            }
        } else if (n && !(n == 1 && s[0] == L'.')) {
            starts.push_back(rel.size());
            if (!rel.empty())
                rel += L'\\';
            rel.append(s, n);
        }
        s = e;
    }
    std::shared_lock lock(g_dm);
    for (const Entry &d : g_drives)
        if (d.letter == c) {
            be = d.backend;
            if (letter)
                *letter = c;
            return true;
        }
    return false;
}

std::wstring from_char(const char *p) { // the CRT's char functions: UTF-8 when it is, else the system code page
    if (!p)
        return {};
    for (const auto [cp, fl] : { std::pair<UINT, DWORD>{ CP_UTF8, MB_ERR_INVALID_CHARS }, { CP_ACP, 0 } }) {
        const int n = MultiByteToWideChar(cp, fl, p, -1, nullptr, 0);
        if (n > 0) {
            std::wstring w(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(cp, fl, p, -1, w.data(), n);
            w.pop_back();
            return w;
        }
    }
    return {};
}
// cheap test before converting a char path
bool maybe_usb(const char *p) {
    const uint32_t mask = g_mask.load(std::memory_order_acquire);
    if (!mask || !p)
        return false;
    if (strncmp(p, "\\\\?\\", 4) == 0)
        p += 4;
    const char c = static_cast<char>(p[0] & ~0x20);
    return c >= 'A' && c <= 'Z' && p[1] == ':' && (mask & (1u << (c - 'A')));
}

DWORD win32_of(HRESULT hr) {
    if (SUCCEEDED(hr))
        return ERROR_SUCCESS;
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32)
        return static_cast<DWORD>(HRESULT_CODE(hr));
    return hr == E_INVALIDARG ? ERROR_INVALID_NAME : ERROR_GEN_FAILURE;
}

// ================================================================ operations (they set the last error)
constexpr DWORD kOptions = FILE_FLAG_WRITE_THROUGH | FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING | FILE_FLAG_RANDOM_ACCESS | FILE_FLAG_SEQUENTIAL_SCAN
    | FILE_FLAG_DELETE_ON_CLOSE;

DWORD map_access(DWORD a) {
    DWORD r = a & 0x0FFFFFFF;
    if (a & GENERIC_READ)
        r |= FILE_GENERIC_READ;
    if (a & GENERIC_WRITE)
        r |= FILE_GENERIC_WRITE;
    if (a & GENERIC_ALL)
        r |= FILE_GENERIC_READ | FILE_GENERIC_WRITE | DELETE;
    return r | SYNCHRONIZE | FILE_READ_ATTRIBUTES;
}

HANDLE open(Backend &be, const std::wstring &rel, DWORD access, DWORD share, DWORD disp, DWORD flags) {
    HANDLE h = INVALID_HANDLE_VALUE;
    access = map_access(access);
    HRESULT hr = HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
    if (!rel.empty())
        hr = be.file(rel, access, share, disp, flags & kOptions, &h);
    if (win32_of(hr) == ERROR_ACCESS_DENIED && (flags & FILE_FLAG_BACKUP_SEMANTICS) && (disp == OPEN_EXISTING || disp == OPEN_ALWAYS)) {
        if (const HRESULT h2 = be.folder(rel, access, &h); SUCCEEDED(h2))
            hr = h2;
    }
    if (FAILED(hr)) {
        SetLastError(win32_of(hr));
        return INVALID_HANDLE_VALUE;
    }
    SetLastError(ERROR_SUCCESS);
    return h;
}

bool info(Backend &be, const std::wstring &rel, BY_HANDLE_FILE_INFORMATION &bi) {
    const HANDLE h = open(be, rel, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    const BOOL ok = GetFileInformationByHandle(h, &bi);
    const DWORD e = GetLastError();
    CloseHandle(h);
    SetLastError(ok ? ERROR_SUCCESS : e);
    return ok;
}
bool is_folder(Backend &be, const std::wstring &rel) {
    BY_HANDLE_FILE_INFORMATION bi{};
    return info(be, rel, bi) && (bi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

BOOL remove_file(Backend &be, const std::wstring &rel) {
    const HANDLE h = open(be, rel, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING, 0);
    if (h == INVALID_HANDLE_VALUE)
        return FALSE;
    FILE_DISPOSITION_INFO di{ TRUE };
    const BOOL ok = SetFileInformationByHandle(h, FileDispositionInfo, &di, sizeof(di));
    const DWORD e = GetLastError();
    CloseHandle(h);
    SetLastError(ok ? ERROR_SUCCESS : e);
    return ok;
}

BOOL make_folder(Backend &be, const std::wstring &rel) {
    BY_HANDLE_FILE_INFORMATION bi{};
    if (rel.empty() || info(be, rel, bi)) {
        SetLastError(ERROR_ALREADY_EXISTS);
        return FALSE;
    }
    if (GetLastError() == ERROR_PATH_NOT_FOUND) // the parent is missing (a missing folder itself says FILE_NOT_FOUND)
        return FALSE;
    const HRESULT hr = be.make_folder(rel);
    SetLastError(win32_of(hr));
    return SUCCEEDED(hr);
}

// ---- listings: read at once, given out by FindNextFileW
struct Listing {
    std::vector<WIN32_FIND_DATAW> items;
    size_t next = 0;
};
std::mutex g_lm;
std::set<HANDLE> g_listings;

bool wild(const wchar_t *p, const wchar_t *s) {
    if (!*p)
        return !*s;
    if (*p == L'*')
        return wild(p + 1, s) || (*s && wild(p, s + 1));
    return *s && (*p == L'?' || towlower(*p) == towlower(*s)) && wild(p + 1, s + 1);
}

HANDLE find_first(Backend &be, const std::wstring &rel, WIN32_FIND_DATAW *out) {
    const size_t cut = rel.rfind(L'\\');
    const std::wstring dir = cut == std::wstring::npos ? L"" : rel.substr(0, cut), pat = cut == std::wstring::npos ? rel : rel.substr(cut + 1);
    BY_HANDLE_FILE_INFORMATION bi{};
    if (!info(be, dir, bi)) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND)
            SetLastError(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    if (!(bi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_DIRECTORY);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = INVALID_HANDLE_VALUE;
    if (const HRESULT hr = be.folder(dir, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &h); FAILED(hr)) {
        SetLastError(win32_of(hr));
        return INVALID_HANDLE_VALUE;
    }
    auto l = std::make_unique<Listing>();
    std::vector<uint64_t> buf(8192); // 64 KiB, 8-byte aligned
    DWORD err = ERROR_SUCCESS;
    for (bool first = true;; first = false) {
        if (!GetFileInformationByHandleEx(h, first ? FileFullDirectoryRestartInfo : FileFullDirectoryInfo, buf.data(), static_cast<DWORD>(buf.size() * 8))) {
            err = GetLastError();
            break;
        }
        for (auto *p = reinterpret_cast<const uint8_t *>(buf.data());;) {
            const auto *e = reinterpret_cast<const FILE_FULL_DIR_INFO *>(p);
            WIN32_FIND_DATAW d{};
            const size_t n = std::min<size_t>(e->FileNameLength / 2, MAX_PATH - 1);
            memcpy(d.cFileName, e->FileName, n * 2);
            d.dwFileAttributes = e->FileAttributes;
            const auto ft = [](const LARGE_INTEGER &t) { return FILETIME{ t.LowPart, static_cast<DWORD>(t.HighPart) }; };
            d.ftCreationTime = ft(e->CreationTime);
            d.ftLastAccessTime = ft(e->LastAccessTime);
            d.ftLastWriteTime = ft(e->LastWriteTime);
            d.nFileSizeHigh = static_cast<DWORD>(e->EndOfFile.HighPart);
            d.nFileSizeLow = e->EndOfFile.LowPart;
            if (pat == L"*" || pat == L"*.*" || wild(pat.c_str(), d.cFileName))
                l->items.push_back(d);
            if (!e->NextEntryOffset)
                break;
            p += e->NextEntryOffset;
        }
    }
    CloseHandle(h);
    if (err != ERROR_NO_MORE_FILES && err != ERROR_FILE_NOT_FOUND) {
        SetLastError(err);
        return INVALID_HANDLE_VALUE;
    }
    if (l->items.empty()) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    *out = l->items[0];
    l->next = 1;
    const HANDLE r = l.release();
    std::lock_guard lock(g_lm);
    g_listings.insert(r);
    SetLastError(ERROR_SUCCESS);
    return r;
}

BOOL move(Backend &be, const std::wstring &from, const std::wstring &to, bool replace) {
    BY_HANDLE_FILE_INFORMATION a{}, b{};
    if (!info(be, from, a))
        return FALSE;
    const bool same = _wcsicmp(from.c_str(), to.c_str()) == 0; // only the case changes
    if (!same && info(be, to, b)) {
        if (!replace || (b.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            SetLastError(replace ? ERROR_ACCESS_DENIED : ERROR_ALREADY_EXISTS);
            return FALSE;
        }
        if (!remove_file(be, to))
            return FALSE;
    }
    const HRESULT hr = be.move(from, to);
    SetLastError(win32_of(hr));
    return SUCCEEDED(hr);
}

// ================================================================ the replacements
#define VITOX_REAL(name) decltype(&::name) r_##name = &::name

VITOX_REAL(CreateFile2);
decltype(&::CreateFileFromAppW) r_CreateFileFromAppW = &::CreateFileFromAppW; // (the backend needs the original at any time)
VITOX_REAL(GetFileAttributesW);
VITOX_REAL(GetFileAttributesExW);
VITOX_REAL(FindFirstFileExW);
VITOX_REAL(FindFirstFileW);
VITOX_REAL(FindNextFileW);
VITOX_REAL(FindClose);
VITOX_REAL(CreateDirectoryW);
VITOX_REAL(DeleteFileW);
VITOX_REAL(MoveFileExW);
VITOX_REAL(CopyFile2);
VITOX_REAL(GetVolumeInformationW);
VITOX_REAL(GetDiskFreeSpaceExW);
VITOX_REAL(GetFinalPathNameByHandleW);
VITOX_REAL(_wfopen);
VITOX_REAL(_wfopen_s);
VITOX_REAL(fopen);
VITOX_REAL(fopen_s);
VITOX_REAL(_wsopen);
VITOX_REAL(_sopen);
VITOX_REAL(_wstat64);
VITOX_REAL(_wstat64i32);
VITOX_REAL(_stat64);
VITOX_REAL(_wmkdir);
VITOX_REAL(rename);
FILE *(__cdecl *r_fiopen_w)(const wchar_t *, int, int) = nullptr;
FILE *(__cdecl *r_fiopen_c)(const char *, int, int) = nullptr;

HANDLE WINAPI h_CreateFile2(LPCWSTR p, DWORD access, DWORD share, DWORD disp, LPCREATEFILE2_EXTENDED_PARAMETERS x) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_CreateFile2(p, access, share, disp, x);
    return open(*be, rel, access, share, disp, x ? x->dwFileFlags : 0);
}

// boost::filesystem opens with this one (compat/vitox_bfs_compat.cpp), the installer its archives
HANDLE WINAPI h_CreateFileFromAppW(LPCWSTR p, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE templ) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_CreateFileFromAppW(p, access, share, sa, disp, flags, templ);
    return open(*be, rel, access, share, disp, flags);
}

BOOL WINAPI h_GetFileAttributesExW(LPCWSTR p, GET_FILEEX_INFO_LEVELS level, LPVOID out) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_GetFileAttributesExW(p, level, out);
    BY_HANDLE_FILE_INFORMATION bi{};
    if (!info(*be, rel, bi))
        return FALSE;
    auto *d = static_cast<WIN32_FILE_ATTRIBUTE_DATA *>(out);
    d->dwFileAttributes = bi.dwFileAttributes;
    d->ftCreationTime = bi.ftCreationTime;
    d->ftLastAccessTime = bi.ftLastAccessTime;
    d->ftLastWriteTime = bi.ftLastWriteTime;
    d->nFileSizeHigh = bi.nFileSizeHigh;
    d->nFileSizeLow = bi.nFileSizeLow;
    return TRUE;
}
DWORD WINAPI h_GetFileAttributesW(LPCWSTR p) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_GetFileAttributesW(p);
    BY_HANDLE_FILE_INFORMATION bi{};
    return info(*be, rel, bi) ? bi.dwFileAttributes : INVALID_FILE_ATTRIBUTES;
}

HANDLE WINAPI h_FindFirstFileExW(LPCWSTR p, FINDEX_INFO_LEVELS level, LPVOID out, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_FindFirstFileExW(p, level, out, op, filter, flags);
    return find_first(*be, rel, static_cast<WIN32_FIND_DATAW *>(out));
}
HANDLE WINAPI h_FindFirstFileW(LPCWSTR p, LPWIN32_FIND_DATAW out) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_FindFirstFileW(p, out);
    return find_first(*be, rel, out);
}
bool ours(HANDLE h) {
    std::lock_guard lock(g_lm);
    return g_listings.count(h) != 0;
}
BOOL WINAPI h_FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW out) {
    if (!ours(h))
        return r_FindNextFileW(h, out);
    auto *l = static_cast<Listing *>(h);
    if (l->next >= l->items.size()) {
        SetLastError(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    *out = l->items[l->next++];
    return TRUE;
}
BOOL WINAPI h_FindClose(HANDLE h) {
    {
        std::lock_guard lock(g_lm);
        if (!g_listings.erase(h))
            return r_FindClose(h);
    }
    delete static_cast<Listing *>(h);
    return TRUE;
}

BOOL WINAPI h_CreateDirectoryW(LPCWSTR p, LPSECURITY_ATTRIBUTES sa) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    return usb_path(p, be, rel) ? make_folder(*be, rel) : r_CreateDirectoryW(p, sa);
}
BOOL WINAPI h_DeleteFileW(LPCWSTR p) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    return usb_path(p, be, rel) ? remove_file(*be, rel) : r_DeleteFileW(p);
}

HRESULT WINAPI h_CopyFile2(PCWSTR from, PCWSTR to, COPYFILE2_EXTENDED_PARAMETERS *x) {
    std::shared_ptr<Backend> a, b;
    std::wstring ra, rb;
    const bool ua = usb_path(from, a, ra), ub = usb_path(to, b, rb);
    if (!ua && !ub)
        return r_CopyFile2(from, to, x);
    CREATEFILE2_EXTENDED_PARAMETERS seq{ sizeof(seq) };
    seq.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
    seq.dwFileFlags = FILE_FLAG_SEQUENTIAL_SCAN;
    const HANDLE in = h_CreateFile2(from, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &seq);
    if (in == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());
    const bool fail_exists = x && (x->dwCopyFlags & COPY_FILE_FAIL_IF_EXISTS);
    const HANDLE out = h_CreateFile2(to, GENERIC_WRITE, 0, fail_exists ? CREATE_NEW : CREATE_ALWAYS, &seq);
    if (out == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        CloseHandle(in);
        return HRESULT_FROM_WIN32(e);
    }
    std::vector<char> buf(1u << 20);
    DWORD err = ERROR_SUCCESS;
    for (;;) {
        DWORD n = 0, w = 0;
        if (!ReadFile(in, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) {
            err = GetLastError();
            break;
        }
        if (!n)
            break;
        if (!WriteFile(out, buf.data(), n, &w, nullptr) || w != n) {
            err = GetLastError() ? GetLastError() : ERROR_WRITE_FAULT;
            break;
        }
    }
    CloseHandle(in);
    if (!CloseHandle(out) && !err)
        err = ERROR_WRITE_FAULT;
    if (err)
        h_DeleteFileW(to); // never half a file under the final name
    return HRESULT_FROM_WIN32(err);
}
BOOL WINAPI h_MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags) {
    std::shared_ptr<Backend> a, b;
    std::wstring ra, rb;
    const bool ua = usb_path(from, a, ra), ub = to && usb_path(to, b, rb);
    if (!ua && !ub)
        return r_MoveFileExW(from, to, flags);
    if (ua && ub && a == b)
        return move(*a, ra, rb, (flags & MOVEFILE_REPLACE_EXISTING) != 0);
    // between volumes: a file may be copied when the caller allows it, a folder may not (as Windows does)
    if (!(flags & MOVEFILE_COPY_ALLOWED) || (ua && is_folder(*a, ra)) || (!ua && (r_GetFileAttributesW(from) & FILE_ATTRIBUTE_DIRECTORY))) {
        SetLastError(ERROR_NOT_SAME_DEVICE);
        return FALSE;
    }
    COPYFILE2_EXTENDED_PARAMETERS x{ sizeof(x) };
    x.dwCopyFlags = (flags & MOVEFILE_REPLACE_EXISTING) ? 0 : COPY_FILE_FAIL_IF_EXISTS;
    if (const HRESULT hr = h_CopyFile2(from, to, &x); FAILED(hr)) {
        SetLastError(win32_of(hr));
        return FALSE;
    }
    return h_DeleteFileW(from);
}

BOOL WINAPI h_GetDiskFreeSpaceExW(LPCWSTR p, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER all) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_GetDiskFreeSpaceExW(p, avail, total, all);
    const HANDLE h = open(*be, L"", FILE_READ_ATTRIBUTES, 7, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    Volume v;
    const bool ok = h != INVALID_HANDLE_VALUE && volume(h, v);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    if (!ok)
        return FALSE;
    if (avail)
        avail->QuadPart = v.free_bytes;
    if (total)
        total->QuadPart = v.total_bytes;
    if (all)
        all->QuadPart = v.free_bytes;
    return TRUE;
}
BOOL WINAPI h_GetVolumeInformationW(LPCWSTR p, LPWSTR label, DWORD label_n, LPDWORD serial, LPDWORD comp, LPDWORD flags, LPWSTR fsn, DWORD fsn_n) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r_GetVolumeInformationW(p, label, label_n, serial, comp, flags, fsn, fsn_n);
    const HANDLE h = open(*be, L"", FILE_READ_ATTRIBUTES, 7, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    Volume v;
    const bool ok = h != INVALID_HANDLE_VALUE && volume(h, v);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    if (!ok)
        return FALSE;
    if (label && label_n)
        label[0] = 0;
    if (serial)
        *serial = v.serial;
    if (comp)
        *comp = 255;
    if (flags)
        *flags = 0;
    if (fsn && fsn_n)
        wcsncpy_s(fsn, fsn_n, v.file_system.c_str(), _TRUNCATE);
    return TRUE;
}
// std::filesystem::canonical: Windows cannot name a volume the app may not open; the handle itself knows its path
DWORD WINAPI h_GetFinalPathNameByHandleW(HANDLE h, LPWSTR out, DWORD n, DWORD flags) {
    const DWORD r = r_GetFinalPathNameByHandleW(h, out, n, flags);
    if (r || GetLastError() != ERROR_ACCESS_DENIED || !g_mask.load() || (flags & 7) != VOLUME_NAME_DOS)
        return r;
    BY_HANDLE_FILE_INFORMATION bi{};
    alignas(8) char b[sizeof(FILE_NAME_INFO) + 32768 * 2 / 8];
    if (!GetFileInformationByHandle(h, &bi) || !GetFileInformationByHandleEx(h, FileNameInfo, b, sizeof(b)))
        return 0;
    wchar_t letter = 0;
    {
        std::shared_lock lock(g_dm);
        for (const Entry &d : g_drives)
            if (d.serial == bi.dwVolumeSerialNumber)
                letter = d.letter;
    }
    if (!letter) {
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }
    const auto *ni = reinterpret_cast<const FILE_NAME_INFO *>(b);
    const std::wstring p = std::wstring(L"\\\\?\\") + letter + L":" + std::wstring(ni->FileName, ni->FileNameLength / 2);
    if (n <= p.size())
        return static_cast<DWORD>(p.size() + 1);
    wmemcpy(out, p.c_str(), p.size() + 1);
    return static_cast<DWORD>(p.size());
}

// ---- C runtime
errno_t errno_of(DWORD e) {
    switch (e) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_NAME:
    case ERROR_NOT_READY:
        return ENOENT;
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS:
        return EEXIST;
    case ERROR_DISK_FULL:
        return ENOSPC;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_WRITE_PROTECT:
        return EACCES;
    default:
        return EIO;
    }
}
int crt_open(Backend &be, const std::wstring &rel, int of, int sh) {
    const int rw = of & (_O_RDONLY | _O_WRONLY | _O_RDWR);
    const DWORD access = rw == _O_RDWR ? GENERIC_READ | GENERIC_WRITE : rw == _O_WRONLY ? GENERIC_WRITE : GENERIC_READ;
    const DWORD share = sh == _SH_DENYRW ? 0 : sh == _SH_DENYWR ? FILE_SHARE_READ : sh == _SH_DENYRD ? FILE_SHARE_WRITE : FILE_SHARE_READ | FILE_SHARE_WRITE;
    const DWORD disp = (of & _O_CREAT) ? ((of & _O_EXCL) ? CREATE_NEW : (of & _O_TRUNC) ? CREATE_ALWAYS : OPEN_ALWAYS)
        : (of & _O_TRUNC)              ? TRUNCATE_EXISTING
                                       : OPEN_EXISTING;
    const DWORD fl = ((of & _O_SEQUENTIAL) ? FILE_FLAG_SEQUENTIAL_SCAN : 0) | ((of & _O_RANDOM) ? FILE_FLAG_RANDOM_ACCESS : 0)
        | ((of & _O_TEMPORARY) ? FILE_FLAG_DELETE_ON_CLOSE : 0);
    const HANDLE h = open(be, rel, access | ((of & _O_TEMPORARY) ? DELETE : 0), share, disp, fl);
    if (h == INVALID_HANDLE_VALUE) {
        _doserrno = GetLastError();
        errno = errno_of(GetLastError());
        return -1;
    }
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h), of & (_O_APPEND | _O_RDONLY | _O_TEXT | _O_NOINHERIT | _O_WTEXT));
    if (fd < 0)
        CloseHandle(h);
    else if (of & _O_BINARY)
        _setmode(fd, _O_BINARY);
    return fd;
}
FILE *crt_fopen(Backend &be, const std::wstring &rel, const wchar_t *mode) {
    int of = _O_NOINHERIT;
    std::wstring m;
    bool plus = false, text = false, bin = false;
    for (const wchar_t *p = mode; p && *p && *p != L','; ++p) {
        if (*p == L'+')
            plus = true;
        else if (*p == L't')
            text = true;
        else if (*p == L'b')
            bin = true;
        else if (*p == L'x')
            of |= _O_EXCL;
        else if (*p == L'S')
            of |= _O_SEQUENTIAL;
        else if (*p == L'R')
            of |= _O_RANDOM;
        else if ((*p == L'r' || *p == L'w' || *p == L'a') && m.empty())
            m = *p;
    }
    if (m.empty()) {
        errno = EINVAL;
        return nullptr;
    }
    of |= plus ? _O_RDWR : m == L"r" ? _O_RDONLY : _O_WRONLY;
    of |= m == L"w" ? _O_CREAT | _O_TRUNC : m == L"a" ? _O_CREAT | _O_APPEND : 0;
    of |= bin ? _O_BINARY : _O_TEXT;
    const int fd = crt_open(be, rel, of, _SH_DENYNO);
    if (fd < 0)
        return nullptr;
    m += plus ? L"+" : L"";
    m += bin ? L"b" : text ? L"t" : L"";
    FILE *f = _wfdopen(fd, m.c_str());
    if (!f)
        _close(fd);
    return f;
}

FILE *__cdecl h_wfopen(const wchar_t *p, const wchar_t *mode) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    return usb_path(p, be, rel) ? crt_fopen(*be, rel, mode) : r__wfopen(p, mode);
}
errno_t __cdecl h_wfopen_s(FILE **f, const wchar_t *p, const wchar_t *mode) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r__wfopen_s(f, p, mode);
    *f = crt_fopen(*be, rel, mode);
    return *f ? 0 : errno;
}
FILE *__cdecl h_fopen(const char *p, const char *mode) { return maybe_usb(p) ? h_wfopen(from_char(p).c_str(), from_char(mode).c_str()) : r_fopen(p, mode); }
errno_t __cdecl h_fopen_s(FILE **f, const char *p, const char *mode) {
    return maybe_usb(p) ? h_wfopen_s(f, from_char(p).c_str(), from_char(mode).c_str()) : r_fopen_s(f, p, mode);
}
// _wsopen / _sopen are variadic (the permission is only read with _O_CREAT); on x64 a fixed fourth argument is the same call
int __cdecl h_wsopen(const wchar_t *p, int of, int sh, int pm) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    return usb_path(p, be, rel) ? crt_open(*be, rel, of, sh) : r__wsopen(p, of, sh, pm);
}
int __cdecl h_sopen(const char *p, int of, int sh, int pm) { return maybe_usb(p) ? h_wsopen(from_char(p).c_str(), of, sh, pm) : r__sopen(p, of, sh, pm); }

template <typename S>
int fill_stat(Backend &be, const std::wstring &rel, S *st) {
    BY_HANDLE_FILE_INFORMATION bi{};
    if (!info(be, rel, bi)) {
        errno = ENOENT;
        return -1;
    }
    const auto tm = [](const FILETIME &t) {
        const uint64_t v = (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
        return v ? static_cast<__time64_t>(v / 10000000ull) - 11644473600ll : 0;
    };
    *st = {};
    st->st_nlink = 1;
    const bool dir = (bi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    st->st_mode = static_cast<unsigned short>((dir ? _S_IFDIR | _S_IEXEC : _S_IFREG) | _S_IREAD | ((bi.dwFileAttributes & FILE_ATTRIBUTE_READONLY) ? 0 : _S_IWRITE));
    st->st_size = static_cast<decltype(st->st_size)>(dir ? 0 : (static_cast<uint64_t>(bi.nFileSizeHigh) << 32) | bi.nFileSizeLow);
    st->st_mtime = tm(bi.ftLastWriteTime);
    st->st_atime = tm(bi.ftLastAccessTime);
    st->st_ctime = tm(bi.ftCreationTime);
    return 0;
}
int __cdecl h_wstat64(const wchar_t *p, struct _stat64 *st) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    return usb_path(p, be, rel) ? fill_stat(*be, rel, st) : r__wstat64(p, st);
}
int __cdecl h_wstat64i32(const wchar_t *p, struct _stat64i32 *st) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    return usb_path(p, be, rel) ? fill_stat(*be, rel, st) : r__wstat64i32(p, st);
}
int __cdecl h_stat64(const char *p, struct _stat64 *st) { return maybe_usb(p) ? h_wstat64(from_char(p).c_str(), st) : r__stat64(p, st); }
int __cdecl h_wmkdir(const wchar_t *p) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    if (!usb_path(p, be, rel))
        return r__wmkdir(p);
    if (make_folder(*be, rel))
        return 0;
    errno = errno_of(GetLastError());
    return -1;
}
int __cdecl h_rename(const char *a, const char *b) {
    if (!maybe_usb(a) && !maybe_usb(b))
        return r_rename(a, b);
    if (h_MoveFileExW(from_char(a).c_str(), from_char(b).c_str(), MOVEFILE_COPY_ALLOWED))
        return 0;
    errno = errno_of(GetLastError());
    return -1;
}

// std::filebuf::open (the C++ runtime's _Fiopen: ios_base::openmode -> fopen mode)
FILE *fiopen(Backend &be, const std::wstring &rel, int mode) {
    constexpr int in = 1, out = 2, ate = 4, app = 8, trunc = 0x10, bin = 0x20, nocreate = 0x40, noreplace = 0x80;
    const int full = mode;
    if (mode & nocreate)
        mode |= in;
    if (mode & app)
        mode |= out;
    mode &= ~(ate | nocreate | noreplace);
    const wchar_t *m = nullptr;
    switch (mode & ~bin) {
    case in: m = L"r"; break;
    case out:
    case out | trunc: m = L"w"; break;
    case out | app: m = L"a"; break;
    case in | out: m = L"r+"; break;
    case in | out | trunc: m = L"w+"; break;
    case in | out | app: m = L"a+"; break;
    default: return nullptr;
    }
    std::wstring ms = m;
    if (mode & bin)
        ms += L"b";
    if ((full & noreplace) && (mode & out)) {
        BY_HANDLE_FILE_INFORMATION bi{};
        if (info(be, rel, bi))
            return nullptr;
    }
    FILE *f = crt_fopen(be, rel, ms.c_str());
    if (f && (full & ate) && fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        f = nullptr;
    }
    return f;
}
FILE *__cdecl h_fiopen_w(const wchar_t *p, int mode, int prot) {
    std::shared_ptr<Backend> be;
    std::wstring rel;
    return usb_path(p, be, rel) ? fiopen(*be, rel, mode) : r_fiopen_w(p, mode, prot);
}
FILE *__cdecl h_fiopen_c(const char *p, int mode, int prot) { return maybe_usb(p) ? h_fiopen_w(from_char(p).c_str(), mode, prot) : r_fiopen_c(p, mode, prot); }

// ================================================================ the drive as a StorageFolder
// Folder look-ups are asynchronous WinRT calls: one own thread waits for them, whatever thread asks (the UI thread and
// guest threads must not).
class Worker {
public:
    static Worker &get() {
        static Worker *w = new Worker; // never destroyed: guest threads may outlive static destruction
        return *w;
    }
    void run(const std::function<void()> &f) {
        if (GetCurrentThreadId() == id_) {
            f();
            return;
        }
        std::unique_lock lock(m_);
        const uint64_t ticket = ++last_;
        q_.push_back(&f);
        cv_.notify_all();
        done_.wait(lock, [&] { return finished_ >= ticket; });
    }

private:
    Worker() {
        std::thread([this] {
            id_ = GetCurrentThreadId();
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            std::unique_lock lock(m_);
            for (;;) {
                cv_.wait(lock, [&] { return !q_.empty(); });
                const std::function<void()> *f = q_.front();
                q_.pop_front();
                lock.unlock();
                (*f)();
                lock.lock();
                ++finished_;
                done_.notify_all();
            }
        }).detach();
    }
    std::mutex m_;
    std::condition_variable cv_, done_;
    std::deque<const std::function<void()> *> q_;
    uint64_t last_ = 0, finished_ = 0;
    std::atomic<DWORD> id_{ 0 };
};

struct WinrtBackend : Backend {
    using Folder = winrt::Windows::Storage::StorageFolder;
    Folder root{ nullptr };
    std::wstring path; // "E:\"
    winrt::com_ptr<IVitoxFolderHandles> files;
    std::mutex cm;
    std::map<std::wstring, winrt::com_ptr<IVitoxItemHandle>> cache; // folder objects by lower-case path; checked on use
    std::map<std::wstring, winrt::com_ptr<IVitoxFolderHandles>> tops; // the folders directly in the root, by lower-case name

    static std::wstring key(std::wstring s) {
        for (wchar_t &c : s)
            c = static_cast<wchar_t>(towlower(c));
        return s;
    }
    void forget(const std::wstring &rel) { // a folder and everything below it
        const std::wstring k = key(rel);
        std::lock_guard lock(cm);
        for (auto it = cache.begin(); it != cache.end();)
            it = it->first == k || it->first.rfind(k + L"\\", 0) == 0 ? cache.erase(it) : std::next(it);
        tops.erase(k);
    }

    HRESULT file(const std::wstring &rel, DWORD access, DWORD share, DWORD disp, DWORD options, HANDLE *out) override {
        *out = INVALID_HANDLE_VALUE;
        // The root's own object only opens the file types the package declares (measured 2026-12-24: 0x80070005 for the
        // others, even its own files); the object of any folder in it opens every type. So: through the first folder.
        const size_t cut = rel.find(L'\\');
        winrt::com_ptr<IVitoxFolderHandles> in = files;
        if (cut != std::wstring::npos) {
            const std::wstring top = rel.substr(0, cut), k = key(top);
            in = nullptr;
            {
                std::lock_guard lock(cm);
                if (const auto it = tops.find(k); it != tops.end())
                    in = it->second;
            }
            if (!in) {
                HRESULT hr = E_FAIL;
                Worker::get().run([&] {
                    try {
                        in = root.GetFolderAsync(top).get().as<IVitoxFolderHandles>();
                    } catch (winrt::hresult_error const &e) {
                        hr = e.code();
                    }
                });
                if (!in)
                    return hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ? HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) : hr;
                std::lock_guard lock(cm);
                tops[k] = in;
            }
        }
        HANDLE h = nullptr;
        const HRESULT hr = in->Create(cut == std::wstring::npos ? rel.c_str() : rel.c_str() + cut + 1, disp, access, share, options, nullptr, &h);
        if (SUCCEEDED(hr))
            *out = h;
        return hr;
    }
    HRESULT folder(const std::wstring &rel, DWORD access, HANDLE *out) override {
        *out = INVALID_HANDLE_VALUE;
        const std::wstring k = key(rel);
        HRESULT hr = E_FAIL;
        for (int attempt = 0; attempt < 2; ++attempt) {
            winrt::com_ptr<IVitoxItemHandle> ih;
            bool cached = false;
            {
                std::lock_guard lock(cm);
                if (const auto it = cache.find(k); it != cache.end())
                    ih = it->second, cached = true;
            }
            if (!ih) {
                Worker::get().run([&] {
                    try {
                        const Folder f = rel.empty() ? root : root.GetFolderAsync(rel).get();
                        ih = f.as<IVitoxItemHandle>();
                        hr = S_OK;
                    } catch (winrt::hresult_error const &e) {
                        hr = e.code();
                    }
                });
                if (!ih)
                    return hr;
                std::lock_guard lock(cm);
                if (cache.size() > 4096)
                    cache.clear();
                cache[k] = ih;
            }
            HANDLE h = nullptr;
            hr = ih->Create(access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, nullptr, &h);
            if (SUCCEEDED(hr)) {
                *out = h;
                return hr;
            }
            if (!cached || hr == E_ACCESSDENIED)
                break; // a fresh object failed too / the folder is there, this right is not given
            forget(rel); // renamed or deleted meanwhile: look it up again
        }
        if (access & (DELETE | FILE_WRITE_ATTRIBUTES)) { // rights the folder object may not give
            const HANDLE h = r_CreateFileFromAppW((path + rel).c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                *out = h;
                return S_OK;
            }
            hr = HRESULT_FROM_WIN32(GetLastError());
        }
        return hr;
    }
    HRESULT make_folder(const std::wstring &rel) override {
        HRESULT hr = E_FAIL;
        Worker::get().run([&] {
            try {
                const size_t cut = rel.rfind(L'\\');
                const Folder parent = cut == std::wstring::npos ? root : root.GetFolderAsync(rel.substr(0, cut)).get();
                parent.CreateFolderAsync(cut == std::wstring::npos ? rel : rel.substr(cut + 1)).get();
                hr = S_OK;
            } catch (winrt::hresult_error const &e) {
                hr = e.code();
            }
        });
        return hr;
    }
    HRESULT move(const std::wstring &from, const std::wstring &to) override {
        // a file through its folder objects (tens of ms), a folder with MoveFileFromApp (~400 ms)
        HANDLE h = INVALID_HANDLE_VALUE;
        HRESULT hr = E_FAIL;
        if (SUCCEEDED(file(from, FILE_READ_ATTRIBUTES | SYNCHRONIZE, 7, OPEN_EXISTING, 0, &h))) {
            CloseHandle(h);
            Worker::get().run([&] {
                try {
                    const size_t cut = to.rfind(L'\\');
                    const Folder parent = cut == std::wstring::npos ? root : root.GetFolderAsync(to.substr(0, cut)).get();
                    root.GetFileAsync(from).get().MoveAsync(parent, cut == std::wstring::npos ? to : to.substr(cut + 1)).get();
                    hr = S_OK;
                } catch (winrt::hresult_error const &e) {
                    hr = e.code();
                }
            });
            if (SUCCEEDED(hr))
                return hr;
        }
        forget(from);
        forget(to);
        return MoveFileFromAppW((path + from).c_str(), (path + to).c_str()) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    }
};

struct Hook {
    const char *name;
    void *fn;
    void **real;
};
} // namespace

// ================================================================ public
int install() {
    static int count = -1;
    if (count >= 0)
        return count;
#define VITOX_HOOK(name, fn) { #name, reinterpret_cast<void *>(&fn), reinterpret_cast<void **>(&r_##name) }
    static const Hook hooks[] = {
        VITOX_HOOK(CreateFile2, h_CreateFile2),
        VITOX_HOOK(CreateFileFromAppW, h_CreateFileFromAppW),
        VITOX_HOOK(GetFileAttributesW, h_GetFileAttributesW),
        VITOX_HOOK(GetFileAttributesExW, h_GetFileAttributesExW),
        VITOX_HOOK(FindFirstFileExW, h_FindFirstFileExW),
        VITOX_HOOK(FindFirstFileW, h_FindFirstFileW),
        VITOX_HOOK(FindNextFileW, h_FindNextFileW),
        VITOX_HOOK(FindClose, h_FindClose),
        VITOX_HOOK(CreateDirectoryW, h_CreateDirectoryW),
        VITOX_HOOK(DeleteFileW, h_DeleteFileW),
        VITOX_HOOK(MoveFileExW, h_MoveFileExW),
        VITOX_HOOK(CopyFile2, h_CopyFile2),
        VITOX_HOOK(GetVolumeInformationW, h_GetVolumeInformationW),
        VITOX_HOOK(GetDiskFreeSpaceExW, h_GetDiskFreeSpaceExW),
        VITOX_HOOK(GetFinalPathNameByHandleW, h_GetFinalPathNameByHandleW),
        VITOX_HOOK(_wfopen, h_wfopen),
        VITOX_HOOK(_wfopen_s, h_wfopen_s),
        VITOX_HOOK(fopen, h_fopen),
        VITOX_HOOK(fopen_s, h_fopen_s),
        VITOX_HOOK(_wsopen, h_wsopen),
        VITOX_HOOK(_sopen, h_sopen),
        VITOX_HOOK(_wstat64, h_wstat64),
        VITOX_HOOK(_wstat64i32, h_wstat64i32),
        VITOX_HOOK(_stat64, h_stat64),
        VITOX_HOOK(_wmkdir, h_wmkdir),
        VITOX_HOOK(rename, h_rename),
        { "?_Fiopen@std@@YAPEAU_iobuf@@PEB_WHH@Z", reinterpret_cast<void *>(&h_fiopen_w), reinterpret_cast<void **>(&r_fiopen_w) },
        { "?_Fiopen@std@@YAPEAU_iobuf@@PEBDHH@Z", reinterpret_cast<void *>(&h_fiopen_c), reinterpret_cast<void **>(&r_fiopen_c) },
    };
#undef VITOX_HOOK
    count = 0;
    auto *base = reinterpret_cast<uint8_t *>(GetModuleHandleW(nullptr));
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
    const auto &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    int failed = 0;
    for (const auto *d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR *>(base + dir.VirtualAddress); d->Name; ++d) {
        const auto *name = reinterpret_cast<const IMAGE_THUNK_DATA *>(base + d->OriginalFirstThunk);
        auto *iat = reinterpret_cast<IMAGE_THUNK_DATA *>(base + d->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++iat) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
                continue;
            const char *n = reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base + name->u1.AddressOfData)->Name;
            for (const Hook &k : hooks) {
                if (strcmp(n, k.name) != 0)
                    continue;
                ULONG old = 0, o2 = 0;
                if (!VirtualProtectFromApp(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &old)) {
                    ++failed;
                    continue;
                }
                *k.real = reinterpret_cast<void *>(iat->u1.Function); // the original first: other threads may already call
                std::atomic_thread_fence(std::memory_order_seq_cst);
                iat->u1.Function = reinterpret_cast<ULONGLONG>(k.fn);
                VirtualProtectFromApp(&iat->u1.Function, sizeof(void *), old, &o2);
                ++count;
            }
        }
    }
    log_line(Log::Lifecycle, "usb files: %d import(s) redirected, %d failed", count, failed);
    return count;
}

bool volume(HANDLE h, Volume &out) {
    struct IoStatus {
        ULONG_PTR status, information;
    };
    using Query = LONG(NTAPI *)(HANDLE, IoStatus *, PVOID, ULONG, int);
    static const auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryVolumeInformationFile"));
    if (!query)
        return false;
    alignas(8) uint8_t b[600] = {};
    IoStatus io{};
    LONG st = query(h, &io, b, sizeof(b), 1); // FileFsVolumeInformation: creation time, serial, label length, ...
    if (st < 0)
        return false;
    memcpy(&out.serial, b + 8, 4);
    st = query(h, &io, b, sizeof(b), 7); // FileFsFullSizeInformation: total, free for the caller, free, sectors / unit, bytes / sector
    if (st < 0)
        return false;
    const auto *q = reinterpret_cast<const uint64_t *>(b);
    const auto *u = reinterpret_cast<const uint32_t *>(b + 24);
    out.total_bytes = q[0] * u[0] * u[1];
    out.free_bytes = q[1] * u[0] * u[1];
    st = query(h, &io, b, sizeof(b), 5); // FileFsAttributeInformation: flags, longest name, name length, name
    if (st >= 0) {
        uint32_t n = 0;
        memcpy(&n, b + 8, 4);
        out.file_system.assign(reinterpret_cast<const wchar_t *>(b + 12), n / 2);
    }
    return true;
}

void set_drives(const std::vector<Entry> &drives) {
    std::vector<Entry> now;
    {
        std::shared_lock lock(g_dm);
        now = g_drives;
    }
    std::vector<Entry> next;
    uint32_t mask = 0;
    for (const Entry &d : drives) {
        const auto old = std::find_if(now.begin(), now.end(), [&](const Entry &o) { return o.letter == d.letter && o.serial == d.serial; });
        HANDLE h = INVALID_HANDLE_VALUE;
        // (the old one keeps its folder look-ups, unless the drive was unplugged in between and it no longer works)
        const bool keep = old != now.end() && SUCCEEDED(old->backend->folder(L"", FILE_READ_ATTRIBUTES | SYNCHRONIZE, &h));
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        next.push_back(keep ? *old : d);
        mask |= 1u << (d.letter - L'A');
    }
    std::unique_lock lock(g_dm);
    g_drives = std::move(next);
    g_mask.store(mask, std::memory_order_release);
}

std::shared_ptr<Backend> make_winrt_backend(void *folder_abi, const std::wstring &root) {
    auto b = std::make_shared<WinrtBackend>();
    winrt::copy_from_abi(b->root, folder_abi);
    b->path = root;
    b->files = b->root.try_as<IVitoxFolderHandles>();
    return b->files ? b : nullptr;
}

} // namespace vitox::usbfs
