#include "Win64FileDialogShared.h"

#include <DesktopDialogs/OpenDirectoryDialog.h>

// Windows 폴더 고르기 대화상자다(Docs/Design/RocksStrata 27장 STD97 — UE
// FDesktopPlatformWindows::OpenDirectoryDialog와 같은 IFileOpenDialog + FOS_PICKFOLDERS). 부르는
// 동안 단일 스레드 COM을 짝 맞춰 연다.
namespace rocks::desktop_dialogs {

namespace {

// 로그에 쓸 대화상자 이름이다.
constexpr StringView OpenDirectoryDialogName = "open directory";

} // namespace

Result<bool> ShowOpenDirectoryDialog(Allocator& allocator, const OpenDirectoryDialogArgs& args,
                                     String& directory) noexcept {
    directory.Clear();
    // 폴더 고르기는 형식 표가 없다.
    const WideFileTypes types(allocator);
    const ComApartment apartment;
    if (auto ready = apartment.Check(OpenDirectoryDialogName); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    ComRef<IFileOpenDialog> dialog;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(dialog.Out()));
    if (FAILED(result)) {
        return Result<bool>::Failure(
            FileDialogFailure(OpenDirectoryDialogName, "CoCreateInstance", result));
    }

    if (auto prepared =
            PrepareFileDialog(*dialog.Get(), FOS_PICKFOLDERS | FOS_PATHMUSTEXIST, args.title, types,
                              args.initialDirectory, OpenDirectoryDialogName);
        !prepared) {
        return Result<bool>::Failure(prepared.Error());
    }

    result = dialog->Show(static_cast<HWND>(args.parent.window));
    if (result == FileDialogCancelled) {
        return Result<bool>::Success(false);
    }

    if (FAILED(result)) {
        return Result<bool>::Failure(FileDialogFailure(OpenDirectoryDialogName, "Show", result));
    }

    ComRef<IShellItem> item;
    result = dialog->GetResult(item.Out());
    if (FAILED(result)) {
        return Result<bool>::Failure(
            FileDialogFailure(OpenDirectoryDialogName, "GetResult", result));
    }

    if (auto read = ReadShellItemPath(*item.Get(), directory, OpenDirectoryDialogName); !read) {
        directory.Clear();
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::desktop_dialogs
