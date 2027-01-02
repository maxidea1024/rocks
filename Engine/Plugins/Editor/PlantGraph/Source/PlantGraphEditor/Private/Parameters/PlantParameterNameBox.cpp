#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantParameterNameBox.h"

#include "../PlantGraphEditorLog.h"
#include "PlantParametersLayout.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::plant {

namespace {

void WarnNameBox(const Result<void>& done) noexcept {
    if (!done) {
        Log::Warning(LogPlantGraphEditor, "The name of a parameter could not be shown ({Error})",
                     ErrorCodeName(done.Error()));
    }
}

// 글이 받는 이름인지다. 아니면 까닭을 보인다.
bool VerifyName(ui::EditableTextBox& box, const PlantParametersLayout& layout, const Guid& id,
                StringView text) noexcept {
    Text problem;
    const bool isValid = layout.CanRename(id, text, problem);
    WarnNameBox(box.SetError(problem));
    return isValid;
}

} // namespace

Result<SharedPtr<ui::Element>>
MakePlantParameterNameBox(Allocator& allocator, const editor::InspectorRowUi& ui,
                          const SharedPtr<PlantParametersLayout>& layout,
                          const Guid& parameter) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto made = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, ui.shaper,
                                                        ui.platform, false);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize({}, ui.fontSize); !ready) {
        return Made::Failure(ready.Error());
    }

    const String name = layout->NameOf(parameter);
    ui::EditableTextBox* const box = made.Value().Get();
    ui::EditableText& editor = box->Editor();
    if (auto shown = editor.SetText(name.View()); !shown) {
        return Made::Failure(shown.Error());
    }

    editor.SetRevertText(name.View());
    editor.SetRevertTextOnEscape(true);
    editor.SetReadOnly(!layout->CanEdit());
    // 처리기는 칸이 쥐므로 칸보다 오래 살지 않는다.
    const WeakPtr<PlantParametersLayout> weak(layout);
    editor.SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([weak, box, parameter](StringView text) noexcept {
            const SharedPtr<PlantParametersLayout> self = weak.Lock();
            if (self && box->Editor().IsFocused()) {
                (void)VerifyName(*box, *self, parameter, text);
            }
        }));
    editor.SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
        [weak, box, parameter](StringView text, ui::TextCommitReason reason) noexcept {
            const SharedPtr<PlantParametersLayout> self = weak.Lock();
            if (!self) {
                return;
            }

            if (reason != ui::TextCommitReason::Cleared &&
                VerifyName(*box, *self, parameter, text)) {
                self->Rename(parameter, text);
            } else if (reason == ui::TextCommitReason::Enter) {
                // 고쳐 쓸 수 있게 친 글과 까닭을 남긴다.
                return;
            }

            const String shown = self->NameOf(parameter);
            WarnNameBox(box->Editor().SetText(shown.View()));
            WarnNameBox(box->SetError(Text()));
            box->Editor().SetRevertText(shown.View());
        }));
    return Made::Success(SharedPtr<ui::Element>(made.Value()));
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
