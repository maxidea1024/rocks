#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

// 본 Details의 칸과 단추다(Docs/Design/MeshEditor 17.13절 3).

#include "SkeletonBonePose.h"
#include "SkeletonBoneRows.h"
#include "SkeletonState.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace skeleton_bone_row_cells_file {

namespace {

constexpr TextLiteral MultipleValuesText =
    Loc("SkeletalMeshEditor.BoneDetails.MultipleValues", "Multiple Values");
constexpr TextLiteral ShowBoneText = Loc("SkeletalMeshEditor.BoneDetails.ShowBone", "Bone");
constexpr TextLiteral ShowBoneToolTip =
    Loc("SkeletalMeshEditor.BoneDetails.ShowBoneToolTip", "The transform of the bone");
constexpr TextLiteral ShowReferenceText =
    Loc("SkeletalMeshEditor.BoneDetails.ShowReference", "Reference");
constexpr TextLiteral ShowReferenceToolTip =
    Loc("SkeletalMeshEditor.BoneDetails.ShowReferenceToolTip",
        "The reference transform of a bone (original)");

// ui::TransformRow의 차례다(UE SAdvancedTransformInputBox의 도움말).
constexpr TextLiteral SpaceToolTips[ui::TransformRowCount] = {
    Loc("SkeletalMeshEditor.BoneDetails.LocationSpaceToolTip",
        "Cycles the Transform Location coordinate system between world and local (relative) "
        "space.\nShift clicking this button affects the whole transform."),
    Loc("SkeletalMeshEditor.BoneDetails.RotationSpaceToolTip",
        "Cycles the Transform Rotation coordinate system between world and local (relative) "
        "space.\nShift clicking this button affects the whole transform."),
    Loc("SkeletalMeshEditor.BoneDetails.ScaleSpaceToolTip",
        "Cycles the Transform Scale coordinate system between world and local (relative) "
        "space.\nShift clicking this button affects the whole transform."),
};
constexpr TextLiteral SpaceName = Loc("SkeletalMeshEditor.BoneDetails.Space", "Coordinate System");

constexpr ui::VectorImageKey LocalIcon = ui::VectorImageKey::FromPath("Viewport/Local");
constexpr ui::VectorImageKey WorldIcon = ui::VectorImageKey::FromPath("Viewport/World");
constexpr Vec2 SpaceIconSize{16.0f, 16.0f};
// 잠금 단추와 공간 단추 사이다.
constexpr float ExtensionGap = 2.0f;

} // namespace

} // namespace skeleton_bone_row_cells_file

using namespace skeleton_bone_row_cells_file;

// ---- 이름 ----

SkeletonBoneRows::ElementResult SkeletonBoneRows::MakeName(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, args_.shaper,
                                                       args_.platform, false);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready = box.Value()->Initialize({}, InspectorValueFontSize); !ready) {
        return ElementResult::Failure(ready.Error());
    }

    box.Value()->Editor().SetReadOnly(true);
    name_ = WeakPtr<ui::EditableTextBox>(box.Value());
    if (auto shown = ShowName(); !shown) {
        return ElementResult::Failure(shown.Error());
    }

    return ElementResult::Success(Move(box.Value()));
}

Result<void> SkeletonBoneRows::ShowName() noexcept {
    const SharedPtr<ui::EditableTextBox> box = name_.Lock();
    if (!box || !args_.state) {
        return Result<void>::Success();
    }

    if (IsSingle()) {
        const SkeletonModel& model = args_.state->Model();
        return box->Editor().SetText(model.TextOf(model.Find(Bones()[0])));
    }

    // 글을 비우고 뜻을 흐린 글로 보인다(소켓 Details와 같다).
    auto cleared = box->Editor().SetText({});
    return cleared ? box->Editor().SetHintText(Text(MultipleValuesText)) : Move(cleared);
}

// ---- 보일 묶음 ----

