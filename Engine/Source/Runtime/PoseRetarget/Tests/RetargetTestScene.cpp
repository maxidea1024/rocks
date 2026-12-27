#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/ChainRetargetStep.h"
#include "../Private/PelvisRetargetStep.h"
#include "RetargetTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::retarget_test {

namespace {

constexpr usize BoneNameBytes = 32;

// 부모에서 본까지의 벡터를 메시의 축으로 받아 본을 더한다. 본의 축을 무작위로 돌려도 모양이
// 같다.
class BodyBuilder {
public:
    BodyBuilder(TestSkeleton& skeleton, const BodyShape& shape) noexcept
        : skeleton_(skeleton), shape_(shape), rotations_(skeleton.allocator) {
    }

    uint32 Add(StringView name, int32 parent, const Vec3d& offset) noexcept {
        const Quatd parentRotation =
            parent < 0 ? Quatd::Identity() : rotations_[static_cast<usize>(parent)];
        const Quatd rotation = shape_.axes != nullptr && parent >= 0
                                   ? ik_test::RandomRotation(*shape_.axes)
                                   : Quatd::Identity();
        double length = static_cast<double>(shape_.size);
        if (shape_.lengths != nullptr) {
            length *= 0.7 + 0.6 * shape_.lengths->NextDouble01();
        }

        skeleton_.ready = skeleton_.ready && rotations_.TryPushBack(rotation).IsOk();
        return skeleton_.Add(name, parent, Vec3(parentRotation.UnrotateVector(offset) * length),
                             Quat(parentRotation.Conjugate() * rotation));
    }

    uint32 AddNumbered(StringView prefix, uint32 number, int32 parent,
                       const Vec3d& offset) noexcept {
        StringBuilder<BoneNameBytes> name(skeleton_.allocator);
        name.AppendFormat("{}_{}", prefix, number);
        return Add(name.View(), parent, offset);
    }

    // side는 l이 −1, r이 1이다.
    uint32 AddSided(StringView prefix, double side, uint32 parent, const Vec3d& offset) noexcept {
        StringBuilder<BoneNameBytes> name(skeleton_.allocator);
        name.AppendFormat("{}_{}", prefix, side < 0.0 ? "l" : "r");
        return Add(name.View(), static_cast<int32>(parent), offset);
    }

private:
    TestSkeleton& skeleton_;
    const BodyShape& shape_;
    Array<Quatd> rotations_;
};

void AddBodyRig(RetargetScene& scene, RetargetSide side, const BodyShape& shape) noexcept {
    StringBuilder<BoneNameBytes> spineEnd(scene.allocator);
    spineEnd.AppendFormat("spine_{}", shape.spineBones - 1);
    scene.Rig(side).pelvisBone = scene.Intern("pelvis");
    scene.Rig(side).rootBone = scene.Intern("root");
    scene.AddChain(side, "spine", "spine_0", spineEnd.View());
    scene.AddChain(side, "head", "head", "head");
    scene.AddChain(side, "arm_l", "clavicle_l", "hand_l");
    scene.AddChain(side, "arm_r", "clavicle_r", "hand_r");
    scene.AddChain(side, "leg_l", "thigh_l", "toe_l");
    scene.AddChain(side, "leg_r", "thigh_r", "toe_r");
}

} // namespace

RetargetScene::RetargetScene() noexcept
    : names(allocator), source(names, allocator), target(names, allocator), runner(allocator),
      local(allocator), result(allocator) {
    auto made = SharedPtr<RetargetTemplate>::TryMake(allocator, allocator);
    ready = names.Initialize(NamePoolConfig{}).IsOk() && made.IsOk();
    if (made) {
        retarget = Move(made.Value());
    }
}

Name RetargetScene::Intern(StringView text) noexcept {
    auto name = names.TryIntern(text);
    ready = ready && name.IsOk();
    return name ? name.Value() : Name{};
}

void RetargetScene::AddChain(RetargetSide side, StringView name, StringView start,
                             StringView end) noexcept {
    IkRigChain chain;
    chain.name = Intern(name);
    chain.startBone = Intern(start);
    chain.endBone = Intern(end);
    ready = ready && Rig(side).chains.TryPushBack(chain).IsOk();
}

void RetargetScene::Map(StringView targetChain, StringView sourceChain) noexcept {
    RetargetChainMap map;
    map.targetChain = Intern(targetChain);
    map.sourceChain = Intern(sourceChain);
    ready = ready && retarget->chainMap.TryPushBack(map).IsOk();
}

void RetargetScene::AddStep(UniquePtr<RetargetStep> step, int32 lodLimit) noexcept {
    ready = ready && step.Get() != nullptr &&
            retarget->steps
                .TryPushBack(RetargetTemplate::Step{static_cast<uint32>(retarget->steps.Size()),
                                                    lodLimit, Move(step)})
                .IsOk();
}

void RetargetScene::AddPelvis(const PelvisRetargetSettings& settings) noexcept {
    auto step = UniquePtr<PelvisRetargetStep>::TryMake(allocator, settings);
    ready = ready && step.IsOk();
    if (step) {
        AddStep(Move(step.Value()));
    }
}

void RetargetScene::AddChains(Span<const RetargetChainSettings> settings) noexcept {
    auto step = ChainRetargetStep::Make(settings, allocator);
    ready = ready && step.IsOk();
    if (step) {
        AddStep(Move(step.Value()));
    }
}

