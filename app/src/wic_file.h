// Vitox 0.6.0.7: open a picture file for WIC. CreateDecoderFromFilename opens the file inside Windows' own DLL, past
// the USB layer (usb_fs.h patches only this program's imports), so pictures of a game on a USB drive were "access denied"
// and the library showed the placeholder. Here the file is read by our own code and WIC gets a memory stream (which the
// decoder keeps alive by itself).
#pragma once

#include "common.h"

#include <objbase.h>
#include <wincodec.h>

#include <string>

namespace vitox {
inline HRESULT wic_open_file(IWICImagingFactory *wic, const std::wstring &path, IWICBitmapDecoder **out) {
    CREATEFILE2_EXTENDED_PARAMETERS ex{ sizeof(ex) };
    ex.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
    ex.dwFileFlags = FILE_FLAG_SEQUENTIAL_SCAN;
    const HANDLE h = CreateFile2(path.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &ex);
    if (h == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());
    LARGE_INTEGER size{};
    HRESULT hr = GetFileSizeEx(h, &size) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    if (SUCCEEDED(hr) && (size.QuadPart <= 0 || size.QuadPart > (64ll << 20)))
        hr = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    std::string data;
    if (SUCCEEDED(hr)) {
        data.resize(static_cast<size_t>(size.QuadPart));
        DWORD n = 0;
        if (!ReadFile(h, data.data(), static_cast<DWORD>(data.size()), &n, nullptr))
            hr = HRESULT_FROM_WIN32(GetLastError());
        else if (n != data.size())
            hr = HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);
    }
    CloseHandle(h);
    if (FAILED(hr))
        return hr;
    IStream *s = nullptr;
    hr = CreateStreamOnHGlobal(nullptr, TRUE, &s);
    if (FAILED(hr))
        return hr;
    ULONG w = 0;
    hr = s->Write(data.data(), static_cast<ULONG>(data.size()), &w);
    if (SUCCEEDED(hr) && w != data.size())
        hr = E_FAIL;
    if (SUCCEEDED(hr))
        hr = s->Seek({}, STREAM_SEEK_SET, nullptr);
    if (SUCCEEDED(hr))
        hr = wic->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnDemand, out);
    s->Release();
    return hr;
}
} // namespace vitox