SkeletonBoneRows::ElementResult SkeletonBoneRows::MakeShown(Allocator& allocator) noexcept {
    auto control = SharedPtr<ui::SegmentedControl>::TryMake(allocator, allocator, args_.shaper);
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!control || !line) {
        return ElementResult::Failure(!control ? control.Error() : line.Error());
    }

    const ui::SegmentOption options[SkeletonBoneTransformCount] = {
        {.value = static_cast<uint64>(SkeletonBoneTransform::Bone),
         .text = Text(ShowBoneText),
         .toolTip = Text(ShowBoneToolTip)},
        {.value = static_cast<uint64>(SkeletonBoneTransform::Reference),
         .text = Text(ShowReferenceText),
         .toolTip = Text(ShowReferenceToolTip)}};
    uint64 initial[SkeletonBoneTransformCount];
    usize count = 0;
    for (const SkeletonBoneTransform transform :
         {SkeletonBoneTransform::Bone, SkeletonBoneTransform::Reference}) {
        if (IsShown(transform)) {
            initial[count++] = static_cast<uint64>(transform);
        }
    }

    auto ready = control.Value()->Initialize({.options = options,
                                              .multiSelect = true,
                                              .initial = Span<const uint64>(initial, count),
                                              .fontSize = InspectorValueFontSize});
    if (ready) {
        // 칸의 폭을 채우지 않고 왼쪽에 제 폭으로 선다.
        ready =
            line.Value()->TryAddSlot(control.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    control.Value()->SetOnValuesChanged(Delegate<void(Span<const uint64>)>::CreateLambda(
        [weak = WeakFromThis()](Span<const uint64> values) noexcept {
            if (const SharedPtr<SkeletonBoneRows> live = weak.Lock()) {
                live->HandleShown(values);
            }
        }));
    shownBox_ = WeakPtr<ui::SegmentedControl>(control.Value());
    return ElementResult::Success(Move(line.Value()));
}

void SkeletonBoneRows::HandleShown(Span<const uint64> values) noexcept {
    bool next[SkeletonBoneTransformCount] = {};
    for (const uint64 value : values) {
        if (value < SkeletonBoneTransformCount) {
            next[value] = true;
        }
    }

    bool changed = false;
    for (usize index = 0; index < SkeletonBoneTransformCount; ++index) {
        changed = changed || shown_[index] != next[index];
        shown_[index] = next[index];
    }

    if (changed) {
        // 끄던 칸이 사라질 수 있다.
        DropDrag(Drag::None);
        args_.onStructureChanged.ExecuteIfBound();
    }
}

// ---- 변환 ----

SkeletonBoneRows::ElementResult SkeletonBoneRows::MakeTransform(Allocator& allocator,
                                                                SkeletonBoneTransform transform,
                                                                ui::TransformRow row) noexcept {
    auto box = SharedPtr<ui::TransformRowValue>::TryMake(allocator, allocator, args_.shaper,
                                                         args_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    // 비율은 본마다 다르므로 자세를 셈하는 쪽이 맞춘다.
    const bool isBone = transform == SkeletonBoneTransform::Bone;
    auto ready = box.Value()->Initialize(row, {.fontSize = InspectorValueFontSize,
                                               .allowSpin = isBone && IsSingle(),
                                               .fillWidth = true,
                                               .embedScaleLock = false,
                                               .constrainScale = false});
    if (ready && isBone && row == ui::TransformRow::Scale) {
        ready = box.Value()->SetPreserveScaleRatio(keepRatio_);
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    cells_[static_cast<usize>(transform)][static_cast<usize>(row)] =
        WeakPtr<ui::TransformRowValue>(box.Value());
    if (isBone) {
        const WeakPtr<SkeletonBoneRows> weak = WeakFromThis();
        box.Value()->SetOnPreserveScaleRatioChanged(
            Delegate<void(bool)>::CreateLambda([weak](bool keep) noexcept {
                if (const SharedPtr<SkeletonBoneRows> live = weak.Lock()) {
                    live->keepRatio_ = keep;
                }
            }));
        box.Value()->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
            [weak, bones = bones_](uint32 component, double value) noexcept {
                if (const SharedPtr<SkeletonBoneRows> live = weak.Lock()) {
                    live->DragComponent(bones, component, value);
                }
            }));
        box.Value()->SetOnComponentCommitted(
            Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
                [weak, bones = bones_, row](uint32 component, double value,
                                            ui::SpinCommitReason reason) noexcept {
                    if (const SharedPtr<SkeletonBoneRows> live = weak.Lock()) {
                        live->CommitComponent(bones, row, component, value, reason);
                    }
                }));
        box.Value()->SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
            [weak, bones = bones_, row](uint32 component) noexcept {
                if (const SharedPtr<SkeletonBoneRows> live = weak.Lock()) {
                    live->BeginDrag(bones, row, component);
                }
            }));
        box.Value()->SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
            [weak, bones = bones_](uint32, double) noexcept {
                if (const SharedPtr<SkeletonBoneRows> live = weak.Lock()) {
                    live->EndDrag(bones);
                }
            }));
    } else {
        box.Value()->SetEnabled(false);
    }

    if (auto shown = ShowCells(); !shown) {
        return ElementResult::Failure(shown.Error());
    }

    return ElementResult::Success(Move(box.Value()));
}

bool SkeletonBoneRows::IsHeld(ui::TransformRow row, uint32 component) const noexcept {
    // 회전은 각 하나를 끌어도 나머지 각이 다른 표현으로 바뀔 수 있어 행 전체를 둔다.
    return drag_ == Drag::Active && dragRow_ == row &&
           (row == ui::TransformRow::Rotation || dragComponent_ == component);
}

