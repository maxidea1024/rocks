#include "FoliageQuestion.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/AppMessageType.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <ToolElements/Dialogs/MessageDialog.h>

namespace rocks {

namespace {

Result<void> OpenFoliageQuestion(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                                 const FoliageQuestion& question,
                                 Delegate<void()>&& accept) noexcept {
    // 람다는 옮기기만 하는 Delegate를 담지 못한다.
    auto kept = SharedPtr<Delegate<void()>>::TryMake(FoliageAllocator(), Move(accept));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(FoliageAllocator(), FoliageAllocator(),
                                                        shaper, clipboard);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    if (auto made = dialog.Value()->Initialize({.type = ui::AppMessageType::YesNo,
                                                .message = question.message.Clone(),
                                                .title = question.title.Clone()});
        !made) {
        return made;
    }

    const auto answered = [call = Move(kept.Value())](ui::AppReturnType pressed) noexcept {
        if (pressed == ui::AppReturnType::Yes) {
            call->ExecuteIfBound();
        }
    };
    return dialog.Value()->Show(from, ui::MessageDialog::ResultCallback::CreateLambda(answered));
}

} // namespace

void AskFoliageQuestion(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                        const FoliageQuestion& question, Delegate<void()>&& accept) noexcept {
    if (auto shown = OpenFoliageQuestion(from, shaper, question, Move(accept)); !shown) {
        Log::Warning(LogFoliageEditor, "A question about the foliage could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
