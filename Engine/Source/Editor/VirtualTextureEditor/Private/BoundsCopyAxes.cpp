#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsCopyAxes.h"
#include "VirtualTextureEditorLog.h"
#include "VirtualTextureEditorAllocator.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Meta/GeneratedType.h>
#include <Object/EditObjects.h>
#include <World/Editor/BoundsCopyComponent.generated.h>
#include <World/Editor/BoundsCopyComponent.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 실행 취소 메뉴에 보이는 이름이다.
constexpr StringView AxisEditTitles[BoundsCopyAxes::AxisCount] = {
    "Edit Copy X Bounds", "Edit Copy Y Bounds", "Edit Copy Z Bounds"};

bool CopiesAxis(const BoundsCopyComponent& component, usize axis) noexcept {
    const bool copies[] = {component.copyXBounds, component.copyYBounds, component.copyZBounds};
    return copies[axis];
}

} // namespace

ui::CheckState BoundsCopyAxes::Read(World& world, Span<const ObjectHandle> components,
                                    usize axis) noexcept {
    usize checked = 0;
    for (const ObjectHandle component : components) {
        auto copies =
            world.With<BoundsCopyComponent>(component, [axis](BoundsCopyComponent& value) noexcept {
                return Result<bool>::Success(CopiesAxis(value, axis));
            });
        if (!copies) {
            return ui::CheckState::Indeterminate;
        }

        checked += copies.Value() ? 1 : 0;
    }

    if (checked == 0) {
        return ui::CheckState::Unchecked;
    }

    return checked == components.Size() ? ui::CheckState::Checked : ui::CheckState::Indeterminate;
}

Result<void> BoundsCopyAxes::Write(World& world, TransactionHistory& history,
                                   Span<const ObjectHandle> components, usize axis,
                                   bool copies) noexcept {
    PathStep step;
    bool isKnown = false;
    for (const FieldSchema& field : GeneratedType<BoundsCopyComponent>::Schema().fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == FieldNames[axis]) {
            step = PathStep{field.id};
            isKnown = true;
        }
    }

    if (!isKnown) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    TransactionScope scope(history, AxisEditTitles[axis]);
    if (!scope.IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    FieldValue value(VirtualTextureEditorAllocator());
    value.kind = ValueKind::Bool;
    value.boolean = copies;
    auto edited = EditField(world.Objects(), world.Access(), components,
                            PropertyPath{Span<const PathStep>(&step, 1)}, value,
                            EditChangeKind::Committed, EditOrigin::User);
    const ErrorCode error = !edited                      ? edited.Error()
                            : edited.Value().failed != 0 ? edited.Value().firstError
                                                         : ErrorCode::None;
    if (error == ErrorCode::None) {
        return Result<void>::Success();
    }

    if (auto cancelled = scope.Cancel(); !cancelled) {
        Log::Error(LogVirtualTextureEditor,
                   "The failed change of {Field} could not be undone: {Error}", FieldNames[axis],
                   ErrorCodeName(cancelled.Error()));
    }

    return Result<void>::Failure(error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
