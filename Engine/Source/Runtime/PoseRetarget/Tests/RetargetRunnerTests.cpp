#include "../Private/PelvisRetargetStep.h"
#include "RetargetProbeStep.h"
#include "RetargetTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 캐릭터마다 도는 실행기다(Docs/Design/PoseRetarget 2.4–2.7절).
namespace rocks::retarget_runner_tests_file {

namespace {

using namespace rocks::retarget_test;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

RetargetChainSettings Stretching() noexcept {
    RetargetChainSettings settings;
    settings.rotationMode = RetargetRotationMode::MatchScaledChain;
    settings.translationMode = RetargetTranslationMode::OrientAndScale;
    return settings;
}

// 골반과 모든 사슬을 옮기는 두 몸이다. 원본은 이미 움직였다.
struct MovingBody : RetargetScene {
    explicit MovingBody(uint64 seed = 101) noexcept : random(seed) {
        const BodyShape from{.spineBones = 5, .axes = &random};
        const BodyShape to{.size = 0.7f, .axes = &random, .lengths = &random};
        FillBody(source, from);
        FillBody(target, to);
        AddBodyChains(*this, from, to);
        AddPelvis();
        AddChainsWith(Stretching());
        ready = Bind();
        PoseBody(source, random, 0.8, 20.0);
    }

    RandomStream random;
};

bool SameLocal(Span<const Transform3f> left, Span<const Transform3f> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize bone = 0; bone < left.Size(); ++bone) {
        if (left[bone].rotation != right[bone].rotation ||
            left[bone].translation != right[bone].translation ||
            left[bone].scale != right[bone].scale) {
            return false;
        }
    }

    return true;
}

} // namespace

// 빠진 본의 칸은 쓰지 않고, 남은 본의 결과는 같다.
TEST(RetargetRunner_KeepsTheRestWhenBonesAreLeftOut) {
    MovingBody body;
    REQUIRE(body.ready);
    (void)body.Run();
    Array<uint16> kept(body.allocator);
    Array<Transform3f> partial(body.allocator);
    const Transform3f untouched(Quat::Identity(), Vec3(7, 7, 7), Vec3::One());
    for (uint32 bone = 0; bone < body.target.Count(); ++bone) {
        REQUIRE(partial.TryPushBack(untouched));
        bool isLeftOut = false;
        for (const StringView name :
             {"spine_2", "neck_0", "head", "clavicle_l", "upperarm_l", "lowerarm_l", "hand_l",
              "finger_l", "clavicle_r", "upperarm_r", "lowerarm_r", "hand_r", "finger_r", "toe_l",
              "foot_l"}) {
            isLeftOut = isLeftOut || body.target.Find(name) == bone;
        }

        if (!isLeftOut) {
            REQUIRE(kept.TryPushBack(static_cast<uint16>(bone)));
        }
    }

    const Array<Transform3f> component = body.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    const RetargetResult answer = body.runner.Run(input, partial.View(), kept.View());
    CHECK(answer.rejectedStep == RetargetResult::None);
    usize next = 0;
    for (uint32 bone = 0; bone < partial.Size(); ++bone) {
        const bool isKept = next < kept.Size() && kept[next] == bone;
        next += isKept ? 1 : 0;
        const Transform3f& expected = isKept ? body.local[bone] : untouched;
        CHECK(partial[bone].translation == expected.translation);
        CHECK(partial[bone].rotation == expected.rotation);
    }

    // 골반까지 빠지면 옮길 것이 없다.
    const uint16 onlyRoot[] = {0};
    CHECK(body.runner.Run(input, partial.View(), onlyRoot).rejectedStep == RetargetResult::None);
    CHECK(partial[0].translation == body.target.reference[0].translation);
}

