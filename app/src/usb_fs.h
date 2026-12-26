// Vitox 0.5.0.70: files on a USB drive for the whole program.
//
// On Xbox an app may not open a path like E:\Vitox\... with the ordinary file functions (access denied). The *FromApp
// functions may, but every call takes ~200 ms there (measured 2026-12-24). A StorageFolder of the drive gives real file
// handles in 0.1-0.3 ms (IStorageFolderHandleAccess), so that is what this layer uses.
//
// install() points this exe's own imports of the file functions (CreateFile2, FindFirstFileExW, _wfopen, std::ifstream's
// _Fiopen, ...) at replacements that handle paths on a registered USB drive and pass every other path on unchanged.
// std::filesystem, boost::filesystem, the emulator core and the installer therefore work on E:\ without knowing it.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <windows.h>

namespace vitox::usbfs {

// One drive. Paths are relative to its root, with single backslashes ("Vitox\games\X"); "" = the root itself.
struct Backend {
    virtual ~Backend() = default;
    // a file. A folder of that name answers ERROR_ACCESS_DENIED
    virtual HRESULT file(const std::wstring &rel, DWORD access, DWORD share, DWORD disposition, DWORD options, HANDLE *out) = 0;
    // a handle of an existing folder
    virtual HRESULT folder(const std::wstring &rel, DWORD access, HANDLE *out) = 0;
    virtual HRESULT make_folder(const std::wstring &rel) = 0;
    // renames / moves a file or a folder inside the drive; the target must not exist
    virtual HRESULT move(const std::wstring &from, const std::wstring &to) = 0;
};

// Once, before anything else uses files. Returns the number of redirected imports.
int install();

struct Volume {
    uint32_t serial = 0;
    std::wstring file_system;
    uint64_t free_bytes = 0, total_bytes = 0;
};
// the volume a handle is on
bool volume(HANDLE h, Volume &out);

struct Entry {
    wchar_t letter;
    std::shared_ptr<Backend> backend;
    uint32_t serial;
};
// The connected drives. An unchanged drive (letter + serial) keeps the backend it has.
void set_drives(const std::vector<Entry> &drives);

// The backend for a drive as Windows lists it (KnownFolders.RemovableDevices); `folder_abi` = its StorageFolder.
std::shared_ptr<Backend> make_winrt_backend(void *folder_abi, const std::wstring &root);

} // namespace vitox::usbfs
