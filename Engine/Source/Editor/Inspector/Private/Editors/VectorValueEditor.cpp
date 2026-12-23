#include "DefaultValueEditors.h"
#include "InspectorComponentEdits.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/VectorInputBox.h>

namespace rocks::editor {

namespace {

// 벡터 성분 멤버 이름이다(성분 번호 순서 — Core 벡터 미러의 x·y·z·w).
constexpr StringView VectorMembers[ui::MaxVectorComponents] = {"x", "y", "z", "w"};

// struct 행의 앞에서부터 이어진 벡터 멤버 수다.
uint32 VectorComponentCount(const FieldHandle& handle) noexcept {
    uint32 count = 0;
    while (count < ui::MaxVectorComponents && handle.Child(VectorMembers[count]).IsValid()) {
        ++count;
    }

    return count;
}

// 성분마다 멤버를 다시 읽는다(다르면 그 성분만 "Multiple Values").
Result<void> ShowVector(ui::VectorInputBox& box, const FieldHandle& handle,
                        Allocator& allocator) noexcept {
    for (uint32 component = 0; component < box.ComponentCount(); ++component) {
        auto shown = box.SetComponent(
            component, ReadMemberNumber(handle, VectorMembers[component], allocator));
        if (!shown) {
            return shown;
        }
    }

    return Result<void>::Success();
}

Result<void> SyncVector(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* box = ui::ElementCast<ui::VectorInputBox>(&element);
    if (box == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return ShowVector(*box, args.handle, args.allocator);
}

} // namespace

Result<InspectorValueCell> MakeVectorValue(const InspectorValueArgs& args) noexcept {
    const uint32 count = VectorComponentCount(args.handle);
    if (count < ui::MinVectorComponents) {
        return Result<InspectorValueCell>::Failure(ErrorCode::TypeMismatch);
    }

    auto edits = SharedPtr<InspectorComponentEdits>::TryMake(args.allocator);
    if (!edits) {
        return Result<InspectorValueCell>::Failure(edits.Error());
    }

    if (auto bound = edits.Value()->Bind(args.handle, Span<const StringView>(VectorMembers, count),
                                         args.allocator);
        !bound) {
        return Result<InspectorValueCell>::Failure(bound.Error());
    }

    auto made = SharedPtr<ui::VectorInputBox>::TryMake(args.allocator, args.allocator,
                                                       args.ui.shaper, args.ui.platform);
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    // UE 디테일 패널 벡터 행과 같다(축 색 레이블, 끌기 — FMathStructCustomization).
    ui::VectorInputBox& box = *made.Value();
    auto ready = box.Initialize(args.ui.fontSize, ui::VectorInputOptions{.componentCount = count,
                                                                         .allowSpin = true,
                                                                         .colorAxisLabels = true,
                                                                         .swizzle = {0, 1, 2, 3},
                                                                         .displayToggle = false});
    if (ready) {
        ready = box.SetNumericKind(NumericKindOf(edits.Value()->components[0].kind));
    }

    // struct 필드의 범위·끌기 범위·Step과 Units는 모든 성분에 적용된다(29장 ST6c1 세부 6·ST6d8b —
    // 원소 행은 컨테이너 필드 메타).
    if (ready) {
        ready = ApplyNumberLimits(
            box, NumberLimitsOf(args.handle, edits.Value()->components[0].kind, args.allocator));
    }

    if (ready) {
        ready = box.SetUnits(FieldUnitOptions(args.handle.Field()));
    }

    if (ready) {
        ready = ShowVector(box, args.handle, args.allocator);
    }

    if (!ready) {
        return Result<InspectorValueCell>::Failure(ready.Error());
    }

    const SharedPtr<InspectorComponentEdits> state = edits.Value();
    box.SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
        [state](uint32 component) noexcept { state->BeginDrag(component); }));
    box.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [state](uint32 component, double number) noexcept { state->Changed(component, number); }));
    box.SetOnComponentCommitted(Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
        [state](uint32 component, double number, ui::SpinCommitReason) noexcept {
            state->Committed(component, number);
        }));
    box.SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [state](uint32 component, double number) noexcept { state->DragEnd(component, number); }));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = made.Value(), .sync = InspectorValueSync::CreateStatic(&SyncVector)});
}

} // namespace rocks::editor