void RetargetScene::AddChainsWith(const RetargetChainSettings& settings) noexcept {
    Array<RetargetChainSettings> all(allocator);
    for (const RetargetChainMap& map : retarget->chainMap) {
        RetargetChainSettings one = settings;
        one.chain = map.targetChain;
        ready = ready && all.TryPushBack(one).IsOk();
    }

    AddChains(all.View());
}

bool RetargetScene::Bind() noexcept {
    auto made = BindRetarget(retarget, {source.Input(), target.Input()}, allocator);
    ready = ready && source.ready && target.ready && made.IsOk();
    if (!ready) {
        return false;
    }

    binding = Move(made.Value());
    ready = runner.Bind(binding).IsOk() && local.TryResize(target.Count()).IsOk();
    return ready;
}

uint32 RetargetScene::CountIssues(RetargetBindIssue::Kind kind, StringView name) noexcept {
    const Name wanted = name.IsEmpty() ? Name{} : Intern(name);
    uint32 count = 0;
    for (const RetargetBindIssue& issue : binding->Issues()) {
        count += issue.kind == kind && issue.name == wanted ? 1 : 0;
    }

    return count;
}

RetargetResult RetargetScene::Run() noexcept {
    const Array<Transform3f> component = source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    return Run(input);
}

RetargetResult RetargetScene::Run(const RetargetInput& input) noexcept {
    const RetargetResult answer = runner.Run(input, local.View());
    result = target.ComponentOf(local.View());
    ready = ready && target.ready && source.ready;
    return answer;
}

void FillBody(TestSkeleton& skeleton, const BodyShape& shape) noexcept {
    BodyBuilder body(skeleton, shape);
    const uint32 root = body.Add("root", -1, Vec3d::Zero());
    const uint32 pelvis = body.Add("pelvis", static_cast<int32>(root), Vec3d(0, 0, 100));
    uint32 chest = pelvis;
    for (uint32 bone = 0; bone < shape.spineBones; ++bone) {
        chest = body.AddNumbered(
            "spine", bone, static_cast<int32>(chest),
            Vec3d(bone % 2 == 0 ? 2.0 : -2.0, 0, 45.0 / static_cast<double>(shape.spineBones)));
    }

    uint32 neck = chest;
    for (uint32 bone = 0; bone < shape.neckBones; ++bone) {
        neck = body.AddNumbered("neck", bone, static_cast<int32>(neck), Vec3d(1, 0, 8));
    }

    (void)body.Add("head", static_cast<int32>(neck), Vec3d(2, 0, 10));
    const double across = math::Cos(shape.armDrop);
    const double down = -math::Sin(shape.armDrop);
    for (const double side : {-1.0, 1.0}) {
        const uint32 clavicle = body.AddSided("clavicle", side, chest, Vec3d(0, side * 3.0, 4));
        const uint32 upper = body.AddSided("upperarm", side, clavicle, Vec3d(0, side * 14.0, 0));
        uint32 lower =
            body.AddSided("lowerarm", side, upper, Vec3d(-1, side * 28.0 * across, 28.0 * down));
        if (shape.hasTwist) {
            lower = body.AddSided("lowertwist", side, lower, Vec3d::Zero());
        }

        const uint32 hand =
            body.AddSided("hand", side, lower, Vec3d(1, side * 25.0 * across, 25.0 * down));
        (void)body.AddSided("finger", side, hand, Vec3d(0, side * 8.0 * across, 8.0 * down));
        const uint32 thigh = body.AddSided("thigh", side, pelvis, Vec3d(0, side * 9.0, -4));
        const uint32 calf = body.AddSided("calf", side, thigh, Vec3d(1, 0, -44));
        const uint32 foot = body.AddSided("foot", side, calf, Vec3d(-1, 0, -43));
        (void)body.AddSided("toe", side, foot, Vec3d(14, 0, -7));
    }
}

void AddBodyChains(RetargetScene& scene, const BodyShape& source,
                   const BodyShape& target) noexcept {
    AddBodyRig(scene, RetargetSide::Source, source);
    AddBodyRig(scene, RetargetSide::Target, target);
    for (const StringView chain : {"spine", "head", "arm_l", "arm_r", "leg_l", "leg_r"}) {
        scene.Map(chain, chain);
    }
}

void PoseBody(TestSkeleton& skeleton, RandomStream& random, double angle,
              double distance) noexcept {
    for (uint32 bone = 1; bone < skeleton.Count(); ++bone) {
        const Vec3d axis = ik_test::RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
        skeleton.Turn(bone, Quatd::FromUnitAxisAngle(axis, angle * random.NextDouble01()));
    }

    const uint32 pelvis = skeleton.Find("pelvis");
    skeleton.pose[pelvis].translation += Vec3(ik_test::RandomVector(random, distance));
}

bool NearPose(Span<const Transform3d> left, Span<const Transform3d> right, double position,
              double angle, double positionScale) noexcept {
    if (left.Size() != right.Size() || left.IsEmpty()) {
        return false;
    }

    for (usize bone = 0; bone < left.Size(); ++bone) {
        if (!ik_test::NearPoint(left[bone].translation * positionScale, right[bone].translation,
                                position) ||
            !ik_test::NearRotation(left[bone].rotation, right[bone].rotation, angle)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::retarget_test
