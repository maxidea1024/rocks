#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

// 변환 행의 배치와 칸이다(Docs/Design/IkRig 6.11절).

#include "IkRigState.h"
#include "IkRigTransformRows.h"
#include "Preview/IkRigGoalDrag.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <SkeletonView/TransformSpaceButton.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>

namespace rocks::editor {

namespace ik_rig_transform_row_cells {

constexpr StringView Category = "Transforms";

constexpr TextLiteral CategoryText = Loc("IkRigEditor.Transforms.Category", "Transforms");
constexpr TextLiteral TypeText = Loc("IkRigEditor.Transforms.Type", "Transform Type");
constexpr TextLiteral CurrentText = Loc("IkRigEditor.Transforms.Current", "Current");
constexpr TextLiteral ReferenceText = Loc("IkRigEditor.Transforms.Reference", "Reference");
constexpr TextLiteral CurrentBoneToolTip =
    Loc("IkRigEditor.Transforms.CurrentBoneToolTip", "The current transform of the bone");
constexpr TextLiteral ReferenceBoneToolTip =
    Loc("IkRigEditor.Transforms.ReferenceBoneToolTip", "The reference transform of the bone");
constexpr TextLiteral CurrentGoalToolTip =
    Loc("IkRigEditor.Transforms.CurrentGoalToolTip", "The current transform of the goal");
constexpr TextLiteral ReferenceGoalToolTip =
    Loc("IkRigEditor.Transforms.ReferenceGoalToolTip", "The reference transform of the goal");

// ui::TransformRow의 차례다.
constexpr StringView RowTags[ui::TransformRowCount] = {"Location", "Rotation", "Scale"};
constexpr TextLiteral RowTexts[ui::TransformRowCount] = {
    Loc("IkRigEditor.Transforms.Location", "Location"),
    Loc("IkRigEditor.Transforms.Rotation", "Rotation"),
    Loc("IkRigEditor.Transforms.Scale", "Scale")};

Text PoseText(IkRigTransformRows::Pose pose) noexcept {
    return pose == IkRigTransformRows::Pose::Current ? Text(CurrentText) : Text(ReferenceText);
}

Text PoseToolTip(IkRigTransformRows::Kind kind, IkRigTransformRows::Pose pose) noexcept {
    const bool isCurrent = pose == IkRigTransformRows::Pose::Current;
    if (kind == IkRigTransformRows::Kind::Goals) {
        return isCurrent ? Text(CurrentGoalToolTip) : Text(ReferenceGoalToolTip);
    }

    return isCurrent ? Text(CurrentBoneToolTip) : Text(ReferenceBoneToolTip);
}

} // namespace ik_rig_transform_row_cells

// ---- 배치 ----

Result<void> IkRigTransformRows::AddRows(InspectorLayoutBuilder& layout, Kind kind,
                                         Names names) noexcept {
    using namespace ik_rig_transform_row_cells;
    if (args_.state == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!names || names->IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Clear();
    kind_ = kind;
    names_ = Move(names);
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();

    InspectorCustomRow choice;
    choice.tag = "TransformType";
    choice.name = Text(TypeText);
    choice.filterText = Text(TypeText);
    choice.makeValue =
        InspectorRowFactory::CreateLambda([weak = WeakFromThis()](Allocator& allocator) noexcept {
            const SharedPtr<IkRigTransformRows> self = weak.Lock();
            return self ? self->MakePoseChoice(allocator)
                        : ElementResult::Failure(ErrorCode::NotReady);
        });
    Result<void> done =
        layout.EditCategory(Category, InspectorCategoryPriority::TypeSpecific, Text(CategoryText));
    done = done ? layout.AddCustomRow(Category, Move(choice)) : Move(done);
    for (const Pose pose : {Pose::Current, Pose::Reference}) {
        if (done && IsShown(pose)) {
            done = AddPose(layout, pose);
        }
    }

    return done;
}

Result<void> IkRigTransformRows::AddPose(InspectorLayoutBuilder& layout, Pose pose) noexcept {
    using namespace ik_rig_transform_row_cells;
    InspectorCustomRow rows[ui::TransformRowCount];
    for (usize slot = 0; slot < ui::TransformRowCount; ++slot) {
        rows[slot] = MakeRow(pose, static_cast<ui::TransformRow>(slot));
    }

    const WeakPtr<IkRigTransformRows> weak = WeakFromThis();
    InspectorCustomGroup group;
    group.tag = pose == Pose::Current ? "Current" : "Reference";
    group.name = PoseText(pose);
    group.filterText = PoseText(pose);
    group.toolTip = PoseToolTip(kind_, pose);
    group.rows = rows;
    group.copy = Delegate<void()>::CreateLambda([weak, pose]() noexcept {
        if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
            self->Copy(pose, {});
        }
    });
    if (pose == Pose::Current && kind_ == Kind::Goals) {
        group.paste = Delegate<void()>::CreateLambda([weak]() noexcept {
            if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
                self->Paste({});
            }
        });
        group.canPaste = Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<IkRigTransformRows> self = weak.Lock();
            return self && self->CanEdit();
        });
    }

    return layout.AddCustomGroup(Category, Move(group));
}

