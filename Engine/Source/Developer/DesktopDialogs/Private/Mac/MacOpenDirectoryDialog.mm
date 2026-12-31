#include "MacFileDialogShared.h"

#include <DesktopDialogs/OpenDirectoryDialog.h>

// macOS 폴더 고르기 대화상자다(Docs/Design/RocksStrata 27장 STD97 — NSOpenPanel
// canChooseDirectories).
namespace rocks::desktop_dialogs {

namespace {

struct Request {
    const OpenDirectoryDialogArgs* args = nullptr;
    String* directory = nullptr;
    Result<bool> result = Result<bool>::Success(false);
};

void ShowOnMainThread(void* raw) noexcept {
    auto& request = *static_cast<Request*>(raw);
    const OpenDirectoryDialogArgs& args = *request.args;
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    [panel setCanChooseFiles:NO];
    [panel setCanChooseDirectories:YES];
    [panel setCanCreateDirectories:YES];
    [panel setAllowsMultipleSelection:NO];
    PreparePanel(panel, args.title, args.initialDirectory);
    if (!RunPanel(panel, args.parent)) {
        return;
    }

    if (auto read = ReadUrlPath([panel URL], *request.directory); !read) {
        request.directory->Clear();
        request.result = Result<bool>::Failure(read.Error());
        return;
    }

    request.result = Result<bool>::Success(true);
}

} // namespace

Result<bool> ShowOpenDirectoryDialog(Allocator&, const OpenDirectoryDialogArgs& args,
                                     String& directory) noexcept {
    directory.Clear();
    Request request;
    request.args = &args;
    request.directory = &directory;
    if (auto ran = RunModalOnMainThread("open directory", &ShowOnMainThread, &request); !ran) {
        return Result<bool>::Failure(ran.Error());
    }

    return rocks::Move(request.result);
}

} // namespace rocks::desktop_dialogs
