#include "../DesktopDialogsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <DesktopDialogs/OpenFileDialog.h>

// 대화상자가 아직 없는 플랫폼이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55 — Mac
// NSOpenPanel·Linux portal은 23.7절 후속).
namespace rocks::desktop_dialogs {

namespace {

// 필터 문자열을 만들 builder의 inline 크기다.
constexpr usize FilterTextInline = 256;

} // namespace

Result<bool> ShowOpenFileDialog(Allocator& allocator, const OpenFileDialogArgs& args,
                                Array<String>& paths) noexcept {
    paths.Clear();
    // 잘못된 필터는 대화상자가 없어도 InvalidArgument다(계약이 플랫폼마다 같다 — 23장 STD55 개정
    // 6).
    for (const FileDialogFilter& filter : args.filters) {
        StringBuilder<FilterTextInline> label(allocator);
        if (auto made = AppendFileDialogLabel(filter, label); !made) {
            return Result<bool>::Failure(made.Error());
        }
    }

    Log::Warning(LogDesktopDialogs, "The open file dialog is not available on this platform yet");
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::desktop_dialogs