// 값이 없는 원본 본은 리타깃 pose의 모양으로 부모에 잇는다. 유한하지 않은 본도 그렇고 알린다.
TEST(RetargetRunner_FillsMissingSourceBones) {
    MovingBody body;
    REQUIRE(body.ready);
    const uint32 missing[] = {body.source.Find("spine_1"), body.source.Find("upperarm_l"),
                              body.source.Find("toe_r")};
    Array<Transform3f> component = body.source.PoseComponent();
    Array<uint16> given(body.allocator);
    TestSkeleton& source = body.source;
    for (uint32 bone = 0; bone < source.Count(); ++bone) {
        if (bone != missing[0] && bone != missing[1] && bone != missing[2]) {
            REQUIRE(given.TryPushBack(static_cast<uint16>(bone)));
        }
    }

    // 기대값: 나머지 본은 component 자리에 그대로 있고, 빠진 본만 부모에 이은 pose다. 빠진 본의
    // 자식은 자기 값이 있다.
    Array<Transform3f> filled(body.allocator);
    REQUIRE(filled.TryAppend(component.View()));
    for (const uint32 bone : missing) {
        filled[bone] = Transform3d::MultiplyDiscardShear(
                           source.reference[bone].ToTransform3d(),
                           filled[static_cast<usize>(source.parents[bone])].ToTransform3d())
                           .RoundToTransform3f();
    }

    RetargetInput whole;
    whole.source = filled.View();
    CHECK(body.Run(whole).invalidSourceBone == RetargetResult::None);
    Array<Transform3d> expected(body.allocator);
    REQUIRE(expected.TryAppend(body.result.View()));

    // 값이 없는 칸은 읽지 않는다.
    for (const uint32 bone : missing) {
        component[bone].translation = Vec3(NotANumber, 0, 0);
    }

    RetargetInput partial;
    partial.source = component.View();
    partial.sourceEvaluated = given.View();
    CHECK(body.Run(partial).invalidSourceBone == RetargetResult::None);
    CHECK(NearPose(expected.View(), body.result.View(), 1.0e-3, 1.0e-4));

    RetargetInput broken;
    broken.source = component.View();
    component[missing[1]] = Transform3f(Quat(0, 0, 0, 0), Vec3::Zero(), Vec3::One());
    CHECK(body.Run(broken).invalidSourceBone == missing[0]);
    CHECK(NearPose(expected.View(), body.result.View(), 1.0e-3, 1.0e-4));
}

// 원본에서 움직인 크기는 옮기지 않는다. 자리에는 들어 있다.
TEST(RetargetRunner_IgnoresTheSourceScale) {
    MovingBody body;
    REQUIRE(body.ready);
    Array<Transform3f> component = body.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    (void)body.Run(input);
    Array<Transform3f> expected(body.allocator);
    REQUIRE(expected.TryAppend(body.local.View()));
    for (Transform3f& bone : component) {
        bone.scale = Vec3(3, 0, NotANumber);
    }

    CHECK(body.Run(input).invalidSourceBone == RetargetResult::None);
    CHECK(SameLocal(expected.View(), body.local.View()));
}

TEST(RetargetRunner_RestsStepsAboveTheirLod) {
    RetargetScene scene;
    FillBody(scene.source, {});
    FillBody(scene.target, {});
    ProbeLog every;
    ProbeLog first;
    ProbeLog second;
    scene.AddStep(ProbeStep::Make(every, scene.allocator));
    scene.AddStep(ProbeStep::Make(first, scene.allocator), 0);
    scene.AddStep(ProbeStep::Make(second, scene.allocator), 1);
    REQUIRE(scene.Bind());
    const Array<Transform3f> component = scene.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    input.deltaSeconds = 0.25;
    for (const uint32 lod : {0u, 1u, 2u, 7u}) {
        input.lod = lod;
        (void)scene.Run(input);
    }

    CHECK(every.runs == 4);
    CHECK(first.runs == 1);
    CHECK(second.runs == 2);
    // 쉬는 프레임마다 기억을 지운다.
    CHECK(every.forgets == 0);
    CHECK(first.forgets == 3);
    CHECK(second.forgets == 2);
    CHECK(every.deltaSeconds == 0.25);
    CHECK(every.pelvis.scale == Vec3d::One());
    CHECK(every.pelvis.correction == Vec3d::Zero());

    // 시간이 가지 않은 프레임은 자세를 묻는 것일 뿐이라 기억을 남긴다.
    input.deltaSeconds = 0.0;
    (void)scene.Run(input);
    CHECK(first.forgets == 3 && second.forgets == 2);
    scene.runner.Forget();
    CHECK(every.forgets == 1);
    CHECK(first.forgets == 4);
}