InspectorCustomRow IkRigTransformRows::MakeRow(Pose pose, ui::TransformRow row) noexcept {
    using namespace ik_rig_transform_row_cells;
    const WeakPtr<IkRigTransformRows> weak = WeakFromThis();
    const usize slot = static_cast<usize>(row);
    InspectorCustomRow made;
    made.tag = RowTags[slot];
    made.name = Text(RowTexts[slot]);
    made.filterText = Text(RowTexts[slot]);
    made.toolTip = PoseToolTip(kind_, pose);
    made.makeValue =
        InspectorRowFactory::CreateLambda([weak, pose, row](Allocator& allocator) noexcept {
            const SharedPtr<IkRigTransformRows> self = weak.Lock();
            return self ? self->MakeValue(allocator, pose, row)
                        : ElementResult::Failure(ErrorCode::NotReady);
        });
    made.copy = Delegate<void()>::CreateLambda([weak, pose, row]() noexcept {
        if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
            self->Copy(pose, row);
        }
    });
    if (kind_ == Kind::Bones) {
        made.makeNameExtension =
            InspectorRowFactory::CreateLambda([weak, pose, row](Allocator& allocator) noexcept {
                const SharedPtr<IkRigTransformRows> self = weak.Lock();
                return self ? self->MakeSpace(allocator, pose, row)
                            : ElementResult::Failure(ErrorCode::NotReady);
            });
        return made;
    }

    if (pose == Pose::Reference || row == ui::TransformRow::Scale) {
        return made;
    }

    const auto canEdit = [weak]() noexcept {
        const SharedPtr<IkRigTransformRows> self = weak.Lock();
        return self && self->CanEdit();
    };
    made.paste = Delegate<void()>::CreateLambda([weak, row]() noexcept {
        if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
            self->Paste(row);
        }
    });
    made.canPaste = Delegate<bool()>::CreateLambda(canEdit);
    made.reset = Delegate<void()>::CreateLambda([weak, row]() noexcept {
        if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
            self->Reset(row);
        }
    });
    made.resetVisible = Delegate<bool()>::CreateLambda([weak, row]() noexcept {
        const SharedPtr<IkRigTransformRows> self = weak.Lock();
        return self && self->CanEdit() && self->IsEdited(row);
    });
    return made;
}

// ---- 보일 자세 ----

IkRigTransformRows::ElementResult
IkRigTransformRows::MakePoseChoice(Allocator& allocator) noexcept {
    using namespace ik_rig_transform_row_cells;
    auto control = SharedPtr<ui::SegmentedControl>::TryMake(allocator, allocator, rowUi_.shaper);
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!control || !line) {
        return ElementResult::Failure(!control ? control.Error() : line.Error());
    }

    const ui::SegmentOption options[PoseCount] = {{.value = static_cast<uint64>(Pose::Current),
                                                   .text = PoseText(Pose::Current),
                                                   .toolTip = PoseToolTip(kind_, Pose::Current)},
                                                  {.value = static_cast<uint64>(Pose::Reference),
                                                   .text = PoseText(Pose::Reference),
                                                   .toolTip = PoseToolTip(kind_, Pose::Reference)}};
    uint64 initial[PoseCount];
    usize count = 0;
    for (const Pose pose : {Pose::Current, Pose::Reference}) {
        if (IsShown(pose)) {
            initial[count++] = static_cast<uint64>(pose);
        }
    }

    auto ready = control.Value()->Initialize({.options = options,
                                              .multiSelect = true,
                                              .initial = Span<const uint64>(initial, count),
                                              .fontSize = InspectorValueFontSize});
    // 칸의 폭을 채우지 않고 왼쪽에 제 폭으로 선다.
    ready =
        ready ? line.Value()->TryAddSlot(control.Value(), {.alignment = ui::StackAlignment::Center})
              : Move(ready);
    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    control.Value()->SetOnValuesChanged(Delegate<void(Span<const uint64>)>::CreateLambda(
        [weak = WeakFromThis()](Span<const uint64> values) noexcept {
            if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
                self->HandlePoses(values);
            }
        }));
    choice_ = WeakPtr<ui::SegmentedControl>(control.Value());
    return ElementResult::Success(Move(line.Value()));
}

