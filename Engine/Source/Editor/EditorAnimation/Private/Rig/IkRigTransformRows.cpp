#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigTransformRows.h"

#include "../EditorAnimationLog.h"
#include "IkRigMesh.h"
#include "IkRigState.h"
#include "Preview/IkRigGoalDrag.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigTemplate.h>
#include <SkeletonView/BoneTransformText.h>
#include <SkeletonView/SharedRowNumbers.h>
#include <ToolElements/Inputs/TransformRowValue.h>

namespace rocks::editor {

namespace ik_rig_transform_rows {

// 이 차이까지는 같은 값이다(UE KINDA_SMALL_NUMBER). 도와 cm에 함께 쓴다.
constexpr double Tolerance = 1.0e-4;

// ui::TransformRow의 차례다.
constexpr StringView SetTitles[ui::TransformRowCount] = {"Set Goal Location", "Set Goal Rotation",
                                                         "Set Goal Scale"};
constexpr StringView ResetTitle = "Reset Goal Transform";
constexpr StringView PasteTitle = "Paste Transform";

double GapOf(ui::TransformRow row, double left, double right) noexcept {
    const double gap = left - right;
    return math::Abs(row == ui::TransformRow::Rotation ? Rotator<double>::NormalizeAxis(gap) : gap);
}

Quatd ToRotation(const TransformRowNumbers& numbers) noexcept {
    // 성분의 차례는 Roll, Pitch, Yaw다.
    return Rotator<double>(numbers.components[1], numbers.components[2], numbers.components[0])
        .ToQuaternion();
}

Quatd UnitOf(const Quatd& rotation) noexcept {
    const auto unit = rotation.TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

// reference에 놓인 목표의 row가 numbers가 되게 한다.
void SetRow(IkRigGoalOffset& offset, const Transform3d& reference, ui::TransformRow row,
            const TransformRowNumbers& numbers) noexcept {
    if (row == ui::TransformRow::Location) {
        offset.position =
            Vec3d(numbers.components[0], numbers.components[1], numbers.components[2]) -
            reference.translation;
    } else if (row == ui::TransformRow::Rotation) {
        offset.rotation = UnitOf(ToRotation(numbers) * reference.rotation.Conjugate());
    }
}

} // namespace ik_rig_transform_rows

IkRigTransformRows::IkRigTransformRows(Allocator& allocator) noexcept
    : allocator_(allocator), targets_(allocator) {
}

IkRigTransformRows::~IkRigTransformRows() noexcept = default;

Result<void> IkRigTransformRows::Start(const StartArgs& args) noexcept {
    if (args.state == nullptr || args.drag == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    return Result<void>::Success();
}

void IkRigTransformRows::SetReadBone(ReadBone&& read) noexcept {
    readBone_ = Move(read);
}

void IkRigTransformRows::Release() noexcept {
    Clear();
    args_ = {};
    readBone_ = {};
    refresh_ = {};
}

void IkRigTransformRows::Clear() noexcept {
    DropDrag();
    names_ = {};
    targets_.Clear();
    readMesh_ = {};
    isRead_ = false;
    choice_ = {};
    for (auto& rows : cells_) {
        for (Cell& cell : rows) {
            cell = {};
        }
    }
}

void IkRigTransformRows::Warn(const Result<void>& done, StringView action) const noexcept {
    if (!done && !hasWarned_) {
        Log::Warning(LogEditorAnimation, "The transforms of the IK rig could not {Action}: {Error}",
                     action, ErrorCodeName(done.Error()));
    }

    // 프레임마다 되풀이하지 않는다.
    hasWarned_ = !done;
}

// ---- 값 ----

Result<void> IkRigTransformRows::ReadTargets(const Array<Name>& names,
                                             Array<Target>& out) const noexcept {
    out.Clear();
    if (args_.state == nullptr) {
        return Result<void>::Success();
    }

    const SharedPtr<const IkRigMesh>& mesh = args_.state->Mesh();
    const SharedPtr<const IkRigTemplate>& rig = args_.state->Template();
    for (const Name name : names) {
        Target target;
        target.name = name;
        Name bone = name;
        if (kind_ == Kind::Goals) {
            const int32 index = rig ? rig->FindGoal(name) : -1;
            if (index < 0) {
                // 지웠거나 이름을 바꾼 목표다.
                continue;
            }

            const IkRigGoal& goal = rig->Goals()[static_cast<usize>(index)];
            bone = goal.bone;
            target.offset.goal = name;
            target.offset.position = goal.preview.positionOffset;
            target.offset.rotation = goal.preview.rotationOffset;
        }

        target.bone = mesh ? mesh->Hierarchy().FindBone(bone) : -1;
        if (auto added = out.TryPushBack(target); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Optional<Transform> IkRigTransformRows::ReadBonePlace(uint32 bone, Pose pose) const noexcept {
    const IkHierarchy& bones = args_.state->Mesh()->Hierarchy();
    if (pose == Pose::Current && readBone_.IsBound()) {
        if (const Optional<Transform> shown = readBone_.Execute(bones.BoneName(bone));
            shown.HasValue()) {
            return shown;
        }
    }

    return bones.ReferenceComponent(bone).ToTransform();
}

Optional<Transform> IkRigTransformRows::ReadPlace(const Target& target, Pose pose,
                                                  bool isWorld) const noexcept {
    if (target.bone < 0 || args_.state == nullptr || !args_.state->Mesh()) {
        return {};
    }

    const IkHierarchy& bones = args_.state->Mesh()->Hierarchy();
    const uint32 bone = static_cast<uint32>(target.bone);
    if (bone >= bones.BoneCount()) {
        return {};
    }

    if (kind_ == Kind::Goals) {
        const Transform3d& reference = bones.ReferenceComponent(bone);
        if (pose == Pose::Reference) {
            return reference.ToTransform();
        }

        const IkRigGoalOffset* const held = args_.drag->Find(target.name);
        const IkRigGoalOffset& offset = held != nullptr ? *held : target.offset;
        return PlaceIkRigGoal(reference, offset.position, offset.rotation).ToTransform();
    }

    const Optional<Transform> place = ReadBonePlace(bone, pose);
    const int32 parent = bones.ParentIndex(bone);
    if (isWorld || parent < 0 || !place.HasValue()) {
        return place;
    }

    const Optional<Transform> frame = ReadBonePlace(static_cast<uint32>(parent), pose);
    if (!frame.HasValue()) {
        return {};
    }

    return place.Value()
        .ToTransform3d()
        .RelativeToDiscardShear(frame.Value().ToTransform3d())
        .ToTransform();
}

bool IkRigTransformRows::ReadFirst(
    Pose pose, TransformRowNumbers (&rows)[ui::TransformRowCount]) const noexcept {
    if (targets_.IsEmpty()) {
        return false;
    }

    for (usize slot = 0; slot < ui::TransformRowCount; ++slot) {
        const auto row = static_cast<ui::TransformRow>(slot);
        const Optional<Transform> place = ReadPlace(targets_[0], pose, IsWorld(pose, row));
        if (!place.HasValue()) {
            return false;
        }

        rows[slot] = ReadTransformRow(place.Value(), row);
    }

    return true;
}

void IkRigTransformRows::Update() noexcept {
    if (args_.state == nullptr || !names_) {
        return;
    }

    if (isDragging_ && !args_.drag->IsActive()) {
        // 실행 취소 등이 끌기를 끊었다. 단추를 놓을 때까지 남은 움직임은 버린다.
        isDragging_ = false;
    }

    const uint64 rig = args_.state->Revision();
    if (!isRead_ || rig != readRig_ || args_.state->Mesh() != readMesh_) {
        const Result<void> read = ReadTargets(*names_, targets_);
        Warn(read, "be read");
        if (!read) {
            targets_.Clear();
        }

        readRig_ = rig;
        readMesh_ = args_.state->Mesh();
        isRead_ = true;
    }

    for (const Pose pose : {Pose::Current, Pose::Reference}) {
        for (usize slot = 0; slot < ui::TransformRowCount; ++slot) {
            ShowRow(pose, static_cast<ui::TransformRow>(slot));
        }
    }
}

void IkRigTransformRows::ShowRow(Pose pose, ui::TransformRow row) noexcept {
    Cell& cell = CellOf(pose, row);
    const SharedPtr<ui::TransformRowValue> box = cell.box.Lock();
    if (!box) {
        return;
    }

    SharedRowNumbers shared;
    bool isKnown = !targets_.IsEmpty();
    for (const Target& target : targets_) {
        const Optional<Transform> place = ReadPlace(target, pose, IsWorld(pose, row));
        if (!place.HasValue()) {
            // 하나라도 값이 없으면 모두 빈 칸이다.
            isKnown = false;
            break;
        }

        shared.Add(ReadTransformRow(place.Value(), row), row);
    }

    for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
        if (isDragging_ && pose == Pose::Current && row == dragRow_ && index == dragComponent_) {
            continue;
        }

        const Optional<double> value = isKnown ? shared.Components()[index] : Optional<double>();
        if (cell.isShown[index] && cell.shown[index] == value) {
            continue;
        }

        const Result<void> set = box->SetComponent(index, value);
        Warn(set, "be shown");
        cell.shown[index] = value;
        cell.isShown[index] = set.IsOk();
    }

    if (pose == Pose::Current && kind_ == Kind::Goals) {
        box->SetEnabled(isKnown && row != ui::TransformRow::Scale && args_.state->CanEdit());
    }
}

// ---- 고치기 ----

bool IkRigTransformRows::CanEdit() const noexcept {
    return args_.state != nullptr && kind_ == Kind::Goals && args_.state->CanEdit() &&
           args_.state->Mesh();
}

IkRigGoalOffset IkRigTransformRows::WithComponent(const Target& target, ui::TransformRow row,
                                                  uint32 component, double value) const noexcept {
    const Transform3d& reference =
        args_.state->Mesh()->Hierarchy().ReferenceComponent(static_cast<uint32>(target.bone));
    const Transform place =
        PlaceIkRigGoal(reference, target.offset.position, target.offset.rotation).ToTransform();
    TransformRowNumbers numbers = ReadTransformRow(place, row);
    IkRigGoalOffset offset = target.offset;
    // 고치지 않고 떠난 칸도 보이던 값을 확정한다. 같은 값이면 반올림으로 달라지지 않게 그대로 둔다.
    if (ik_rig_transform_rows::GapOf(row, numbers.components[component], value) >
        ik_rig_transform_rows::Tolerance) {
        numbers.components[component] = value;
        ik_rig_transform_rows::SetRow(offset, reference, row, numbers);
    }

    return offset;
}

void IkRigTransformRows::WriteComponent(const Names& names, ui::TransformRow row, uint32 component,
                                        double value) noexcept {
    if (!CanEdit() || !names || component >= ui::TransformComponentCount) {
        return;
    }

    Array<Target> targets(allocator_);
    Array<IkRigGoalOffset> offsets(allocator_);
    Result<void> ready = ReadTargets(*names, targets);
    for (const Target& target : targets) {
        if (ready && target.bone >= 0) {
            ready = offsets.TryPushBack(WithComponent(target, row, component, value));
        }
    }

    if (ready && !offsets.IsEmpty()) {
        // 실패는 편집이 알린다.
        (void)args_.drag->Write(offsets.View(),
                                ik_rig_transform_rows::SetTitles[static_cast<usize>(row)]);
    } else {
        Warn(ready, "be changed");
    }

    // 받지 않은 글이 칸에 남지 않게 다시 보인다.
    for (bool& isShown : CellOf(Pose::Current, row).isShown) {
        isShown = false;
    }
}

void IkRigTransformRows::BeginDrag(const Names& names, ui::TransformRow row,
                                   uint32 component) noexcept {
    if (names != names_ || !CanEdit() || component >= ui::TransformComponentCount ||
        !args_.drag->Begin(names->View())) {
        return;
    }

    isDragging_ = true;
    dragRow_ = row;
    dragComponent_ = component;
}

void IkRigTransformRows::DragComponent(const Names& names, double value) noexcept {
    // 글을 치는 동안에도 부른다. 그 값은 확정할 때 쓴다.
    if (!isDragging_ || names != names_) {
        return;
    }

    if (!args_.drag->KeepsGoing() || !CanEdit()) {
        DropDrag();
        return;
    }

    // 끌기가 이어지는 동안 rig와 고른 것은 시작할 때와 같다.
    Array<Target> targets(allocator_);
    Array<IkRigGoalOffset> offsets(allocator_);
    Result<void> ready = ReadTargets(*names, targets);
    for (const Target& target : targets) {
        if (ready && target.bone >= 0) {
            ready = offsets.TryPushBack(WithComponent(target, dragRow_, dragComponent_, value));
        }
    }

    ready = ready ? args_.drag->Show(offsets.View()) : Move(ready);
    if (!ready) {
        Warn(ready, "be dragged");
        DropDrag();
    }
}

void IkRigTransformRows::CommitComponent(const Names& names, ui::TransformRow row, uint32 component,
                                         double value, ui::SpinCommitReason reason) noexcept {
    if (names != names_ || !isDragging_) {
        // 고른 것이 바뀐 뒤에 온 글의 확정이면 그 칸이 보이던 목표를 고친다. 끌기는 이미 버렸다.
        if (names == names_ || reason != ui::SpinCommitReason::Spin) {
            WriteComponent(names, row, component, value);
        }

        return;
    }

    // 끄는 중의 화살표 키도 여기로 온다. 끌기는 이어진다.
    DragComponent(names, value);
    if (isDragging_ && reason == ui::SpinCommitReason::Spin) {
        isDragging_ = false;
        args_.drag->End(ik_rig_transform_rows::SetTitles[static_cast<usize>(row)]);
    }
}

void IkRigTransformRows::EndDrag(const Names& names) noexcept {
    if (names == names_) {
        DropDrag();
    }
}

void IkRigTransformRows::DropDrag() noexcept {
    if (isDragging_) {
        isDragging_ = false;
        args_.drag->Cancel();
    }
}

bool IkRigTransformRows::IsEdited(ui::TransformRow row) const noexcept {
    using namespace ik_rig_transform_rows;
    for (const Target& target : targets_) {
        const bool isMoved = !target.offset.position.Equals(Vec3d::Zero(), Tolerance);
        const bool isTurned =
            AngularDistance(UnitOf(target.offset.rotation), Quatd::Identity()) > Tolerance;
        if ((row == ui::TransformRow::Location && isMoved) ||
            (row == ui::TransformRow::Rotation && isTurned)) {
            return true;
        }
    }

    return false;
}

void IkRigTransformRows::Reset(ui::TransformRow row) noexcept {
    if (!CanEdit()) {
        return;
    }

    Array<IkRigGoalOffset> offsets(allocator_);
    for (const Target& target : targets_) {
        IkRigGoalOffset offset = target.offset;
        if (row == ui::TransformRow::Location) {
            offset.position = Vec3d::Zero();
        } else {
            offset.rotation = Quatd::Identity();
        }

        if (auto added = offsets.TryPushBack(offset); !added) {
            Warn(added, "be reset");
            return;
        }
    }

    (void)args_.drag->Write(offsets.View(), ik_rig_transform_rows::ResetTitle);
}

void IkRigTransformRows::Copy(Pose pose, Optional<ui::TransformRow> row) noexcept {
    TransformRowNumbers rows[ui::TransformRowCount];
    if (rowUi_.platform.writeClipboardText == nullptr || !ReadFirst(pose, rows)) {
        return;
    }

    String text(allocator_);
    Result<void> written =
        row.HasValue()
            ? FormatBoneTransformRow(row.Value(), rows[static_cast<usize>(row.Value())], text)
            : FormatBoneTransform(rows, text);
    written = written ? rowUi_.platform.writeClipboardText(text.View()) : Move(written);
    Warn(written, "be copied");
}

void IkRigTransformRows::Paste(Optional<ui::TransformRow> row) noexcept {
    if (rowUi_.platform.readClipboardText == nullptr || !CanEdit()) {
        return;
    }

    String text(allocator_);
    TransformRowNumbers rows[ui::TransformRowCount];
    Result<void> read = rowUi_.platform.readClipboardText(text);
    if (read) {
        read = row.HasValue() ? ParseBoneTransformRow(row.Value(), text.View(),
                                                      rows[static_cast<usize>(row.Value())])
                              : ParseBoneTransform(text.View(), rows);
    }

    Array<IkRigGoalOffset> offsets(allocator_);
    for (const Target& target : targets_) {
        if (!read || target.bone < 0) {
            continue;
        }

        const Transform3d& reference =
            args_.state->Mesh()->Hierarchy().ReferenceComponent(static_cast<uint32>(target.bone));
        IkRigGoalOffset offset = target.offset;
        // 목표에는 배율이 없다.
        for (const ui::TransformRow next :
             {ui::TransformRow::Location, ui::TransformRow::Rotation}) {
            if (!row.HasValue() || row.Value() == next) {
                ik_rig_transform_rows::SetRow(offset, reference, next,
                                              rows[static_cast<usize>(next)]);
            }
        }

        read = offsets.TryPushBack(offset);
    }

    if (read) {
        (void)args_.drag->Write(offsets.View(), ik_rig_transform_rows::PasteTitle);
    } else {
        Warn(read, "be pasted");
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
