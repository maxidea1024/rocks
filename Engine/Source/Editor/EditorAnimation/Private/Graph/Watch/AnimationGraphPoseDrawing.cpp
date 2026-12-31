#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseDrawing.h"

#include "../../EditorAnimationLog.h"
#include "../../Preview/AnimationPreviewSkeleton.h"
#include "AnimationGraphPoseReader.h"
#include "AnimationGraphPoseWatch.h"
#include "AnimationGraphPoseWatches.h"
#include "AnimationGraphPoseWatching.h"
#include "AnimationGraphPoseWatchState.h"
#include "AnimationGraphWatchedPose.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonWire.h>

namespace rocks::editor {

namespace animation_graph_pose_drawing {

// UE DrawBonesFromPoseWatch와 같이 메시의 본 크기를 따르지 않는다.
constexpr double PoseBoneSize = 1.0;

usize CountLines(const AnimationGraphWatchedPose& pose) noexcept {
    return pose.bones.Size() * (BoneSphereLines + BoneConeLines);
}

Vec3d PlaceOf(const Transform3f& bone, const Transform& component) noexcept {
    return component.TransformPoint(bone.ToTransform().translation);
}

} // namespace animation_graph_pose_drawing

AnimationGraphPoseDrawing::~AnimationGraphPoseDrawing() noexcept {
    Stop();
}

void AnimationGraphPoseDrawing::Start(const SharedPtr<AnimationGraphPoseWatching>& watching,
                                      AnimationPreviewSkeleton& skeleton) noexcept {
    Stop();
    watching_ = watching;
    skeleton_ = &skeleton;
    skeleton.SetExtra(
        AnimationPreviewSkeleton::Extra::CreateRaw(this, &AnimationGraphPoseDrawing::Draw));
}

void AnimationGraphPoseDrawing::Stop() noexcept {
    if (skeleton_ != nullptr) {
        skeleton_->SetExtra({});
    }

    skeleton_ = nullptr;
    watching_.Reset();
    shownWatches_ = 0;
    shownPoses_ = 0;
    isLimited_ = false;
}

bool AnimationGraphPoseDrawing::HasChanged() const noexcept {
    return watching_ && (shownWatches_ != watching_->Watches().Revision() ||
                         shownPoses_ != watching_->Poses().PoseRevision());
}

bool AnimationGraphPoseDrawing::TakeChange() noexcept {
    if (!HasChanged()) {
        return false;
    }

    shownWatches_ = watching_->Watches().Revision();
    shownPoses_ = watching_->Poses().PoseRevision();
    return true;
}

const AnimationGraphWatchedPose*
AnimationGraphPoseDrawing::DrawnPose(const AnimationGraphPoseWatch& watch,
                                     const SkeletonPose& pose) const noexcept {
    const AnimationGraphWatchedPose* const watched = watching_->Poses().Find(watch.node);
    // 따라 하는 캐릭터의 메시는 다른 World에서 로드한 것이라 세대로는 견줄 수 없다.
    const bool isDrawn = watch.isVisible && watch.isPresent && watched != nullptr &&
                         watched->state == AnimationGraphPoseWatchState::Captured &&
                         watched->mesh == skeleton_->ShownMesh() &&
                         watched->component.Size() == pose.Joints().Size();
    return isDrawn ? watched : nullptr;
}

Result<void> AnimationGraphPoseDrawing::Draw(const SkeletonPose& pose, usize lines,
                                             SceneViewElements& out) noexcept {
    using namespace animation_graph_pose_drawing;
    if (!watching_) {
        return Result<void>::Success();
    }

    bool isLimited = false;
    for (const AnimationGraphPoseWatch& watch : watching_->Watches().Items()) {
        const AnimationGraphWatchedPose* const watched = DrawnPose(watch, pose);
        if (watched == nullptr) {
            continue;
        }

        const usize needed = CountLines(*watched);
        if (needed > lines) {
            isLimited = true;
            break;
        }

        lines -= needed;
        const Color color = watch.color.ToSRGB();
        if (auto drawn =
                DrawPose(*watched, render::RenderSimpleColor(color.r, color.g, color.b), pose, out);
            !drawn) {
            return drawn;
        }
    }

    if (isLimited && !isLimited_) {
        Log::Warning(LogEditorAnimation,
                     "Some watched poses are not drawn because the preview has too many lines");
    }

    isLimited_ = isLimited;
    return Result<void>::Success();
}

Result<void> AnimationGraphPoseDrawing::DrawPose(const AnimationGraphWatchedPose& watched,
                                                 uint32 color, const SkeletonPose& pose,
                                                 SceneViewElements& out) noexcept {
    using namespace animation_graph_pose_drawing;
    const Transform& component = pose.Origin();
    const Span<const SkeletonJoint> joints = pose.Joints();
    lines_.Clear();
    Result<void> made = lines_.TryReserve(CountLines(watched));
    for (const uint16 bone : watched.bones) {
        if (bone >= joints.Size()) {
            continue;
        }

        const Transform3f& local = watched.component[bone];
        const Vec3d place = PlaceOf(local, component);
        made = made ? AppendBoneSphereWire(
                          place,
                          Transform3d::MultiplyDiscardShear(local.ToTransform().ToTransform3d(),
                                                            component.ToTransform3d())
                              .rotation,
                          PoseBoneSize, lines_)
                    : Move(made);
        // 계산한 본의 부모는 모두 계산한 것이다.
        if (const int32 parent = joints[bone].parent; made && parent >= 0) {
            made = AppendBoneConeWire(
                PlaceOf(watched.component[static_cast<usize>(parent)], component), place,
                PoseBoneSize, true, lines_);
        }
    }

    for (const MeshWireLine& line : lines_) {
        if (!made) {
            return made;
        }

        made = out.AddLine(render::RenderDepthGroup::Foreground,
                           {.start = line.start, .end = line.end, .color = color});
    }

    return made;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
