#include "../../IkRig/Tests/IkTestRig.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>

namespace rocks::retarget_test {

namespace {

constexpr double StillPosition = 1.0e-3;
constexpr double StillRotation = 1.0e-4;

} // namespace

BoneScene::BoneScene(uint64 seed, BodyShape from, BodyShape to) noexcept
    : random(seed), before(allocator), steps_(allocator) {
    for (BodyShape* const shape : {&from, &to}) {
        shape->axes = shape->axes == nullptr ? &random : shape->axes;
        shape->lengths = shape->lengths == nullptr ? &random : shape->lengths;
    }

    to.size *= static_cast<float>(0.5 + random.NextDouble01());
    FillBody(source, from);
    FillBody(target, to);
    AddBodyChains(*this, from, to);
    AddPelvis();
    AddChains();
}

void BoneScene::TurnRetargetPoses() noexcept {
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        const TestSkeleton& skeleton = side == RetargetSide::Source ? source : target;
        for (uint32 bone = 1; bone < skeleton.Count(); ++bone) {
            ready = ready &&
                    Rig(side)
                        .pose.rotations
                        .TryPushBack({skeleton.boneNames[bone], ik_test::RandomRotation(random)})
                        .IsOk();
        }
    }
}

void BoneScene::AddBoneStep(Result<UniquePtr<RetargetStep>> step, int32 lodLimit) noexcept {
    ready = ready && step.IsOk();
    if (step) {
        ready = ready && steps_.TryPushBack(Added{Move(step.Value()), lodLimit}).IsOk();
    }
}

bool BoneScene::BindBones() noexcept {
    ready = ready && before.TryResize(target.Count()).IsOk();
    seen.pose = &before;
    AddStep(ProbeStep::Make(seen, allocator));
    for (Added& added : steps_) {
        AddStep(Move(added.step), added.lodLimit);
    }

    steps_.Clear();
    return Bind();
}

void BoneScene::PoseSource() noexcept {
    source.ResetPose();
    PoseBody(source, random, 0.8, 20.0);
}

RetargetResult BoneScene::RunBones(Span<const StringView> leftOut, double deltaSeconds) noexcept {
    Array<uint16> evaluated(allocator);
    Array<bool> isOut(allocator);
    ready = ready && isOut.TryResize(target.Count()).IsOk();
    if (!ready) {
        return {};
    }

    for (uint32 bone = 0; bone < target.Count(); ++bone) {
        local[bone] = binding->Target().PoseLocal()[bone];
        const int32 parent = target.parents[bone];
        isOut[bone] = parent >= 0 && isOut[static_cast<usize>(parent)];
        for (const StringView name : leftOut) {
            isOut[bone] = isOut[bone] || bone == target.Find(name);
        }

        if (!isOut[bone]) {
            ready = ready && evaluated.TryPushBack(static_cast<uint16>(bone)).IsOk();
        }
    }

    const Array<Transform3f> component = source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    input.deltaSeconds = deltaSeconds;
    const RetargetResult answer = runner.Run(input, local.View(), evaluated.View());
    result = target.ComponentOf(local.View());
    ready = ready && target.ready && source.ready;
    return answer;
}

Array<Transform3d> BoneScene::SourceNow() noexcept {
    Array<Transform3d> now = source.ComponentOf(source.pose.View());
    for (Transform3d& bone : now) {
        bone.scale = Vec3d::One();
    }

    return now;
}

bool BoneScene::IsStill(uint32 bone) const noexcept {
    return ik_test::NearPoint(before[bone].translation, result[bone].translation, StillPosition) &&
           ik_test::NearRotation(before[bone].rotation, result[bone].rotation, StillRotation);
}

bool BoneScene::FollowsParent(uint32 bone) const noexcept {
    const usize parent = static_cast<usize>(target.parents[bone]);
    const Transform3d was = before[bone].RelativeToDiscardShear(before[parent]);
    const Transform3d is = result[bone].RelativeToDiscardShear(result[parent]);
    return ik_test::NearPoint(was.translation, is.translation, StillPosition) &&
           ik_test::NearRotation(was.rotation, is.rotation, StillRotation);
}

} // namespace rocks::retarget_test
