#include <Core/Diagnostics/Log.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/DragDecorator.h>

namespace rocks::editor {

namespace {

// 판정의 장식 아이콘이다(받음 확인·거부 금지, 판정 없음은 아이콘 없음).
Optional<ui::VectorImageKey> EditorDragVerdictIcon(ui::DragOverReply verdict) noexcept {
    switch (verdict) {
    case ui::DragOverReply::Accept:
        return ui::icons::MenuCheck;
    case ui::DragOverReply::Reject:
        return ui::icons::CloseSmall;
    case ui::DragOverReply::Unhandled:
        break;
    }

    return {};
}

bool SameHint(const Optional<Text>& a, const Optional<Text>& b) noexcept {
    if (a.HasValue() != b.HasValue()) {
        return false;
    }

    return !a.HasValue() || a.Value().IsIdentical(b.Value());
}

} // namespace

EditorDragOperation::EditorDragOperation(SharedPtr<ui::TextShaper> shaper) noexcept
    : shaper_(Move(shaper)) {
}

EditorDragOperation::~EditorDragOperation() noexcept = default;

void EditorDragOperation::SetLabel(Text label) noexcept {
    label_ = Move(label);
    UpdateDecorator();
}

const Text& EditorDragOperation::ShownText() const noexcept {
    return hint_.HasValue() ? hint_.Value() : label_;
}

void EditorDragOperation::SetVerdict(ui::DragOverReply verdict, Optional<Text> hint) noexcept {
    if (verdict_ == verdict && SameHint(hint_, hint)) {
        return;
    }

    verdict_ = verdict;
    hint_ = Move(hint);
    UpdateDecorator();
}

void EditorDragOperation::UpdateDecorator() noexcept {
    auto decorator = decorator_.Lock();
    if (!decorator) {
        return;
    }

    auto updated = decorator->SetIcon(EditorDragVerdictIcon(verdict_));
    if (updated) {
        updated = decorator->SetText(ShownText());
    }

    if (!updated) {
        Log::Warning(LogEditorFramework, "The drag decorator could not be changed ({Error})",
                     ErrorCodeName(updated.Error()));
    }
}

Result<SharedPtr<ui::Element>> EditorDragOperation::MakeDecorator(Allocator& allocator) noexcept {
    auto decorator = SharedPtr<ui::DragDecorator>::TryMake(allocator, allocator, shaper_);
    if (!decorator) {
        return Result<SharedPtr<ui::Element>>::Failure(decorator.Error());
    }

    if (auto ready = decorator.Value()->Initialize({.text = ShownText().Clone(),
                                                    .icon = EditorDragVerdictIcon(verdict_),
                                                    .fontSize = ui::NormalFontSize});
        !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    decorator_ = decorator.Value();
    return Result<SharedPtr<ui::Element>>::Success(decorator.Value());
}

} // namespace rocks::editor