// 골반 step이 LOD로 쉬거나 사슬보다 뒤에 있어도 비율은 같다.
TEST(RetargetRunner_KeepsThePelvisScaleWhenThePelvisRests) {
    for (const bool isPelvisFirst : {false, true}) {
        RetargetScene scene;
        const BodyShape small{.size = 0.5f};
        FillBody(scene.source, {});
        FillBody(scene.target, small);
        AddBodyChains(scene, {}, small);
        RetargetChainSettings settings;
        settings.translationMode = RetargetTranslationMode::GloballyScaled;
        for (const bool isPelvis : {isPelvisFirst, !isPelvisFirst}) {
            if (!isPelvis) {
                scene.AddChainsWith(settings);
                continue;
            }

            auto pelvis =
                UniquePtr<PelvisRetargetStep>::TryMake(scene.allocator, PelvisRetargetSettings{});
            REQUIRE(pelvis.IsOk());
            scene.AddStep(Move(pelvis.Value()), 0);
        }

        REQUIRE(scene.Bind());
        const uint32 chest = scene.source.Find("spine_2");
        scene.source.pose[chest].translation += Vec3(8, 0, 0);
        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        for (const uint32 lod : {0u, 1u}) {
            input.lod = lod;
            (void)scene.Run(input);
            CHECK(Distance(scene.result[scene.target.Find("spine_2")].translation,
                           Vec3d(component[chest].translation) * 0.5) < 1.0e-3);
        }
    }
}

// 옮기지 못한 골반은 고친 거리도 알리지 않는다.
TEST(RetargetRunner_KeepsTheCorrectionWhenThePelvisIsRejected) {
    RetargetScene scene;
    FillBody(scene.source, {});
    FillBody(scene.target, {});
    AddBodyChains(scene, {}, {});
    ProbeLog seen;
    PelvisRetargetSettings settings;
    settings.globalOffset = Vec3(0, 0, 5);
    scene.AddPelvis(settings);
    scene.AddStep(ProbeStep::Make(seen, scene.allocator));
    REQUIRE(scene.Bind());
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    CHECK(Distance(seen.pelvis.correction, Vec3d(0, 0, 5)) < 1.0e-9);
    scene.source.pose[1].translation = Vec3(3.0e38f, 0, 0);
    CHECK(scene.Run().rejectedStep == 0);
    CHECK(seen.pelvis.correction == Vec3d::Zero());
}

// 한 사슬을 옮기지 못해도 나머지 사슬은 옮긴다.
TEST(RetargetRunner_MovesTheOtherChainsAfterARejectedOne) {
    RetargetScene scene;
    FillBody(scene.source, {});
    FillBody(scene.target, {});
    AddBodyChains(scene, {}, {});
    RetargetChainSettings settings;
    settings.translationMode = RetargetTranslationMode::Absolute;
    scene.AddChainsWith(settings);
    REQUIRE(scene.Bind());
    Array<Transform3f> component = scene.source.PoseComponent();
    component[scene.source.Find("spine_1")].translation = Vec3(0, 3.0e38f, 0);
    const uint32 hand = scene.source.Find("hand_l");
    component[hand].translation += Vec3(0, 0, 9);
    RetargetInput input;
    input.source = component.View();
    CHECK(scene.Run(input).rejectedStep == 0);
    CHECK(Distance(scene.result[scene.target.Find("hand_l")].translation,
                   Vec3d(component[hand].translation)) < 1.0e-3);
}

TEST(RetargetRunner_MovesToAnotherRunner) {
    MovingBody body;
    MovingBody other(202);
    REQUIRE(body.ready);
    REQUIRE(other.ready);
    (void)body.Run();
    RetargetRunner runner(other.allocator);
    REQUIRE(runner.Bind(other.binding));
    const Array<Transform3f> component = body.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    Array<Transform3f> local(body.allocator);
    REQUIRE(local.TryResize(body.local.Size()));
    runner = Move(body.runner);
    CHECK(runner.Binding() == body.binding.Get());
    CHECK(runner.Run(input, local.View()).rejectedStep == RetargetResult::None);
    CHECK(SameLocal(local.View(), body.local.View()));
}

