#include "NvidiaDlssVersion.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

#include "NvidiaDlssLog.h"

namespace rocks::dlss {

namespace {

constexpr wchar_t DlssLibraryName[] = L"\\nvngx_dlss.dll";
constexpr usize DlssLibraryNameUnits = sizeof(DlssLibraryName) / sizeof(DlssLibraryName[0]);
// 파일 버전은 16비트 수 넷을 32비트 둘에 담는다.
constexpr uint32 HalfBits = 16;
constexpr uint32 HalfMask = 0xFFFF;

render::UpscalerVersion UnknownVersion(const char* what) noexcept {
    Log::Warning(LogNvidiaDlss, "NVIDIA DLSS could not {What}; its version is unknown", what);
    return {};
}

} // namespace

render::UpscalerVersion ReadNvidiaDlssVersion(Allocator& allocator,
                                              const NvidiaDlssIdentity& identity) noexcept {
    wchar_t path[MaxDataPathUnits + DlssLibraryNameUnits];
    usize units = 0;
    while (units < MaxDataPathUnits && identity.dataPath[units] != L'\0') {
        path[units] = identity.dataPath[units];
        ++units;
    }

    for (const wchar_t unit : DlssLibraryName) {
        path[units++] = unit;
    }

    DWORD ignored = 0;
    const DWORD bytes = GetFileVersionInfoSizeW(path, &ignored);
    if (bytes == 0) {
        return UnknownVersion("find the version of nvngx_dlss.dll");
    }

    Array<uint8> block(allocator);
    if (!block.TryResize(bytes)) {
        return UnknownVersion("allocate the version block of nvngx_dlss.dll");
    }

    void* found = nullptr;
    UINT foundBytes = 0;
    if (GetFileVersionInfoW(path, 0, bytes, block.Data()) == FALSE ||
        VerQueryValueW(block.Data(), L"\\", &found, &foundBytes) == FALSE ||
        foundBytes < sizeof(VS_FIXEDFILEINFO)) {
        return UnknownVersion("read the version of nvngx_dlss.dll");
    }

    const auto& info = *static_cast<const VS_FIXEDFILEINFO*>(found);
    return {static_cast<uint32>(info.dwFileVersionMS) >> HalfBits,
            static_cast<uint32>(info.dwFileVersionMS) & HalfMask,
            static_cast<uint32>(info.dwFileVersionLS) >> HalfBits};
}

} // namespace rocks::dlss
