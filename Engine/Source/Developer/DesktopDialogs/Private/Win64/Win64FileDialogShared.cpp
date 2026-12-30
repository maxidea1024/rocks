#include "Win64FileDialogShared.h"

#include "../DesktopDialogsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>

namespace rocks::desktop_dialogs {

namespace {

// 레이블·패턴 문자열의 처음 자리다(넘으면 늘린다).
constexpr usize FilterTextInline = 256;
// OS가 준 파일 경로 길이 상한(UTF-16 단위 — Windows 긴 경로 최대)이다.
constexpr usize MaxPathUnits = 32767;
// 형식 표에서 처음 고를 형식이다(1부터 센다 — 첫 필터).
constexpr UINT FirstFileTypeIndex = 1;

} // namespace

Result<void> ToWide(StringView text, platform::windows::WideString& out) noexcept {
    if (const platform::FileStatus status = out.AssignUtf8(text.Data(), text.ByteCount());
        !status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    return Result<void>::Success();
}

Result<void> MakeAbsoluteWindowsPath(platform::windows::WideString& path) noexcept {
    for (usize index = 0; index < path.Units(); ++index) {
        if (path.Value()[index] == L'/') {
            path.Value()[index] = L'\\';
        }
    }

    // 첫 호출은 NUL을 포함한 필요 크기를 준다.
    const DWORD needed = GetFullPathNameW(path.Value(), 0, nullptr, nullptr);
    if (needed == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* full = static_cast<wchar_t*>(
        platform::AlignedAllocate(needed * sizeof(wchar_t), alignof(wchar_t)));
    if (full == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const DWORD units = GetFullPathNameW(path.Value(), needed, full, nullptr);
    if (units == 0 || units >= needed) {
        platform::AlignedFree(full);
        return Result<void>::Failure(ErrorCode::IoError);
    }

    path.Adopt(full, units);
    return Result<void>::Success();
}

Result<void> BuildWideFileTypes(Allocator& allocator, Span<const FileDialogFilter> filters,
                                WideFileTypes& out) noexcept {
    const usize count = filters.Size();
    Result<void> reserved = out.labels.TryReserve(count);
    if (reserved) {
        reserved = out.patterns.TryReserve(count);
    }

    if (reserved) {
        reserved = out.specs.TryReserve(count);
    }

    if (!reserved) {
        return reserved;
    }

    for (const FileDialogFilter& filter : filters) {
        StringBuilder<FilterTextInline> label(allocator);
        StringBuilder<FilterTextInline> pattern(allocator);
        if (auto made = AppendFileDialogLabel(filter, label); !made) {
            return made;
        }

        if (auto made = AppendFileDialogPattern(filter.extensions, pattern); !made) {
            return made;
        }

        platform::windows::WideString wideLabel;
        platform::windows::WideString widePattern;
        if (auto converted = ToWide(label.View(), wideLabel); !converted) {
            return converted;
        }

        if (auto converted = ToWide(pattern.View(), widePattern); !converted) {
            return converted;
        }

        (void)out.labels.TryPushBack(rocks::Move(wideLabel));
        (void)out.patterns.TryPushBack(rocks::Move(widePattern));
    }

    // 옮긴 뒤에도 WideString의 버퍼는 그대로다(자리를 먼저 잡아 옮김이 없다).
    for (usize index = 0; index < count; ++index) {
        (void)out.specs.TryPushBack(
            COMDLG_FILTERSPEC{out.labels[index].Value(), out.patterns[index].Value()});
    }

    return Result<void>::Success();
}

ErrorCode FileDialogFailure(StringView dialog, const char* call, HRESULT result) noexcept {
    Log::Warning(LogDesktopDialogs, "The {Dialog} dialog failed in {Call} (HRESULT 0x{Result:x})",
                 dialog, StringView(call), static_cast<uint32>(result));
    return result == E_OUTOFMEMORY ? ErrorCode::OutOfMemory : ErrorCode::IoError;
}

Result<void> PrepareFileDialog(IFileDialog& dialog, FILEOPENDIALOGOPTIONS extraOptions,
                               StringView title, const WideFileTypes& types,
                               StringView initialDirectory, StringView dialogName) noexcept {
    const auto fail = [dialogName](const char* call, HRESULT result) noexcept {
        return Result<void>::Failure(FileDialogFailure(dialogName, call, result));
    };

    // 파일 시스템 항목만, 작업 디렉터리를 바꾸지 않음(23장 STD55).
    FILEOPENDIALOGOPTIONS options = 0;
    HRESULT result = dialog.GetOptions(&options);
    if (FAILED(result)) {
        return fail("GetOptions", result);
    }

    result = dialog.SetOptions(options | extraOptions | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
    if (FAILED(result)) {
        return fail("SetOptions", result);
    }

    if (!title.IsEmpty()) {
        platform::windows::WideString wideTitle;
        if (auto converted = ToWide(title, wideTitle); !converted) {
            return converted;
        }

        result = dialog.SetTitle(wideTitle.Value());
        if (FAILED(result)) {
            return fail("SetTitle", result);
        }
    }

    if (!types.specs.IsEmpty()) {
        result = dialog.SetFileTypes(static_cast<UINT>(types.specs.Size()), types.specs.Data());
        if (SUCCEEDED(result)) {
            result = dialog.SetFileTypeIndex(FirstFileTypeIndex);
        }

        if (FAILED(result)) {
            return fail("SetFileTypes", result);
        }
    }

    // 시작 폴더를 쓸 수 없으면(잘못된 UTF-8 포함) OS 기본 폴더로 연다(알린다).
    if (!initialDirectory.IsEmpty()) {
        platform::windows::WideString folder;
        if (!ToWide(initialDirectory, folder)) {
            Log::Warning(LogDesktopDialogs,
                         "The start folder of the {Dialog} dialog is not valid UTF-8; the dialog "
                         "opens at its default folder",
                         dialogName);
            return Result<void>::Success();
        }

        // SHCreateItemFromParsingName은 \ 구분자의 절대 경로만 받는다(UE DesktopPlatformWindows
        // 67–69행 — ConvertRelativePathToFull 뒤 / → \). Rocks 경로는 /를 쓰고 상대일 수 있다.
        if (auto absolute = MakeAbsoluteWindowsPath(folder); !absolute) {
            Log::Warning(LogDesktopDialogs,
                         "The start folder '{Folder}' of the {Dialog} dialog could not be made "
                         "absolute ({Error}); the dialog opens at its default folder",
                         initialDirectory, dialogName, ErrorCodeName(absolute.Error()));
            return Result<void>::Success();
        }

        ComRef<IShellItem> item;
        result = SHCreateItemFromParsingName(folder.Value(), nullptr, IID_PPV_ARGS(item.Out()));
        if (SUCCEEDED(result)) {
            result = dialog.SetFolder(item.Get());
        }

        if (FAILED(result)) {
            Log::Warning(LogDesktopDialogs,
                         "The start folder '{Folder}' of the {Dialog} dialog could not be used "
                         "(HRESULT 0x{Result:x}); the dialog opens at its default folder",
                         initialDirectory, dialogName, static_cast<uint32>(result));
        }
    }

    return Result<void>::Success();
}

Result<void> ReadShellItemPath(IShellItem& item, String& out, StringView dialog) noexcept {
    PWSTR name = nullptr;
    const HRESULT result = item.GetDisplayName(SIGDN_FILESYSPATH, &name);
    if (FAILED(result)) {
        return Result<void>::Failure(FileDialogFailure(dialog, "GetDisplayName", result));
    }

    platform::windows::Utf8String utf8;
    const platform::FileStatus status =
        utf8.AssignWide(name, platform::windows::WideLength(name, MaxPathUnits));
    CoTaskMemFree(name);
    if (!status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    return out.TryAssign(StringView(utf8.Value(), utf8.Bytes()));
}

} // namespace rocks::desktop_dialogs
