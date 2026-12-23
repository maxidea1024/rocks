#include "DefaultValueEditors.h"
#include "InspectorComponentEdits.h"
#include "ValueEditorSupport.h"

#include <ToolElements/Inputs/TransformRowValue.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>

namespace rocks::editor {

namespace {

// 배율 칸 성분 멤버 이름이다(성분 번호 순서 — x·y·z).
constexpr StringView ScaleMembers[ui::TransformComponentCount] = {"x", "y", "z"};

// 성분마다 멤버를 다시 읽고(다르면 그 성분만 "Multiple Values", skip 성분은 그대로) 잠금을 설정에
// 맞춘다.
Result<void> ShowScale(ui::TransformRowValue& value, const FieldHandle& handle,
                       const InspectorPreferences* preferences, Allocator& allocator,
                       Optional<uint32> skip) noexcept {
    for (uint32 component = 0; component < ui::TransformComponentCount; ++component) {
        if (skip && *skip == component) {
            continue;
        }

        auto shown = value.SetComponent(
            component, ReadMemberNumber(handle, ScaleMembers[component], allocator));
        if (!shown) {
            return shown;
        }
    }

    if (preferences != nullptr) {
        return value.SetPreserveScaleRatio(preferences->Values().preserveScaleRatio);
    }

    return Result<void>::Success();
}

// 배율 칸 편집 상태다(값 칸 콜백이 쥔다). 성분 쓰기는 멤버 handle로 가고(잠금이면 원본이 대상마다
// 다른 멤버를 비율로 맞춘다 — 29장 ST6d2c2), 쓴 뒤 다른 성분을 다시 읽어 보인다(초점을 가진 칸은
// 다시 보이기가 건너뛴다).
struct ScaleEdit {
    InspectorComponentEdits edits;
    FieldHandle handle;
    InspectorPreferences* preferences = nullptr;
    // 콜백의 임시 값 allocator다(행 allocator — 행이 콜백보다 오래 산다).
    Allocator* allocator = nullptr;
    // 이 상태를 쥔 값 칸이다(콜백은 칸이 살아 있을 때만 온다).
    ui::TransformRowValue* value = nullptr;

    void Refresh(uint32 component) noexcept {
        if (value == nullptr) {
            return;
        }

        if (auto shown = ShowScale(*value, handle, preferences, *allocator, component); !shown) {
            WarnHandleError(handle, "show", shown.Error());
        }
    }
};

} // namespace

Result<InspectorValueCell> MakeScaleValue(const InspectorValueArgs& args,
                                          InspectorPreferences* preferences) noexcept {
    auto edit = SharedPtr<ScaleEdit>::TryMake(args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    if (auto bound = edit.Value()->edits.Bind(
            args.handle, Span<const StringView>(ScaleMembers, ui::TransformComponentCount),
            args.allocator);
        !bound) {
        return Result<InspectorValueCell>::Failure(bound.Error());
    }

    auto made = SharedPtr<ui::TransformRowValue>::TryMake(args.allocator, args.allocator,
                                                          args.ui.shaper, args.ui.platform);
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    // UE FComponentTransformDetails Scale 행이다(잠금 버튼은 이름 칸 — 원본 MakeNameExtension,
    // 비율은 원본이 대상마다 맞추므로 칸의 비율 고정은 끈다).
    ui::TransformRowValue& value = *made.Value();
    auto ready = value.Initialize(ui::TransformRow::Scale,
                                  ui::TransformRowOptions{.fontSize = args.ui.fontSize,
                                                          .colorAxisLabels = true,
                                                          .allowSpin = true,
                                                          .displayLocationUnits = false,
                                                          .fillWidth = true,
                                                          .embedScaleLock = false,
                                                          .constrainScale = false});
    if (ready) {
        ready =
            value.Vector()->SetNumericKind(NumericKindOf(edit.Value()->edits.components[0].kind));
    }

    if (ready) {
        ready = ApplyNumberLimits(
            *value.Vector(),
            NumberLimitsOf(args.handle, edit.Value()->edits.components[0].kind, args.allocator));
    }

    if (ready) {
        ready = value.Vector()->SetUnits(FieldUnitOptions(args.handle.Field()));
    }

    if (ready) {
        ready = ShowScale(value, args.handle, preferences, args.allocator, {});
    }

    if (!ready) {
        return Result<InspectorValueCell>::Failure(ready.Error());
    }

    ScaleEdit& state = *edit.Value();
    state.handle = args.handle;
    state.preferences = preferences;
    state.allocator = &args.allocator;
    state.value = &value;
    const SharedPtr<ScaleEdit> shared = edit.Value();
    value.SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
        [shared](uint32 component) noexcept { shared->edits.BeginDrag(component); }));
    value.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [shared](uint32 component, double number) noexcept {
            shared->edits.Changed(component, number);
            shared->Refresh(component);
        }));
    value.SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [shared](uint32 component, double number, ui::SpinCommitReason) noexcept {
                shared->edits.Committed(component, number);
                shared->Refresh(component);
            }));
    value.SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [shared](uint32 component, double number) noexcept {
            shared->edits.DragEnd(component, number);
            shared->Refresh(component);
        }));
    // 잠금 버튼은 설정을 바꾼다(같은 설정을 쓰는 다른 칸은 다음 다시 보이기에 따른다). 쓰기에
    // 실패하면(InspectorPreferences가 Error를 남겼다) 버튼을 설정 값으로 되돌린다.
    value.SetOnPreserveScaleRatioChanged(
        Delegate<void(bool)>::CreateLambda([preferences, shared](bool preserve) noexcept {
            if (preferences == nullptr || preferences->SetPreserveScaleRatio(preserve)) {
                return;
            }

            if (shared->value != nullptr) {
                (void)shared->value->SetPreserveScaleRatio(
                    preferences->Values().preserveScaleRatio);
            }
        }));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = made.Value(),
        .sync = InspectorValueSync::CreateLambda(
            [preferences](ui::Element& element, const InspectorValueArgs& args) noexcept {
                auto* value = ui::ElementCast<ui::TransformRowValue>(&element);
                if (value == nullptr) {
                    return Result<void>::Failure(ErrorCode::TypeMismatch);
                }

                return ShowScale(*value, args.handle, preferences, args.allocator, {});
            })});
}

} // namespace rocks::editor