// 기억도 옮겨 간다. 옮겨 받은 실행기가 앞에 갖고 있던 기억은 쓰지 않는다.
TEST(RetargetRunner_MovesTheMemory) {
    ProbeLog firstSeen;
    ProbeLog secondSeen;
    RetargetScene first;
    RetargetScene second;
    ProbeLog* const logs[] = {&firstSeen, &secondSeen};
    RetargetScene* const scenes[] = {&first, &second};
    for (usize index = 0; index < 2; ++index) {
        RetargetScene& scene = *scenes[index];
        FillBody(scene.source, {});
        FillBody(scene.target, {});
        AddBodyChains(scene, {}, {});
        scene.AddStep(ProbeStep::Make(*logs[index], scene.allocator));
        REQUIRE(scene.Bind());
    }

    second.runner = Move(first.runner);
    second.runner.Forget();
    CHECK(firstSeen.forgets == 1);
    CHECK(secondSeen.forgets == 0);
    // first의 allocator가 먼저 사라지지 않게 돌려놓는다.
    first.runner = Move(second.runner);
}

// 기준 pose에 0이거나 음수이거나 축마다 다른 크기가 있어도 유한하고, 크기는 그대로다.
TEST(RetargetRunner_StaysFiniteWithOddReferenceScales) {
    for (const Vec3& scale :
         {Vec3(1, 2, 0.5f), Vec3(-1, 1, 1), Vec3(-1, -1, -1), Vec3(0, 1, 1), Vec3(0, 0, 0)}) {
        for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
            RetargetScene scene;
            FillBody(scene.source, {});
            FillBody(scene.target, {});
            TestSkeleton& skeleton = side == RetargetSide::Source ? scene.source : scene.target;
            for (const StringView name : {"root", "spine_1", "upperarm_l"}) {
                skeleton.reference[skeleton.Find(name)].scale = scale;
            }

            skeleton.ResetPose();
            AddBodyChains(scene, {}, {});
            scene.Rig(side).pose.pelvisOffset = Vec3(1, 2, 3);
            scene.AddPelvis();
            scene.AddChainsWith(Stretching());
            REQUIRE(scene.Bind());
            scene.source.Turn(scene.source.Find("upperarm_l"),
                              Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.5));
            (void)scene.Run();
            for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
                CHECK(scene.local[bone].translation.IsFinite());
                CHECK(scene.local[bone].rotation.IsFinite());
                CHECK(Distance(scene.local[bone].scale, scene.target.reference[bone].scale) <
                      1.0e-4f);
            }
        }
    }
}

// 처음 거절된 step을 에셋의 번호로 알리고, 뒤의 step도 돈다.
TEST(RetargetRunner_ReportsTheRejectedStep) {
    RetargetScene scene;
    FillBody(scene.source, {});
    FillBody(scene.target, {});
    ProbeLog good;
    ProbeLog bad;
    bad.succeeds = false;
    ProbeLog last;
    last.succeeds = false;
    for (ProbeLog* const log : {&good, &bad, &last}) {
        scene.AddStep(ProbeStep::Make(*log, scene.allocator));
    }

    // 에셋의 목록에는 꺼진 step이 사이에 있다.
    scene.retarget->steps[1].index = 5;
    scene.retarget->steps[2].index = 6;
    REQUIRE(scene.Bind());
    CHECK(scene.Run().rejectedStep == 5);
    CHECK(last.runs == 1);
    bad.succeeds = true;
    CHECK(scene.Run().rejectedStep == 6);
    last.succeeds = true;
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
}

// 유한하지만 넘치는 값이 들어와도 결과는 유한하다.
TEST(RetargetRunner_StaysFiniteWithHugeInput) {
    MovingBody body;
    REQUIRE(body.ready);
    Array<Transform3f> component = body.source.PoseComponent();
    constexpr float Huge = 3.0e38f;
    component[body.source.Find("pelvis")].translation = Vec3(Huge, -Huge, Huge);
    component[body.source.Find("calf_l")].translation = Vec3(Huge, Huge, Huge);
    RetargetInput input;
    input.source = component.View();
    CHECK(body.Run(input).rejectedStep == 0);
    for (const Transform3f& bone : body.local) {
        CHECK(bone.translation.IsFinite() && bone.rotation.IsFinite());
    }

    // 다음 프레임은 멀쩡하다.
    const Array<Transform3f> good = body.source.PoseComponent();
    input.source = good.View();
    CHECK(body.Run(input).rejectedStep == RetargetResult::None);
}

