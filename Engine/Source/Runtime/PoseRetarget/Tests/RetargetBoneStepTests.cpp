#include "../Private/AdditivePoseStep.h"
#include "../Private/AlignPoleStep.h"
#include "../Private/CopySourcePoseStep.h"
#include "../Private/FilterBoneStep.h"
#include "../Private/PinBoneStep.h"
#include "../Private/RootMotionStep.h"
#include "../Private/StretchChainStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 본 step 여섯과 루트 모션을 함께 쓰는 시험이다(Docs/Design/PoseRetarget 4.3절, 4.4절).
namespace rocks::retarget_bone_step_tests_file {

namespace {

using namespace rocks::retarget_test;

struct EveryBoneStepScene : BoneScene {
    explicit EveryBoneStepScene(uint64 seed) noexcept : BoneScene(seed) {
        CopySourcePoseSettings copy(allocator);
        copy.startBone = Intern("clavicle_r");
        StretchChainStepSettings stretch(allocator);
        AlignPoleStepSettings pole(allocator);
        for (const StringView name : {"arm_l", "leg_l", "leg_r"}) {
            StretchChainSettings stretched;
            stretched.chain = Intern(name);
            stretched.isEnabled = true;
            stretched.matchSourceLength = 0.5f;
            AlignPoleSettings turned;
            turned.chain = stretched.chain;
            turned.isEnabled = true;
            ready = ready && stretch.chains.TryPushBack(stretched).IsOk() &&
                    pole.chains.TryPushBack(turned).IsOk();
        }

        PinBoneSettings pin(allocator);
        pin.movesChildren = true;
        FilterBoneSettings filter(allocator);
        ready = ready && copy.excludedBones.TryPushBack(Intern("finger_r")).IsOk() &&
                pin.pins.TryPushBack({Intern("hand_l"), Intern("finger_r")}).IsOk() &&
                filter.bones.TryPushBack(Intern("head")).IsOk() &&
                filter.bones.TryPushBack(Intern("hand_r")).IsOk();
        AdditivePoseSettings additive;
        additive.pose = Intern("relaxed");
        RetargetPose pose(allocator);
        pose.name = additive.pose;
        pose.pelvisOffset = Vec3(0, 0, 2);
        ready = ready &&
                pose.rotations
                    .TryPushBack({Intern("spine_1"), Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.3)})
                    .IsOk();
        AddBoneStep(CopySourcePoseStep::Make(copy, allocator));
        AddBoneStep(StretchChainStep::Make(stretch, allocator));
        AddBoneStep(AlignPoleStep::Make(pole, allocator));
        AddBoneStep(PinBoneStep::Make(pin, allocator));
        AddBoneStep(FilterBoneStep::Make(filter, allocator));
        AddBoneStep(AdditivePoseStep::Make(additive, pose, allocator));
        AddBoneStep(RootMotionStep::Make({}, allocator));
        retarget->sourceScale.scale = 1.5f;
    }
};

} // namespace

TEST(RetargetBoneStep_BindFailsWithoutMemory) {
    EveryBoneStepScene scene(1300);
    REQUIRE(scene.BindBones());
    CHECK(scene.binding->Issues().IsEmpty());
    CHECK(scene.binding->Steps().Size() == 10);
    const RetargetBindInput input{scene.source.Input(), scene.target.Input()};
    const auto make = [&](Allocator& allocator) noexcept {
        auto binding = BindRetarget(scene.retarget, input, allocator);
        if (!binding) {
            return binding.Error();
        }

        RetargetRunner runner(allocator);
        auto bound = runner.Bind(Move(binding.Value()));
        return bound ? ErrorCode::None : bound.Error();
    };
    test::NFailAllocator counted(scene.allocator);
    CHECK(make(counted) == ErrorCode::None);
    const uint64 attempts = counted.Attempts();
    CHECK(attempts > 50);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        test::NFailAllocator limited(scene.allocator);
        limited.FailOnAttempt(attempt);
        CHECK(make(limited) == ErrorCode::OutOfMemory);
    }
}

TEST(RetargetBoneStep_RunsWithoutAllocating) {
    EveryBoneStepScene scene(1301);
    REQUIRE(scene.BindBones());
    test::NFailAllocator counted(scene.allocator);
    auto binding =
        BindRetarget(scene.retarget, {scene.source.Input(), scene.target.Input()}, counted);
    REQUIRE(binding);
    RetargetRunner runner(counted);
    REQUIRE(runner.Bind(Move(binding.Value())));
    const uint64 attempts = counted.Attempts();
    CHECK(attempts > 0);
    for (uint32 frame = 0; frame < 10; ++frame) {
        scene.PoseSource();
        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = 1.0 / 60.0;
        CHECK(runner.Run(input, scene.local.View()).rejectedStep == RetargetResult::None);
    }

    runner.Forget();
    CHECK(counted.Attempts() == attempts);
}

// 연결 하나를 두 캐릭터가 번갈아 써도, 필터의 기억은 캐릭터마다 따로다.
TEST(RetargetBoneStep_KeepsTheMemoryOfEachCharacter) {
    EveryBoneStepScene scene(1302);
    REQUIRE(scene.BindBones());
    RetargetRunner together[] = {RetargetRunner(scene.allocator), RetargetRunner(scene.allocator)};
    RetargetRunner alone[] = {RetargetRunner(scene.allocator), RetargetRunner(scene.allocator)};
    Array<Array<Transform3f>> frames(scene.allocator);
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(together[index].Bind(scene.binding));
        REQUIRE(alone[index].Bind(scene.binding));
    }

    for (uint32 frame = 0; frame < 20; ++frame) {
        scene.PoseSource();
        REQUIRE(frames.TryPushBack(scene.source.PoseComponent()));
    }

    // 캐릭터마다 다른 원본이다.
    const auto run = [&](RetargetRunner& runner, uint32 character, uint32 frame) noexcept {
        RetargetInput input;
        input.source = frames[(frame + character * 7) % frames.Size()].View();
        input.deltaSeconds = 1.0 / 60.0;
        Array<Transform3f> local(scene.allocator);
        scene.ready = scene.ready && local.TryResize(scene.target.Count()).IsOk() &&
                      runner.Run(input, local.View()).rejectedStep == RetargetResult::None;
        return local;
    };
    Array<Array<Transform3f>> expected(scene.allocator);
    for (uint32 character = 0; character < 2; ++character) {
        for (uint32 frame = 0; frame < 20; ++frame) {
            REQUIRE(expected.TryPushBack(run(alone[character], character, frame)));
        }
    }

    for (uint32 frame = 0; frame < 20; ++frame) {
        for (uint32 character = 0; character < 2; ++character) {
            const Array<Transform3f> got = run(together[character], character, frame);
            const Array<Transform3f>& wanted = expected[character * 20 + frame];
            REQUIRE(scene.ready);
            for (usize bone = 0; bone < got.Size(); ++bone) {
                CHECK(got[bone].translation == wanted[bone].translation);
                CHECK(got[bone].rotation == wanted[bone].rotation);
            }
        }
    }
}

} // namespace rocks::retarget_bone_step_tests_file
