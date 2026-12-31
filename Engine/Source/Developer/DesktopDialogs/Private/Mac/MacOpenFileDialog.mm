#include "MacFileDialogShared.h"

#include "../Common/FileDialogArgsChecks.h"

#include <DesktopDialogs/OpenFileDialog.h>

// macOS 파일 열기 대화상자다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55 —
// NSOpenPanel).
namespace rocks::desktop_dialogs {

namespace {

struct Request {
    Allocator* allocator = nullptr;
    const OpenFileDialogArgs* args = nullptr;
    Array<String>* paths = nullptr;
    Result<bool> result = Result<bool>::Success(false);
};

void ShowOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<Request*>(raw);
    const OpenFileDialogArgs& args = *request.args;
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    [panel setCanChooseFiles:YES];
    [panel setCanChooseDirectories:NO];
    [panel setAllowsMultipleSelection:args.multiple];
    PreparePanel(panel, args.title, args.initialDirectory);
    (void)AttachFilters(panel, args.filters);
    if (!RunPanel(panel, args.parent)) {
        return;
    }

    for (NSURL* url in [panel URLs]) {
        String path(*request.allocator);
        Result<void> stored = ReadUrlPath(url, path);
        if (stored) {
            stored = request.paths->TryPushBack(rocks::Move(path));
        }

        if (!stored) {
            request.paths->Clear();
            request.result = Result<bool>::Failure(stored.Error());
            return;
        }
    }

    request.result = Result<bool>::Success(true);
}

} // namespace

Result<bool> ShowOpenFileDialog(Allocator& allocator, const OpenFileDialogArgs& args,
                                Array<String>& paths) noexcept {
    paths.Clear();
    if (auto checked = CheckFileDialogFilters(allocator, args.filters); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    Request request;
    request.allocator = &allocator;
    request.args = &args;
    request.paths = &paths;
    if (auto ran = RunModalOnMainThread("open file", &ShowOnMainThread, &request); !ran) {
        return Result<bool>::Failure(ran.Error());
    }

    return rocks::Move(request.result);
}

} // namespace rocks::desktop_dialogs