TEST(RetargetRunner_RunsWithoutAllocating) {
    MovingBody body;
    REQUIRE(body.ready);
    test::NFailAllocator counting(body.allocator);
    {
        RetargetRunner runner(counting);
        REQUIRE(runner.Bind(body.binding));
        CHECK(counting.Attempts() > 0);
        counting.FailFromAttempt(1);
        const Array<Transform3f> component = body.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        for (uint32 frame = 0; frame < 3; ++frame) {
            CHECK(runner.Run(input, body.local.View()).rejectedStep == RetargetResult::None);
            // 같은 것을 다시 연결하는 일도 값싸다.
            CHECK(runner.Bind(body.binding));
        }

        runner.Forget();
        CHECK(counting.Attempts() == 0);
        counting.DisableFailure();
    }
}

TEST(RetargetRunner_KeepsTheOldBindingWithoutMemory) {
    MovingBody body;
    MovingBody other(202);
    REQUIRE(body.ready);
    REQUIRE(other.ready);
    const Array<Transform3f> component = body.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    test::NFailAllocator failing(body.allocator);
    RetargetRunner runner(failing);
    REQUIRE(runner.Bind(body.binding));
    (void)body.Run(input);
    Array<Transform3f> local(body.allocator);
    REQUIRE(local.TryResize(body.local.Size()));
    const uint64 attempts = failing.Attempts();
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto bound = runner.Bind(other.binding);
        failing.DisableFailure();
        if (bound) {
            break;
        }

        ++failures;
        CHECK(bound.Error() == ErrorCode::OutOfMemory);
        CHECK(runner.Binding() == body.binding.Get());
        (void)runner.Run(input, local.View());
        CHECK(SameLocal(local.View(), body.local.View()));
    }

    CHECK(failures > 5);
    CHECK(runner.Bind(other.binding));
    (void)runner.Run(input, local.View());
    CHECK(!SameLocal(local.View(), body.local.View()));
}

TEST(RetargetRunner_SharesTheBindingBetweenThreads) {
    constexpr uint32 ThreadCount = 2;
    constexpr uint32 FrameCount = 60;
    MovingBody body;
    REQUIRE(body.ready);

    struct Character {
        explicit Character(Allocator& allocator) noexcept
            : runner(allocator), component(allocator), local(allocator), poses(allocator) {
        }

        void Run() noexcept {
            for (uint32 frame = 0; frame < FrameCount && isGood; ++frame) {
                for (Transform3f& bone : component) {
                    bone.translation += step;
                }

                RetargetInput input;
                input.source = component.View();
                isGood = runner.Run(input, local.View()).rejectedStep == RetargetResult::None &&
                         poses.TryAppend(local.View()).IsOk();
            }
        }

        static void Entry(void* context) noexcept {
            static_cast<Character*>(context)->Run();
        }

        RetargetRunner runner;
        Array<Transform3f> component;
        Array<Transform3f> local;
        // 프레임마다의 결과다.
        Array<Transform3f> poses;
        Vec3 step;
        bool isGood = true;
    };

    Character together[ThreadCount] = {Character(body.allocator), Character(body.allocator)};
    Character alone[ThreadCount] = {Character(body.allocator), Character(body.allocator)};
    for (uint32 index = 0; index < ThreadCount; ++index) {
        // 둘의 pose가 다르다.
        PoseBody(body.source, body.random, 0.5, 10.0);
        const Array<Transform3f> component = body.source.PoseComponent();
        for (Character* const character : {&together[index], &alone[index]}) {
            REQUIRE(character->runner.Bind(body.binding));
            REQUIRE(character->component.TryAppend(component.View()));
            REQUIRE(character->local.TryResize(body.target.Count()));
            character->step = Vec3(index == 0 ? 1.0f : -2.0f, 0, 0);
        }

        alone[index].Run();
    }

    platform::Thread threads[ThreadCount];
    for (uint32 index = 0; index < ThreadCount; ++index) {
        REQUIRE(threads[index].Start(&Character::Entry, &together[index]) ==
                platform::ThreadStatus::Success);
    }

    for (platform::Thread& thread : threads) {
        REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    }

    for (uint32 index = 0; index < ThreadCount; ++index) {
        CHECK(together[index].isGood && alone[index].isGood);
        CHECK(together[index].poses.Size() == FrameCount * body.target.Count());
        CHECK(SameLocal(together[index].poses.View(), alone[index].poses.View()));
    }

    CHECK(!SameLocal(together[0].poses.View(), together[1].poses.View()));
}

} // namespace rocks::retarget_runner_tests_file
