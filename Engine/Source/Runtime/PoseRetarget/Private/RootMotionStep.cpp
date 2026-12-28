#include "GoalSettingValues.h"
#include "RootMotionStep.h"
#include "RootMotionWork.h"

#include <Core/Move.h>
#include <Core/Optional.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/RetargetDrivenCopy.h>
#include <PoseRetarget/RootMotionStepSettings.generated.h>

namespace rocks {

namespace {

using RootMotionDriven = RetargetDrivenCopy<RootMotionStepSettings>;

bool PrepareRootMotion(RootMotionStepSettings& settings) noexcept {
    return settings.globalOffset.IsFinite() &&
           goal_settings::Normalize(settings.globalRotationOffset);
}

} // namespace

Result<UniquePtr<RetargetStep>> RootMotionStep::Make(const RootMotionStepSettings& settings,
                                                     Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<RootMotionStep>::TryMake(allocator, settings, allocator);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

Result<UniquePtr<RetargetStep>> RootMotionStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> RootMotionStep::Bind(RetargetBindContext& context) noexcept {
    if (!PrepareRootMotion(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    const auto nameOf = [](Name listed, Name fallback) noexcept {
        return listed != Name{} ? listed : fallback;
    };
    const auto read = [](const RetargetSkeleton& skeleton, int32 index, Bone& out) noexcept {
        if (index >= 0) {
            const Transform3d& pose = skeleton.PoseComponent(static_cast<uint32>(index));
            out = {static_cast<uint32>(index), pose.translation, pose.rotation};
        }
    };
    const int32 root = context.FindBone(nameOf(settings_.targetRoot, context.Target().RootBone()),
                                        RetargetSide::Target);
    read(context.Target(), root, root_);
    bool isFound = root >= 0;
    if (ReadsSource()) {
        const int32 source = context.FindBone(
            nameOf(settings_.sourceRoot, context.Source().RootBone()), RetargetSide::Source);
        read(context.Source(), source, source_);
        isFound = isFound && source >= 0;
    }

    // 골반은 제자리에 두는 데에도 쓴다. 없어도 원본의 루트는 옮길 수 있다.
    const Name pelvisName = nameOf(settings_.targetPelvis, context.Target().PelvisBone());
    const bool needsPelvis = FollowsPelvis() || settings_.targetPelvis != Name{};
    const IkHierarchy& hierarchy = context.Target().Hierarchy();
    int32 pelvis = needsPelvis ? context.FindBone(pelvisName, RetargetSide::Target)
                               : hierarchy.FindBone(pelvisName);
    if (pelvis >= 0 && hierarchy.IsVirtual(static_cast<uint32>(pelvis))) {
        pelvis = -1;
    }

    read(context.Target(), pelvis, pelvis_);
    if (!isFound || (FollowsPelvis() && pelvis < 0)) {
        return Result<bool>::Success(false);
    }

    if (settings_.movesOtherChildren) {
        if (auto held = FindHeldBones(context, pelvis); !held) {
            return Result<bool>::Failure(held.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<void> RootMotionStep::FindHeldBones(const RetargetBindContext& context,
                                           int32 pelvis) noexcept {
    const IkHierarchy& hierarchy = context.Target().Hierarchy();
    const Span<const RetargetChainPair> pairs = context.ChainPairs();
    const auto isCarried = [&](int32 bone) noexcept {
        return bone >= 0 && static_cast<uint32>(bone) != root_.index &&
               hierarchy.IsAncestorOrSelf(root_.index, static_cast<uint32>(bone));
    };
    // 사슬마다 루트를 따라 움직이는 첫 본과, 골반 둘이다. 없으면 −1이다.
    const usize count = pairs.Size() + 2;
    const auto boneOf = [&](usize index) noexcept -> int32 {
        if (index < pairs.Size()) {
            for (const uint32 bone : context.Target().Chains()[pairs[index].target].Bones()) {
                if (isCarried(static_cast<int32>(bone))) {
                    return static_cast<int32>(bone);
                }
            }

            return -1;
        }

        const Optional<uint32>& placed = context.PlacedPelvis();
        const int32 placedPelvis = placed.HasValue() ? static_cast<int32>(placed.Value()) : -1;
        const int32 bone = index == pairs.Size() ? pelvis : placedPelvis;
        return isCarried(bone) ? bone : -1;
    };
    for (usize index = 0; index < count; ++index) {
        const int32 bone = boneOf(index);
        // 제자리에 둘 조상이 있으면 그 본을 따라 제자리에 있다.
        bool isCovered = bone < 0;
        for (usize other = 0; other < count && !isCovered; ++other) {
            const int32 above = boneOf(other);
            isCovered =
                above >= 0 && (above != bone || other < index) &&
                hierarchy.IsAncestorOrSelf(static_cast<uint32>(above), static_cast<uint32>(bone));
        }

        if (isCovered) {
            continue;
        }

        if (auto added = held_.TryPushBack(static_cast<uint32>(bone)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<RetargetStepWork>>
RootMotionStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<RootMotionWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto sized = made.Value()->held.TryResize(held_.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetDrivenSettings>>
RootMotionStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return RootMotionDriven::Make(settings_, PrepareRootMotion, allocator);
}

Transform3d RootMotionStep::MakeRoot(const RootMotionStepSettings& settings,
                                     const RetargetFrame& frame) const noexcept {
    // 원본의 루트가 리타깃 pose에서 움직인 것이다.
    Vec3d moved = Vec3d::Zero();
    if (ReadsSource()) {
        moved = (frame.source[source_.index].translation - source_.position) * frame.pelvis.scale;
    }

    Vec3d position = root_.position + moved;
    Quatd rotation = root_.rotation;
    if (FollowsPelvis()) {
        const Transform3d& pelvis = frame.target.Component(pelvis_.index);
        const Quatd turn = settings.turnsWithPelvis ? pelvis.rotation * pelvis_.rotation.Conjugate()
                                                    : Quatd::Identity();
        const Vec3d offset =
            settings.keepsPelvisOffset ? root_.position - pelvis_.position : Vec3d::Zero();
        const Vec3d under = pelvis.translation + turn.RotateVector(offset);
        position = Vec3d(under.x, under.y, position.z);
        rotation = turn * rotation;
    } else {
        rotation =
            frame.source[source_.index].rotation * source_.rotation.Conjugate() * root_.rotation;
    }

    if (settings.height == RootHeightSource::Ground) {
        position.z = 0.0;
    }

    const Quatd& globalTurn = settings.globalRotationOffset;
    return Transform3d(ik_math::Renormalize(globalTurn * rotation),
                       globalTurn.RotateVector(position) + Vec3d(settings.globalOffset),
                       Vec3d::One());
}

bool RootMotionStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    IkPose& pose = frame.target;
    if (!pose.IsEvaluated(root_.index) || (FollowsPelvis() && !pose.IsEvaluated(pelvis_.index))) {
        return true;
    }

    Transform3d made = MakeRoot(RootMotionDriven::StepOf(work, settings_), frame);
    made.scale = pose.Component(root_.index).scale;
    if (!settings_.movesOtherChildren) {
        return pose.MoveBoneOnly(root_.index, made);
    }

    Array<Transform3d>& held = static_cast<RootMotionWork&>(work).held;
    for (usize index = 0; index < held_.Size(); ++index) {
        if (pose.IsEvaluated(held_[index])) {
            held[index] = pose.Component(held_[index]);
        }
    }

    if (!pose.MoveBone(root_.index, made)) {
        return false;
    }

    bool isMoved = true;
    for (usize index = 0; index < held_.Size(); ++index) {
        if (pose.IsEvaluated(held_[index])) {
            isMoved = pose.MoveBone(held_[index], held[index]) && isMoved;
        }
    }

    return isMoved;
}

} // namespace rocks
