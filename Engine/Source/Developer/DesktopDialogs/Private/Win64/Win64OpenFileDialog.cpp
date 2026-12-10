#include "Win64FileDialogShared.h"

#include <DesktopDialogs/OpenFileDialog.h>

// Windows 파일 열기 대화상자다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55 — UE
// FDesktopPlatformWindows::FileDialogShared와 같은 IFileOpenDialog). 부르는 동안 단일 스레드 COM을
// 짝 맞춰 연다.
namespace rocks::desktop_dialogs {

namespace {

// 로그에 쓸 대화상자 이름이다.
constexpr StringView OpenFileDialogName = "open file";

} // namespace

Result<bool> ShowOpenFileDialog(Allocator& allocator, const OpenFileDialogArgs& args,
                                Array<String>& paths) noexcept {
    paths.Clear();

    // 필터를 먼저 UTF-16으로 만든다(잘못된 인자는 대화상자를 열기 전에 거부한다).
    WideFileTypes types(allocator);
    if (auto built = BuildWideFileTypes(allocator, args.filters, types); !built) {
        return Result<bool>::Failure(built.Error());
    }

    const ComApartment apartment;
    if (auto ready = apartment.Check(OpenFileDialogName); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    ComRef<IFileOpenDialog> dialog;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(dialog.Out()));
    if (FAILED(result)) {
        return Result<bool>::Failure(
            FileDialogFailure(OpenFileDialogName, "CoCreateInstance", result));
    }

    // 있는 파일만(23장 STD55).
    FILEOPENDIALOGOPTIONS options = FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST;
    if (args.multiple) {
        options |= FOS_ALLOWMULTISELECT;
    }

    if (auto prepared = PrepareFileDialog(*dialog.Get(), options, args.title, types,
                                          args.initialDirectory, OpenFileDialogName);
        !prepared) {
        return Result<bool>::Failure(prepared.Error());
    }

    result = dialog->Show(static_cast<HWND>(args.parent.window));
    if (result == FileDialogCancelled) {
        return Result<bool>::Success(false);
    }

    if (FAILED(result)) {
        return Result<bool>::Failure(FileDialogFailure(OpenFileDialogName, "Show", result));
    }

    ComRef<IShellItemArray> chosen;
    result = dialog->GetResults(chosen.Out());
    DWORD count = 0;
    if (SUCCEEDED(result)) {
        result = chosen->GetCount(&count);
    }

    if (FAILED(result)) {
        return Result<bool>::Failure(FileDialogFailure(OpenFileDialogName, "GetResults", result));
    }

    if (auto reserved = paths.TryReserve(count); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (DWORD index = 0; index < count; ++index) {
        ComRef<IShellItem> item;
        result = chosen->GetItemAt(index, item.Out());
        if (FAILED(result)) {
            paths.Clear();
            return Result<bool>::Failure(
                FileDialogFailure(OpenFileDialogName, "GetItemAt", result));
        }

        String path(allocator);
        if (auto read = ReadShellItemPath(*item.Get(), path, OpenFileDialogName); !read) {
            paths.Clear();
            return Result<bool>::Failure(read.Error());
        }

        (void)paths.TryPushBack(rocks::Move(path));
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::desktop_dialogs
