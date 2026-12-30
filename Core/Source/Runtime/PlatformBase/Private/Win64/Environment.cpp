#include <Platform/Environment.h>

#include <Platform/Win64/WideString.h>
#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <string.h>

namespace rocks::platform {

namespace {

// 환경 변수 값의 UTF-16 단위 상한(끝 NUL 포함)이다(Windows 환경 블록 한 항목의 최대 길이).
constexpr DWORD EnvironmentValueUnits = 32767;

} // namespace

FileStatus ReadEnvironmentVariable(const char* name, char* buffer, usize capacity,
                                   usize& bytes) noexcept {
    bytes = 0;
    if (name == nullptr || name[0] == '\0' || (buffer == nullptr && capacity != 0)) {
        return {FileCode::InvalidArgument, 0};
    }

    windows::WideString wideName;
    if (const FileStatus converted = wideName.AssignUtf8(name, strlen(name)); !converted) {
        return converted;
    }

    // 빈 값과 없는 변수는 모두 0을 돌려주고 마지막 오류로 갈린다.
    wchar_t value[EnvironmentValueUnits];
    SetLastError(ERROR_SUCCESS);
    const DWORD units = GetEnvironmentVariableW(wideName.Value(), value, EnvironmentValueUnits);
    if (units == 0) {
        const DWORD error = GetLastError();
        if (error == ERROR_ENVVAR_NOT_FOUND) {
            return {FileCode::NotFound, static_cast<uint32>(error)};
        }

        if (error != ERROR_SUCCESS) {
            return {FileCode::SystemError, static_cast<uint32>(error)};
        }
    }

    if (units >= EnvironmentValueUnits) {
        return {FileCode::Overflow, 0};
    }

    const windows::TextConversion converted =
        windows::ConvertWideToUtf8(value, units, buffer, capacity, windows::TextFit::Exact);
    bytes = converted ? converted.length : converted.required;
    return converted.status;
}

} // namespace rocks::platform
