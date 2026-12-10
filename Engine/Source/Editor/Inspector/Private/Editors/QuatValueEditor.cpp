#include "../InspectorLog.h"
#include "DefaultValueEditors.h"
#include "InspectorQuatEuler.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/RotatorInputBox.h>

namespace rocks::editor {

namespace {

// quaternion 행 편집 상태다(값 칸 콜백이 쥔다). kind는 멤버 값 종류(Quat Float32·Quatd Float64)다.
struct QuatEdit {
    FieldHandle handle;
    ValueKind kind = ValueKind::Opaque;
    // 콜백의 임시 값 allocator다(행 allocator — 행이 콜백보다 오래 산다).
    Allocator* allocator = nullptr;
};

Result<void> ShowQuat(ui::RotatorInputBox& box, const FieldHandle& handle,
                      Allocator& allocator) noexcept {
    auto euler = ReadInspectorQuatEuler(handle, allocator);
    if (!euler) {
        // 칸은 비우고(읽지 못한 값을 0으로 보이지 않는다) 오류를 돌려준다.
        for (uint32 component = 0; component < ui::RotatorComponentCount; ++component) {
            (void)box.SetComponent(component, {});
        }

        return Result<void>::Failure(euler.Error());
    }

    if (euler.Value()) {
        return box.SetRotator(*euler.Value());
    }

    for (uint32 component = 0; component < ui::RotatorComponentCount; ++component) {
        if (auto cleared = box.SetComponent(component, {}); !cleared) {
            return cleared;
        }
    }

    return Result<void>::Success();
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
    const FieldSchema* first = args.handle.Child(InspectorQuatMembers[0]).Field();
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
    edit.Value()->kind = first->value.kind;
    edit.Value()->allocator = &args.allocator;
    auto made = SharedPtr<ui::RotatorInputBox>::TryMake(args.allocator, args.allocator,
                                                        args.ui.shaper, args.ui.platform);
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    // UE FQuat 행처럼 Euler로 보인다. 성분 하나의 끌기가 멤버 넷을 바꾸므로 끌기는 ST6d까지 끈다
    // (입력만 — 29장 ST6b3a 세부 4).
    ui::RotatorInputBox& box = *made.Value();
    auto ready = box.Initialize(args.ui.fontSize, ui::RotatorInputOptions{.colorAxisLabels = true,
                                                                          .allowSpin = false,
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

    const SharedPtr<QuatEdit> state = edit.Value();
    ui::RotatorInputBox* const shown = &box;
    // 다른 성분이 대상마다 다르면 회전을 이룰 수 없다 — 쓰지 않고 알린다(대상마다 따로 합치기는
    // 후속 — 29.7절). 콜백은 상자가 쥐므로 상자 주소는 콜백 동안 유효하다.
    box.SetOnComponentCommitted(Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
        [state, shown](uint32, double, ui::SpinCommitReason) noexcept {
            if (shown->GetRotator()) {
                return;
            }

            Log::Warning(LogInspector,
                         "The Inspector cannot yet edit one angle of rotations that differ "
                         "between the selected objects; the edit is dropped");
            (void)ShowQuat(*shown, state->handle, *state->allocator);
        }));
    box.SetOnRotatorCommitted(
        Delegate<void(const Rotator<double>&, ui::SpinCommitReason)>::CreateLambda(
            [state](const Rotator<double>& rotator, ui::SpinCommitReason) noexcept {
                auto set = SubmitInspectorQuatEuler(state->handle, state->kind, rotator,
                                                    *state->allocator);
                if (!set) {
                    WarnHandleError(state->handle, "edit", set.Error());
                }
            }));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = made.Value(), .sync = InspectorValueSync::CreateStatic(&SyncQuat)});
}

} // namespace rocks::editor
