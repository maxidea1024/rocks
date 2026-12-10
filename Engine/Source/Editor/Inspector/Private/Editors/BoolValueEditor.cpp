#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/CheckBox.h>

namespace rocks::editor {

namespace {

// 행 값의 체크 상태다(다르거나 읽지 못하면 미정).
ui::CheckState ReadState(const InspectorValueArgs& args) noexcept {
    if (args.item.undetermined) {
        return ui::CheckState::Indeterminate;
    }

    FieldValue value(args.allocator);
    if (auto read = args.handle.Read(value); !read) {
        return ui::CheckState::Indeterminate;
    }

    return value.boolean ? ui::CheckState::Checked : ui::CheckState::Unchecked;
}

// SetState는 변경 사건을 내지 않는다(사용자 누름만 낸다).
Result<void> SyncBool(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* check = ui::ElementCast<ui::CheckBox>(&element);
    if (check == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return check->SetState(ReadState(args));
}

} // namespace

Result<InspectorValueCell> MakeBoolValue(const InspectorValueArgs& args) noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(args.allocator, args.allocator);
    if (!check) {
        return Result<InspectorValueCell>::Failure(check.Error());
    }

    if (auto set = check.Value()->SetState(ReadState(args)); !set) {
        return Result<InspectorValueCell>::Failure(set.Error());
    }

    // 미정에서 누르면 켬이다(UE SPropertyEditorBool — 체크 상자 미정 → Checked).
    const FieldHandle handle = args.handle;
    Allocator* allocator = &args.allocator;
    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [handle, allocator](ui::CheckState changed) noexcept {
            FieldValue value(*allocator);
            value.kind = ValueKind::Bool;
            value.boolean = changed != ui::CheckState::Unchecked;
            SubmitValue(handle, value);
        }));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = check.Value(), .sync = InspectorValueSync::CreateStatic(&SyncBool)});
}

} // namespace rocks::editor