void IkRigTransformRows::HandlePoses(Span<const uint64> values) noexcept {
    bool next[PoseCount] = {};
    for (const uint64 value : values) {
        if (value < PoseCount) {
            next[value] = true;
        }
    }

    bool isChanged = false;
    for (usize index = 0; index < PoseCount; ++index) {
        isChanged = isChanged || shownPoses_[index] != next[index];
        shownPoses_[index] = next[index];
    }

    if (isChanged) {
        // 끄던 칸이 사라질 수 있다.
        DropDrag();
        refresh_.Request();
    }
}

// ---- 값 ----

IkRigTransformRows::ElementResult IkRigTransformRows::MakeValue(Allocator& allocator, Pose pose,
                                                                ui::TransformRow row) noexcept {
    auto box = SharedPtr<ui::TransformRowValue>::TryMake(allocator, allocator, rowUi_.shaper,
                                                         rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    const bool canEdit =
        kind_ == Kind::Goals && pose == Pose::Current && row != ui::TransformRow::Scale;
    // 여러 목표를 함께 끌면 모두 한 자리에 모인다. 그때는 글로만 고친다.
    const bool isSingle = names_ && names_->Size() == 1;
    if (auto ready = box.Value()->Initialize(row, {.fontSize = InspectorValueFontSize,
                                                   .allowSpin = canEdit && isSingle,
                                                   .fillWidth = true,
                                                   .embedScaleLock = false,
                                                   .constrainScale = false});
        !ready) {
        return ElementResult::Failure(ready.Error());
    }

    if (canEdit) {
        const WeakPtr<IkRigTransformRows> weak = WeakFromThis();
        box.Value()->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
            [weak, names = names_](uint32, double value) noexcept {
                if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
                    self->DragComponent(names, value);
                }
            }));
        box.Value()->SetOnComponentCommitted(
            Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
                [weak, names = names_, row](uint32 component, double value,
                                            ui::SpinCommitReason reason) noexcept {
                    if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
                        self->CommitComponent(names, row, component, value, reason);
                    }
                }));
        box.Value()->SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
            [weak, names = names_, row](uint32 component) noexcept {
                if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
                    self->BeginDrag(names, row, component);
                }
            }));
        box.Value()->SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
            [weak, names = names_](uint32, double) noexcept {
                if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
                    self->EndDrag(names);
                }
            }));
    } else {
        box.Value()->SetEnabled(false);
    }

    Cell& cell = CellOf(pose, row);
    cell.box = WeakPtr<ui::TransformRowValue>(box.Value());
    for (bool& isShown : cell.isShown) {
        isShown = false;
    }

    // 만든 프레임에 바로 보인다.
    Update();
    return ElementResult::Success(Move(box.Value()));
}

// ---- 부모에서 본 값과 메시 공간의 값 ----

IkRigTransformRows::ElementResult IkRigTransformRows::MakeSpace(Allocator& allocator, Pose pose,
                                                                ui::TransformRow row) noexcept {
    auto made = MakeTransformSpaceButton(
        allocator, rowUi_.shaper, row, IsWorld(pose, row),
        Delegate<void()>::CreateLambda([weak = WeakFromThis(), pose, row]() noexcept {
            if (const SharedPtr<IkRigTransformRows> self = weak.Lock()) {
                self->HandleSpace(pose, row);
            }
        }));
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    Cell& cell = CellOf(pose, row);
    cell.space = WeakPtr<ui::Button>(made.Value().button);
    cell.spaceIcon = WeakPtr<ui::Frame>(made.Value().icon);
    return ElementResult::Success(Move(made.Value().button));
}

void IkRigTransformRows::HandleSpace(Pose pose, ui::TransformRow row) noexcept {
    const SharedPtr<ui::Button> button = SpaceButton(pose, row);
    const bool isWhole = button && IsWholeTransformClick(*button);
    const bool isWorld = !IsWorld(pose, row);
    for (usize slot = 0; slot < ui::TransformRowCount; ++slot) {
        const auto next = static_cast<ui::TransformRow>(slot);
        if (!isWhole && next != row) {
            continue;
        }

        isWorld_[static_cast<usize>(pose)][slot] = isWorld;
        if (const SharedPtr<ui::Frame> icon = CellOf(pose, next).spaceIcon.Lock()) {
            Warn(ShowTransformSpace(*icon, isWorld), "be shown");
        }
    }

    Update();
}

// ---- 시험 ----

SharedPtr<ui::SegmentedControl> IkRigTransformRows::PoseChoice() const noexcept {
    return choice_.Lock();
}

SharedPtr<ui::TransformRowValue> IkRigTransformRows::ValueBox(Pose pose,
                                                              ui::TransformRow row) const noexcept {
    return CellOf(pose, row).box.Lock();
}

SharedPtr<ui::Button> IkRigTransformRows::SpaceButton(Pose pose,
                                                      ui::TransformRow row) const noexcept {
    return CellOf(pose, row).space.Lock();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
