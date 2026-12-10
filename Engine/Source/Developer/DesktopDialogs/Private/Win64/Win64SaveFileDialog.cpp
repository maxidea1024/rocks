#include "Win64FileDialogShared.h"

#include "../Common/FileDialogArgsChecks.h"

#include <DesktopDialogs/SaveFileDialog.h>

// Windows 파일 저장 대화상자다(Docs/Design/RocksStrata 27장 STD97 — UE
// FDesktopPlatformWindows::FileDialogShared의 IFileSaveDialog). 있는 파일을 고르면 OS가 덮어쓸지
// 묻는다(FOS_OVERWRITEPROMPT). 부르는 동안 단일 스레드 COM을 짝 맞춰 연다.
namespace rocks::desktop_dialogs {

namespace {

// 로그에 쓸 대화상자 이름이다.
constexpr StringView SaveFileDialogName = "save file";

} // namespace

Result<bool> ShowSaveFileDialog(Allocator& allocator, const SaveFileDialogArgs& args,
                                String& path) noexcept {
    path.Clear();
    if (auto checked = CheckFileDialogFileName(args.defaultFileName); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    WideFileTypes types(allocator);
    if (auto built = BuildWideFileTypes(allocator, args.filters, types); !built) {
        return Result<bool>::Failure(built.Error());
    }

    platform::windows::WideString fileName;
    if (!args.defaultFileName.IsEmpty()) {
        if (auto converted = ToWide(args.defaultFileName, fileName); !converted) {
            return Result<bool>::Failure(converted.Error());
        }
    }

    // 기본 확장자는 첫 필터의 첫 확장자다(점 없이 — 형식을 바꾸면 OS가 그 형식의 것으로 바꾼다).
    platform::windows::WideString extension;
    if (!args.filters.IsEmpty() && !args.filters[0].extensions.IsEmpty()) {
        if (auto converted = ToWide(args.filters[0].extensions[0], extension); !converted) {
            return Result<bool>::Failure(converted.Error());
        }
    }

    const ComApartment apartment;
    if (auto ready = apartment.Check(SaveFileDialogName); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    ComRef<IFileSaveDialog> dialog;
    HRESULT result = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(dialog.Out()));
    if (FAILED(result)) {
        return Result<bool>::Failure(
            FileDialogFailure(SaveFileDialogName, "CoCreateInstance", result));
    }

    if (auto prepared =
            PrepareFileDialog(*dialog.Get(), FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST, args.title,
                              types, args.initialDirectory, SaveFileDialogName);
        !prepared) {
        return Result<bool>::Failure(prepared.Error());
    }

    if (fileName.Value() != nullptr) {
        result = dialog->SetFileName(fileName.Value());
        if (FAILED(result)) {
            return Result<bool>::Failure(
                FileDialogFailure(SaveFileDialogName, "SetFileName", result));
        }
    }

    if (extension.Value() != nullptr) {
        result = dialog->SetDefaultExtension(extension.Value());
        if (FAILED(result)) {
            return Result<bool>::Failure(
                FileDialogFailure(SaveFileDialogName, "SetDefaultExtension", result));
        }
    }

    result = dialog->Show(static_cast<HWND>(args.parent.window));
    if (result == FileDialogCancelled) {
        return Result<bool>::Success(false);
    }

    if (FAILED(result)) {
        return Result<bool>::Failure(FileDialogFailure(SaveFileDialogName, "Show", result));
    }

    ComRef<IShellItem> item;
    result = dialog->GetResult(item.Out());
    if (FAILED(result)) {
        return Result<bool>::Failure(FileDialogFailure(SaveFileDialogName, "GetResult", result));
    }

    if (auto read = ReadShellItemPath(*item.Get(), path, SaveFileDialogName); !read) {
        path.Clear();
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::desktop_dialogs
