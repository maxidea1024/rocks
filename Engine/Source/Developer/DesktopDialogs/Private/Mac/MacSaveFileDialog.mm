#include "MacFileDialogShared.h"

#include "../Common/FileDialogArgsChecks.h"

#include <DesktopDialogs/SaveFileDialog.h>

// macOS 파일 저장 대화상자다(Docs/Design/RocksStrata 27장 STD97 — NSSavePanel). 있는 파일을 고르면
// OS가 덮어쓸지 묻고, 확장자 없는 이름에는 고른 형식의 확장자를 붙인다.
namespace rocks::desktop_dialogs {

namespace {

struct Request {
    const SaveFileDialogArgs* args = nullptr;
    String* path = nullptr;
    Result<bool> result = Result<bool>::Success(false);
};

void ShowOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<Request*>(raw);
    const SaveFileDialogArgs& args = *request.args;
    NSSavePanel* panel = [NSSavePanel savePanel];
    [panel setCanCreateDirectories:YES];
    [panel setExtensionHidden:NO];
    PreparePanel(panel, args.title, args.initialDirectory);
    (void)AttachFilters(panel, args.filters);
    NSString* name = MakeString(args.defaultFileName);
    [panel setNameFieldStringValue:name != nil ? name : @""];
    if (!RunPanel(panel, args.parent)) {
        return;
    }

    if (auto read = ReadUrlPath([panel URL], *request.path); !read) {
        request.path->Clear();
        request.result = Result<bool>::Failure(read.Error());
        return;
    }

    request.result = Result<bool>::Success(true);
}

} // namespace

Result<bool> ShowSaveFileDialog(Allocator& allocator, const SaveFileDialogArgs& args,
                                String& path) noexcept {
    path.Clear();
    if (auto checked = CheckFileDialogFileName(args.defaultFileName); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    if (auto checked = CheckFileDialogFilters(allocator, args.filters); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    Request request;
    request.args = &args;
    request.path = &path;
    if (auto ran = RunModalOnMainThread("save file", &ShowOnMainThread, &request); !ran) {
        return Result<bool>::Failure(ran.Error());
    }

    return rocks::Move(request.result);
}

} // namespace rocks::desktop_dialogs
