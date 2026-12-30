#include "../Common/FileDialogArgsChecks.h"
#include "../DesktopDialogsLog.h"

#include <Core/Diagnostics/Log.h>
#include <DesktopDialogs/SaveFileDialog.h>

// 저장 대화상자가 아직 없는 플랫폼이다(Docs/Design/RocksStrata 27장 STD97 — Mac NSSavePanel·Linux
// portal은 후속).
namespace rocks::desktop_dialogs {

Result<bool> ShowSaveFileDialog(Allocator& allocator, const SaveFileDialogArgs& args,
                                String& path) noexcept {
    path.Clear();
    // 잘못된 인자는 대화상자가 없어도 InvalidArgument다(계약이 플랫폼마다 같다).
    if (auto checked = CheckFileDialogFileName(args.defaultFileName); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    if (auto checked = CheckFileDialogFilters(allocator, args.filters); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    Log::Warning(LogDesktopDialogs, "The save file dialog is not available on this platform yet");
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::desktop_dialogs
