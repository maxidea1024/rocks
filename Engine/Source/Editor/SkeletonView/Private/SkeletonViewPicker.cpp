#include <SkeletonView/SkeletonViewPicker.h>

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/PickedElement.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/SkeletonDraw.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonViewPainter.h>
#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks::editor {

namespace skeleton_view_picker_file {

namespace {

// 그린 요소 id가 가리키는 본이나 소켓이다. 이름을 모르는 본이거나 없는 번호면 빈 값이다.
Optional<SkeletonItemRef> ItemOf(uint32 element, const SkeletonPose& pose,
                                 const SkeletonModel& model) noexcept {
    if (element >= FirstSkeletonSocketElement) {
        const Span<const SkeletonItem> items = model.Items();
        const uint32 item = element - FirstSkeletonSocketElement;
        return item < items.Size() ? Optional<SkeletonItemRef>(items[item].ref)
                                   : Optional<SkeletonItemRef>();
    }

    const Span<const SkeletonJoint> joints = pose.Joints();
    const uint32 joint = element - SkeletonJointElement(0);
    return joint < joints.Size() && !joints[joint].ref.name.IsNone()
               ? Optional<SkeletonItemRef>(joints[joint].ref)
               : Optional<SkeletonItemRef>();
}

} // namespace

} // namespace skeleton_view_picker_file

using namespace skeleton_view_picker_file;

SkeletonViewPick SkeletonViewPicker::Answer(const EditorPreviewPick& pick, const SkeletonPose& pose,
                                            const SkeletonModel& model) noexcept {
    const Optional<Click> click = click_;
    click_ = {};
    SkeletonViewPick answer{.toggles = pick.click.button == EditorViewportButton::Left &&
                                       pick.click.pointer.modifiers.control};
    if (!click.HasValue() || click.Value().key != pose.Key()) {
        return answer;
    }

    const uint32 element = NearestPickedElement(pick.result, pick.point);
    if (element == 0) {
        answer.hit = SkeletonViewHit::Nothing;
        return answer;
    }

    if (const Optional<SkeletonItemRef> item = ItemOf(element, pose, model); item.HasValue()) {
        answer.hit = SkeletonViewHit::Item;
        answer.item = item.Value();
    }

    return answer;
}

Result<void> SkeletonViewPicker::Apply(const SkeletonViewPick& pick,
                                       SkeletonSelection& selection) noexcept {
    if (pick.hit == SkeletonViewHit::Item) {
        return pick.toggles ? selection.Toggle(pick.item) : selection.SelectOne(pick.item);
    }

    if (pick.hit == SkeletonViewHit::Nothing && !pick.toggles) {
        selection.Clear();
    }

    return Result<void>::Success();
}

Result<Array<SkeletonItemRef>>
SkeletonViewPicker::JointsIn(Allocator& allocator, const EditorViewportMarquee& marquee,
                             const SkeletonViewFrame& frame,
                             const EditorViewportProjection& projection) noexcept {
    using Picked = Result<Array<SkeletonItemRef>>;
    Array<SkeletonItemRef> picked(allocator);
    if (!frame.pose.Key().HasValue() || frame.options.boneDrawMode == BoneDrawMode::None) {
        return Picked::Success(Move(picked));
    }

    const Span<const SkeletonJoint> joints = frame.pose.Joints();
    Array<Optional<Vec2d>> pixels(allocator);
    if (auto reserved = pixels.TryReserve(joints.Size()); !reserved) {
        return Picked::Failure(reserved.Error());
    }

    for (const Transform& joint : frame.pose.Transforms()) {
        (void)pixels.TryPushBack(projection.WorldToPixel(joint.translation));
    }

    Array<bool> found(allocator);
    if (auto marked = FindJointsInBox(frame.pose, pixels.View(), marquee.start, marquee.end, found);
        !marked) {
        return Picked::Failure(marked.Error());
    }

    for (usize joint = 0; joint < joints.Size(); ++joint) {
        if (!found[joint] || joints[joint].ref.name.IsNone()) {
            continue;
        }

        if (auto added = picked.TryPushBack(joints[joint].ref); !added) {
            return Picked::Failure(added.Error());
        }
    }

    return Picked::Success(Move(picked));
}

} // namespace rocks::editor
