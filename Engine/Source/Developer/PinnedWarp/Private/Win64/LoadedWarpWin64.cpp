#include <PinnedWarp/PinnedWarp.h>
#include <Platform/Win64/WideString.h>
#include <string.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <Psapi.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::warp {

namespace {

constexpr wchar_t WarpFileName[] = L"d3d10warp.dll";

// 프로세스 하나에서 볼 모듈 수의 상한이다. 모듈마다 공유 라이브러리인 Modular 빌드도 천 개 아래다.
constexpr usize MaxModules = 4096;

// 버전 리소스에서 VS_FIXEDFILEINFO가 놓이는 자리다: 16비트 수 셋과 L"VS_VERSION_INFO"(NUL 포함
// 16자) 뒤를 4 byte에 맞춘 값이다.
constexpr usize FixedFileInfoOffset = 40;
constexpr DWORD FixedFileInfoSignature = 0xFEEF04BD;

// 버전 리소스의 종류(RT_VERSION)다. SDK의 매크로는 UNICODE 정의가 없으면 char 문자열 형이다.
constexpr WORD VersionResourceType = 16;

// path의 마지막 조각이 WARP의 파일 이름인지다(대소문자를 가리지 않는다).
bool NamesWarp(const wchar_t* path, usize units) noexcept {
    constexpr usize NameUnits = sizeof(WarpFileName) / sizeof(wchar_t) - 1;
    return units > NameUnits && path[units - NameUnits - 1] == L'\\' &&
           CompareStringOrdinal(path + (units - NameUnits), static_cast<int>(NameUnits),
                                WarpFileName, static_cast<int>(NameUnits), TRUE) == CSTR_EQUAL;
}

// 올라온 모듈의 버전 리소스에서 파일 버전을 읽는다. 없으면 version은 그대로다.
void ReadVersion(HMODULE module, uint32 (&version)[4]) noexcept {
    const HRSRC found = FindResourceW(module, MAKEINTRESOURCEW(VS_VERSION_INFO),
                                      MAKEINTRESOURCEW(VersionResourceType));
    if (found == nullptr ||
        SizeofResource(module, found) < FixedFileInfoOffset + sizeof(VS_FIXEDFILEINFO)) {
        return;
    }

    const HGLOBAL resource = LoadResource(module, found);
    const void* bytes = resource != nullptr ? LockResource(resource) : nullptr;
    if (bytes == nullptr) {
        return;
    }

    VS_FIXEDFILEINFO info;
    memcpy(&info, static_cast<const uint8*>(bytes) + FixedFileInfoOffset, sizeof(info));
    if (info.dwSignature != FixedFileInfoSignature) {
        return;
    }

    version[0] = HIWORD(info.dwFileVersionMS);
    version[1] = LOWORD(info.dwFileVersionMS);
    version[2] = HIWORD(info.dwFileVersionLS);
    version[3] = LOWORD(info.dwFileVersionLS);
}

} // namespace

bool QueryLoadedWarp(LoadedWarp& loaded) noexcept {
    loaded = {};
    HMODULE modules[MaxModules];
    DWORD needed = 0;
    if (!EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules), &needed)) {
        return false;
    }

    const usize found = needed / sizeof(HMODULE);
    const usize count = found < MaxModules ? found : MaxModules;
    for (usize index = 0; index < count; ++index) {
        wchar_t path[third_party::MaxStorePathBytes];
        const DWORD units = GetModuleFileNameW(modules[index], path,
                                               static_cast<DWORD>(third_party::MaxStorePathBytes));
        if (units == 0 || units >= third_party::MaxStorePathBytes || !NamesWarp(path, units)) {
            continue;
        }

        if (++loaded.count != 1) {
            continue;
        }

        ReadVersion(modules[index], loaded.version);
        platform::windows::Utf8String text;
        if (text.AssignWide(path, units) && text.Bytes() < sizeof(loaded.path)) {
            memcpy(loaded.path, text.Value(), text.Bytes());
        }
    }

    return loaded.count != 0;
}

} // namespace rocks::warp