Result<void> SkeletonBoneRows::ShowCells() noexcept {
    for (usize transform = 0; transform < SkeletonBoneTransformCount; ++transform) {
        for (usize slot = 0; slot < ui::TransformRowCount; ++slot) {
            const SharedPtr<ui::TransformRowValue> box = cells_[transform][slot].Lock();
            if (!box) {
                continue;
            }

            const auto& components = values_[transform].rows[slot].Components();
            const bool isBone = transform == static_cast<usize>(SkeletonBoneTransform::Bone);
            for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
                if (isBone && IsHeld(static_cast<ui::TransformRow>(slot), index)) {
                    continue;
                }

                if (auto shown = box->SetComponent(index, components[index]); !shown) {
                    return shown;
                }
            }
        }
    }

    return Result<void>::Success();
}

// ---- local과 world ----

SkeletonBoneRows::ElementResult SkeletonBoneRows::MakeSpaceButton(Allocator& allocator,
                                                                  ui::TransformRow row) noexcept {
    const usize slot = static_cast<usize>(row);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!button || !image || !line) {
        return ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(SpaceIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    spaceIcons_[slot] = WeakPtr<ui::Frame>(image.Value());
    auto ready = ShowSpaceIcon(row);
    if (ready) {
        ready = button.Value()->Construct(
            {.content = image.Value(),
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([weak = WeakFromThis(), row]() noexcept {
                 if (const SharedPtr<SkeletonBoneRows> live = weak.Lock()) {
                     live->HandleSpace(row);
                 }
             })});
    }

    if (ready) {
        ready = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (ready) {
        ready =
            button.Value()->SetAccessibility(Text(SpaceName), {}, ui::AccessibleBehavior::Custom,
                                             ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready =
            ui::SetTextToolTip(*button.Value(), allocator, args_.shaper, Text(SpaceToolTips[slot]));
    }

    if (ready) {
        ready = line.Value()->SetSpacing(ExtensionGap);
    }

    // 격자는 값 칸을 먼저 만든다.
    const SharedPtr<ui::TransformRowValue> box = ValueBox(SkeletonBoneTransform::Bone, row);
    if (const SharedPtr<ui::CheckBox> lock = ready && box && row == ui::TransformRow::Scale
                                                 ? box->ScaleLock()
                                                 : SharedPtr<ui::CheckBox>()) {
        ready = line.Value()->TryAddSlot(lock, {.alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = line.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    spaceButtons_[slot] = WeakPtr<ui::Button>(button.Value());
    return ElementResult::Success(Move(line.Value()));
}

Result<void> SkeletonBoneRows::ShowSpaceIcon(ui::TransformRow row) noexcept {
    const SharedPtr<ui::Frame> icon = spaceIcons_[static_cast<usize>(row)].Lock();
    return icon ? icon->SetStyleBrush(ui::StyleBrush::Svg(IsWorld(row) ? WorldIcon : LocalIcon,
                                                          SpaceIconSize, ui::ThemeSlot::Foreground))
                : Result<void>::Success();
}

void SkeletonBoneRows::HandleSpace(ui::TransformRow row) noexcept {
    const SharedPtr<ui::Button> button = SpaceButton(row);
    const ui::Application* const application = button ? ui::Application::Find(*button) : nullptr;
    bool all = false;
    if (application != nullptr) {
        const uint32 user = button->ActivatingUser();
        all = application->IsShiftDown(user) || application->IsControlDown(user) ||
              application->IsAltDown(user);
    }

    // 끄던 값은 앞의 공간에서 잰 것이다.
    DropDrag(Drag::None);
    const bool world = !IsWorld(row);
    for (usize slot = 0; slot < ui::TransformRowCount; ++slot) {
        const auto next = static_cast<ui::TransformRow>(slot);
        if (all || next == row) {
            world_[slot] = world;
            (void)ShowSpaceIcon(next);
        }
    }

    ShowValues();
}

// ---- 시험 ----

SharedPtr<ui::EditableTextBox> SkeletonBoneRows::NameBox() const noexcept {
    return name_.Lock();
}

SharedPtr<ui::SegmentedControl> SkeletonBoneRows::ShownBox() const noexcept {
    return shownBox_.Lock();
}

SharedPtr<ui::TransformRowValue> SkeletonBoneRows::ValueBox(SkeletonBoneTransform transform,
                                                            ui::TransformRow row) const noexcept {
    return cells_[static_cast<usize>(transform)][static_cast<usize>(row)].Lock();
}

SharedPtr<ui::Button> SkeletonBoneRows::SpaceButton(ui::TransformRow row) const noexcept {
    return spaceButtons_[static_cast<usize>(row)].Lock();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
