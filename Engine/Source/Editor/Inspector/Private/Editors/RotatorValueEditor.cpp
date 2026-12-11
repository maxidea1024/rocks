#include "DefaultValueEditors.h"
#include "InspectorComponentEdits.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/RotatorInputBox.h>

namespace rocks::editor {

namespace {

// 회전 성분 멤버 이름이다(RotatorInputBox 성분 번호 순서 — Roll·Pitch·Yaw).
constexpr StringView RotatorMembers[ui::RotatorComponentCount] = {"roll", "pitch", "yaw"};

Result<void> ShowRotator(ui::RotatorInputBox& box, const FieldHandle& handle,
                         Allocator& allocator) noexcept {
    for (uint32 component = 0; component < ui::RotatorComponentCount; ++component) {
        auto shown = box.SetComponent(
            component, ReadMemberNumber(handle, RotatorMembers[component], allocator));
        if (!shown) {
            return shown;
        }
    }

    return Result<void>::Success();
}

Result<void> SyncRotator(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* box = ui::ElementCast<ui::RotatorInputBox>(&element);
    if (box == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return ShowRotator(*box, args.handle, args.allocator);
}

} // namespace

Result<InspectorValueCell> MakeRotatorValue(const InspectorValueArgs& args) noexcept {
    auto edits = SharedPtr<InspectorComponentEdits>::TryMake(args.allocator);
    if (!edits) {
        return Result<InspectorValueCell>::Failure(edits.Error());
    }

    if (auto bound = edits.Value()->Bind(args.handle, Span<const StringView>(RotatorMembers),
                                         args.allocator);
        !bound) {
        return Result<InspectorValueCell>::Failure(bound.Error());
    }

    auto made = SharedPtr<ui::RotatorInputBox>::TryMake(args.allocator, args.allocator,
                                                        args.ui.shaper, args.ui.platform);
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    // UE 디테일 패널 회전 행과 같다(축 색 막대, 끌기, 도 단위).
    ui::RotatorInputBox& box = *made.Value();
    auto ready = box.Initialize(args.ui.fontSize, ui::RotatorInputOptions{.colorAxisLabels = true,
                                                                          .allowSpin = true,
                                                                          .displayToggle = false,
                                                                          .swizzle = {0, 1, 2},
                                                                          .displayUnits = true});
    if (ready) {
        ready = box.Vector()->SetNumericKind(NumericKindOf(edits.Value()->components[0].kind));
    }

    if (ready) {
        ready = ShowRotator(box, args.handle, args.allocator);
    }

    if (!ready) {
        return Result<InspectorValueCell>::Failure(ready.Error());
    }

    const SharedPtr<InspectorComponentEdits> state = edits.Value();
    box.SetOnBeginSliderMovement(Delegate<void(uint32)>::CreateLambda(
        [state](uint32 component) noexcept { state->BeginDrag(component); }));
    box.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [state](uint32 component, double number) noexcept { state->Changed(component, number); }));
    box.SetOnComponentCommitted(Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
        [state](uint32 component, double number, ui::SpinCommitReason) noexcept {
            state->Committed(component, number);
        }));
    box.SetOnEndSliderMovement(Delegate<void(uint32, double)>::CreateLambda(
        [state](uint32 component, double number) noexcept { state->DragEnd(component, number); }));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = made.Value(), .sync = InspectorValueSync::CreateStatic(&SyncRotator)});
}

} // namespace rocks::editor
