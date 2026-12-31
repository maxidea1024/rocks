#include <Platform/File.h>
#include <TestSupport/Test.h>

#if ROCKS_PLATFORM_WINDOWS

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <winioctl.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <stdio.h>
#include <string.h>

namespace rocks::platform {

namespace {

// 앱 실행 별칭의 reparse point를 만든다. 가리키는 앱은 없어도 된다.
bool MakeAlias(const char* path) noexcept {
    HANDLE handle = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }

    struct {
        DWORD tag = IO_REPARSE_TAG_APPEXECLINK;
        WORD bytes = 0;
        WORD reserved = 0;
        DWORD version = 3;
        // 패키지, 앱, 실행 파일, 종류다. 저마다 0으로 끝난다.
        wchar_t names[14] = L"p\0p!a\0C:\\a\0\0";
    } data;
    data.bytes = static_cast<WORD>(sizeof(data.version) + sizeof(data.names));
    DWORD written = 0;
    const DWORD size = 8 + data.bytes;
    const bool made = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data, size, nullptr, 0,
                                      &written, nullptr) != 0;
    CloseHandle(handle);
    return made;
}

} // namespace

// 앱 실행 별칭은 열 수 없지만 있는 파일이다. 프로그램을 찾는 쪽이 없다고 여기면 안 된다.
TEST(FileSystem_AppAliasExists) {
    char folder[MAX_PATH];
    REQUIRE(GetTempPathA(MAX_PATH, folder) != 0);
    char path[MAX_PATH + 64];
    snprintf(path, sizeof(path), "%srocks-alias-%lu.exe", folder, GetCurrentProcessId());
    if (!MakeAlias(path)) {
        // 임시 폴더의 파일 시스템이 reparse point를 두지 못한다.
        DeleteFileA(path);
        return;
    }

    bool exists = false;
    CHECK(PhysicalFileSystem().FileExists(path, strlen(path), exists));
    CHECK(exists);
    CHECK(PhysicalFileSystem().Delete(path, strlen(path)));
    exists = true;
    CHECK(PhysicalFileSystem().FileExists(path, strlen(path), exists));
    CHECK(!exists);
}

} // namespace rocks::platform

#endif
