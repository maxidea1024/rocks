#include "../InspectorLog.h"
#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/RotatorInputBox.h>

namespace rocks::editor {

namespace {

// 회전 칸 성분 번호는 회전 축 순서와 같다(UE X Roll·Y Pitch·Z Yaw).
static_assert(ui::RotatorRollComponent == static_cast<uint32>(InspectorRotationAxis::Roll) &&
              ui::RotatorPitchComponent == static_cast<uint32>(InspectorRotationAxis::Pitch) &&
              ui::RotatorYawComponent == static_cast<uint32>(InspectorRotationAxis::Yaw));

// quaternion 첫 멤버 도구 이름이다(Core quaternion 미러의 x — 멤버 값 종류를 본다).
constexpr StringView QuatFirstMember = "x";

// quaternion 행 편집 상태다(값 칸 콜백이 쥔다).
struct QuatEdit {
    FieldHandle handle;
    // 콜백의 임시 값 allocator다(행 allocator — 행이 콜백보다 오래 산다).
    Allocator* allocator = nullptr;

    // 성분 칸 사건들이다(29장 ST6d2b — 끌기는 회전 끌기, 확정은 그 축만 대상마다 합친다). 범위 밖
    // 성분 번호는 무시한다(위젯이 성분 수 안의 번호만 낸다).
    void BeginDrag(uint32 component) noexcept {
        if (component >= ui::RotatorComponentCount) {
            return;
        }

        if (auto begun = handle.BeginRotationDrag(); !begun) {
            WarnHandleError(handle, "start dragging", begun.Error());
        }
    }

    void Changed(uint32 component, double degrees) noexcept {
        if (component >= ui::RotatorComponentCount || !handle.IsDragging()) {
            return;
        }

        if (auto updated =
                handle.UpdateRotationDrag(static_cast<InspectorRotationAxis>(component), degrees);
            !updated) {
            WarnHandleError(handle, "drag", updated.Error());
        }
    }

    void Committed(uint32 component, double degrees) noexcept {
        if (component >= ui::RotatorComponentCount) {
            return;
        }

        const auto axis = static_cast<InspectorRotationAxis>(component);
        if (handle.IsDragging()) {
            if (auto ended = handle.CommitRotationDrag(axis, degrees); !ended) {
                WarnHandleError(handle, "finish dragging", ended.Error());
            }

            return;
        }

        if (auto set = handle.SetRotationAxis(axis, degrees); !set) {
            WarnHandleError(handle, "edit", set.Error());
        }
    }

    // 확정 사건이 끌기를 끝내지 못했으면(확정 없는 끝) 여기서 끝낸다(숫자 칸과 같다).
    void DragEnd(uint32 component, double degrees) noexcept {
        if (handle.IsDragging()) {
            Committed(component, degrees);
        }
    }
};

Result<void> ShowQuat(ui::RotatorInputBox& box, const FieldHandle& handle,
                      Allocator& allocator) noexcept {
    static_cast<void>(allocator);
    // 축마다 대상이 모두 같으면 그 각, 다르면 빈 칸("Multiple Values")이다. 칸 번호는
    // InspectorRotationAxis 번호와 같다(X Roll·Y Pitch·Z Yaw).
    Optional<double> axes[InspectorRotationAxisCount];
    auto read = handle.ReadRotationAxes(axes);
    for (uint32 component = 0; component < ui::RotatorComponentCount; ++component) {
        // 읽지 못하면 칸을 비운다(읽지 못한 값을 0으로 보이지 않는다).
        const Optional<double> shown =
            read && component < InspectorRotationAxisCount ? axes[component] : Optional<double>{};
        if (auto set = box.SetComponent(component, shown); !set && read) {
            return set;
        }
    }

    return read;
}

Result<void> SyncQuat(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* box = ui::ElementCast<ui::RotatorInputBox>(&element);
    if (box == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return ShowQuat(*box, args.handle, args.allocator);
}

} // namespace

Result<InspectorValueCell> MakeQuatValue(const InspectorValueArgs& args) noexcept {
    const FieldSchema* first = args.handle.Child(QuatFirstMember).Field();
    if (first == nullptr) {
        return Result<InspectorValueCell>::Failure(ErrorCode::NotFound);
    }

    if (!IsNumericValueKind(first->value.kind)) {
        return Result<InspectorValueCell>::Failure(ErrorCode::TypeMismatch);
    }

    auto edit = SharedPtr<QuatEdit>::TryMake(args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    edit.Value()->handle = args.handle;
    edit.Value()->allocator = &args.allocator;
    auto made = SharedPtr<ui::RotatorInputBox>::TryMake(args.allocator, args.allocator,
                                                        args.ui.shaper, args.ui.platform);
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    // UE FQuat 행처럼 Euler로 보이고 성분을 끈다(회전 끌기 — 29장 ST6d2b).
    ui::RotatorInputBox& box = *made.Value();
    auto ready = box.Initialize(args.ui.fontSize, ui::RotatorInputOptions{.colorAxisLabels = true,
                                                                          .allowSpin = true,
                                                                          .displayToggle = false,
                                                                          .swizzle = {0, 1, 2},
                                                                          .displayUnits = true});
    if (ready) {
        // 보이지 못한 회전(읽기 실패·영 quaternion)은 칸을 비운 채 행을 만들고 알린다.
        if (auto shown = ShowQuat(box, args.handle, args.allocator); !shown) {
            if (shown.Error() == ErrorCode::OutOfMemory) {
                ready = Result<void>::Failure(shown.Error());
            } else {
                Log::Warning(LogInspector,
                             "The Inspector could not show the rotation of {Field} ({Error}); the "
                             "angles stay empty",
                             args.item.persistId, ErrorCodeName(shown.Error()));
            }
        }
    }

    if (!ready) {
        return Result<InspectorValueCell>::Failure(ready.Error());
    }

    // 성분마다 그 축만 대상마다 합친다(대상마다 다른 회전도 축 하나를 고칠 수 있다).
    const SharedPtr<QuatEdit> state = edit.Value();
    box.SetOnBeginSliderMovement(Delegate<void(uint32)>::CreateLambda(
        [state](uint32 component) noexcept { state->BeginDrag(component); }));
    box.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [state](uint32 component, double degrees) noexcept {
            state->Changed(component, degrees);
        }));
    box.SetOnComponentCommitted(Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
        [state](uint32 component, double degrees, ui::SpinCommitReason) noexcept {
            state->Committed(component, degrees);
        }));
    box.SetOnEndSliderMovement(Delegate<void(uint32, double)>::CreateLambda(
        [state](uint32 component, double degrees) noexcept {
            state->DragEnd(component, degrees);
        }));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = made.Value(), .sync = InspectorValueSync::CreateStatic(&SyncQuat)});
}

} // namespace rocks::editor
