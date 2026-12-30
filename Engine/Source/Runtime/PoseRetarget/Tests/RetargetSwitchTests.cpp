#include "RetargetIkScene.h"
#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetBindingSet.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetRunner.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetVariants.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 실행 중에 프로필을 바꾸는 시험이다(Docs/Design/PoseRetarget 5.2·5.6절).
namespace rocks {

namespace retarget_switch_tests_file {

using namespace retarget_test;
using All = AllRetargetSteps;
using Bound = SharedPtr<const RetargetBinding>;

// 프레임마다 다음 연결로 어떻게 바꾸는지다.
enum class Change : uint8 {
    // 처음 것을 계속 쓴다.
    Never,
    Switch,
    Rebind,
};

// 모든 step이 있는 에셋을 여러 프레임 돌리는 장면이다. 두 발을 모두 고정하고 두 발을 모두 바닥에
// 맞추어, 한쪽만 끌 수 있게 한다.
class SwitchScene : public RetargetProfileScene {
public:
    static constexpr uint32 FrameCount = 24;

    SwitchScene() noexcept
        : steps(*this), variants(registry, Asset(), env.allocator), bindings(env.allocator) {
        ready = ready && steps.ready;
        if (!ready) {
            return;
        }

        NameSteps(steps);
        SpeedPlantGoalSettings foot;
        foot.chain = Intern("leg_r");
        foot.speedCurve = Intern("speed_r");
        FloorGoalSettings sole = steps.floor->settings.chains[0];
        sole.chain = Intern("leg_l");
        // 리타깃 pose에서 발가락 끝이 바닥 아래라 늘 굽힌다.
        for (FloorToeSettings& listed : steps.floor->settings.toes) {
            listed.vertical = -5.0f;
        }

        FloorToeSettings toe = steps.floor->settings.toes[0];
        toe.chain = sole.chain;
        toe.bone = Intern("toe_l");
        ready = steps.plant->settings.chains.TryPushBack(foot).IsOk() &&
                steps.floor->settings.chains.TryPushBack(sole).IsOk() &&
                steps.floor->settings.toes.TryPushBack(toe).IsOk() &&
                steps.filter->settings.bones.TryPushBack(Intern("hand_l")).IsOk();
    }

    Bound Find(std::initializer_list<StringView> profiles) noexcept {
        Name names[MaxActiveProfiles];
        usize count = 0;
        for (const StringView profile : profiles) {
            names[count++] = Intern(profile);
        }

        auto made = variants.Find(access, Span<const Name>(names, count));
        auto bound = made ? bindings.Find(made.Value(), {body.source.Input(), body.target.Input()})
                          : Result<Bound>::Failure(made.Error());
        return bound ? Move(bound.Value()) : Bound();
    }

    // frame의 원본을 만들어 돌린다. 결과의 원본은 frame만으로 정해진다.
    bool Step(RetargetRunner& runner, uint32 frame, Span<Transform3f> out) noexcept {
        RandomStream random(900 + frame);
        body.source.ResetPose();
        PoseBody(body.source, random, 0.4, 10.0);
        const Array<Transform3f> component = body.source.PoseComponent();
        const float speed = frame % 8 < 5 ? 0.0f : 100.0f;
        const RetargetCurve curves[] = {{Intern("speed_l"), speed}, {Intern("speed_r"), speed}};
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = 1.0 / 30.0;
        input.curves = curves;
        return runner.Run(input, out).rejectedStep == RetargetResult::None;
    }

    // 프레임마다 cycle의 다음 것으로 바꾸며 돌린다. 모든 프레임의 결과를 이어 담는다.
    Array<Transform3f> PlayCycle(Span<const Bound> cycle, Change change) noexcept {
        Array<Transform3f> frames(env.allocator);
        RetargetRunner runner(env.allocator);
        const usize bones = body.target.Count();
        ready = ready && frames.TryResize(bones * FrameCount).IsOk();
        for (uint32 frame = 0; ready && frame < FrameCount; ++frame) {
            const Bound& next = cycle[change == Change::Never ? 0 : frame % cycle.Size()];
            ready = next.Get() != nullptr &&
                    (change == Change::Rebind ? runner.Bind(next) : runner.SwitchProfiles(next))
                        .IsOk() &&
                    Step(runner, frame, frames.View().Slice(frame * bones, bones));
        }

        return frames;
    }

    All steps;
    RetargetVariants variants;
    RetargetBindingSet bindings;
};

// bone과 그 자손의 local이 모든 프레임에서 bit까지 같은지다.
bool SameBranch(SwitchScene& scene, const Array<Transform3f>& left, const Array<Transform3f>& right,
                StringView bone) noexcept {
    const uint32 root = scene.body.target.Find(bone);
    const usize bones = scene.body.target.Count();
    bool isSame = left.Size() == right.Size() && !left.IsEmpty();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        int32 at = static_cast<int32>(index % bones);
        while (at > static_cast<int32>(root)) {
            at = scene.body.target.parents[static_cast<usize>(at)];
        }

        isSame =
            at != static_cast<int32>(root) || (left[index].rotation == right[index].rotation &&
                                               left[index].translation == right[index].translation);
    }

    return isSame;
}

// 하는 일이 같은 두 프로필 사이를 프레임마다 오가도 바꾸지 않은 것과 bit까지 같다.
TEST(RetargetSwitch_KeepsEveryMemory) {
    SwitchScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddProfile("A");
    (void)scene.AddProfile("B");
    const Bound cycle[] = {scene.Find({"A"}), scene.Find({"B"})};
    REQUIRE(cycle[0].Get() != nullptr && cycle[1].Get() != nullptr);
    REQUIRE(cycle[0].Get() != cycle[1].Get());
    REQUIRE(cycle[0]->Steps().Size() == All::StepCount);
    const Array<Transform3f> steady = scene.PlayCycle(cycle, Change::Never);
    CHECK(SamePoses(steady, scene.PlayCycle(cycle, Change::Switch)));
    CHECK(!SamePoses(steady, scene.PlayCycle(cycle, Change::Rebind)));
    CHECK(scene.ready);
}

// 기억이 있는 step을 하나만 켜도 같다. 하나가 다른 것의 흠을 가리지 않는다.
TEST(RetargetSwitch_KeepsTheMemoryOfEachStep) {
    enum Kept : uint32 {
        Filter,
        Plant,
        Floor,
        KeptCount
    };
    // 매 프레임 바뀌는 칸이 있어도 같다.
    constexpr uint32 RunCount = KeptCount * 2;
    for (uint32 run = 0; run < RunCount; ++run) {
        const uint32 kept = run % KeptCount;
        SwitchScene scene;
        REQUIRE(scene.ready);
        scene.steps.filter->isEnabled = kept == Filter;
        scene.steps.plant->isEnabled = kept == Plant;
        scene.steps.floor->isEnabled = kept == Floor;
        for (const StringView name : {"A", "B"}) {
            const uint32 profile = scene.AddProfile(name);
            if (run >= KeptCount) {
                constexpr StringView Steps[] = {"Filter", "Plant", "Floor"};
                scene.Drive(profile, Steps[kept], "", "settings.alpha", "alpha", "", "0.8");
            }
        }

        REQUIRE(scene.ready);
        const Bound cycle[] = {scene.Find({"A"}), scene.Find({"B"})};
        REQUIRE(cycle[0].Get() != nullptr && cycle[1].Get() != nullptr);
        const Array<Transform3f> steady = scene.PlayCycle(cycle, Change::Never);
        CHECK(SamePoses(steady, scene.PlayCycle(cycle, Change::Switch)));
        CHECK(!SamePoses(steady, scene.PlayCycle(cycle, Change::Rebind)));
        CHECK(scene.ready);
    }
}

// 프로필이 한 발이나 한 본의 것만 끄면 다른 쪽은 그대로다. 목록에서 앞의 것을 꺼 번호가 밀린다.
TEST(RetargetSwitch_KeepsTheOthersWhenOneTurnsOff) {
    enum Off : uint32 {
        LeftPlant,
        RightToe,
        FirstFilterBone,
        StepBefore,
        GoalStepBefore,
        OffCount
    };
    const struct {
        StringView step;
        StringView chain;
        StringView field;
        StringView value;
        StringView kept;
        StringView changed;
    } cases[OffCount] = {
        {"Plant", "leg_l", "alpha", "0", "thigh_r", "thigh_l"},
        {"Floor", "leg_r", "toeAlpha", "0", "thigh_l", "toe_r"},
        // 본의 차례도 바뀐다: head와 hand_l에서 hand_l과 foot_r로.
        {"Filter", "", "settings.bones[0]", "foot_r", "hand_l", "head"},
        {"Pin", "", "isEnabled", "false", "head", "finger_l"},
        {"Weapon", "", "isEnabled", "false", "thigh_l", "upperarm_l"},
    };
    for (const auto& one : cases) {
        SwitchScene scene;
        REQUIRE(scene.ready);
        scene.steps.stretch->isEnabled = false;
        (void)scene.AddProfile("A");
        scene.Override(scene.AddProfile("Off"), one.step, one.chain, one.field, one.value);
        REQUIRE(scene.ready);
        const Bound cycle[] = {scene.Find({"A"}), scene.Find({"Off"})};
        REQUIRE(cycle[0].Get() != nullptr && cycle[1].Get() != nullptr);
        const Array<Transform3f> steady = scene.PlayCycle(cycle, Change::Never);
        const Array<Transform3f> turned = scene.PlayCycle(cycle, Change::Switch);
        CHECK(SameBranch(scene, steady, turned, one.kept));
        CHECK(!SameBranch(scene, steady, turned, one.changed));
        CHECK(!SameBranch(scene, steady, scene.PlayCycle(cycle, Change::Rebind), one.kept));
        CHECK(scene.ready);
    }
}

// 쉬었다가 다시 켠 step은 새로 시작한다.
TEST(RetargetSwitch_StartsAgainAfterTheStepWasOff) {
    SwitchScene scene;
    REQUIRE(scene.ready);
    scene.steps.plant->isEnabled = false;
    scene.steps.floor->isEnabled = false;
    (void)scene.AddProfile("On");
    scene.Override(scene.AddProfile("Off"), "Filter", "", "isEnabled", "false");
    REQUIRE(scene.ready);
    const Bound on = scene.Find({"On"});
    const Bound off = scene.Find({"Off"});
    REQUIRE(on.Get() != nullptr && off.Get() != nullptr);
    RetargetRunner runner(scene.env.allocator);
    RetargetRunner fresh(scene.env.allocator);
    Array<Transform3f> left(scene.env.allocator);
    Array<Transform3f> right(scene.env.allocator);
    REQUIRE(left.TryResize(scene.body.target.Count()));
    REQUIRE(right.TryResize(scene.body.target.Count()));
    // 연결한 적이 없으면 Bind와 같다.
    REQUIRE(runner.SwitchProfiles(on));
    CHECK(runner.Binding() == on.Get());
    REQUIRE(scene.Step(runner, 0, left.View()));
    REQUIRE(runner.SwitchProfiles(off));
    REQUIRE(scene.Step(runner, 1, left.View()));
    REQUIRE(runner.SwitchProfiles(on));
    REQUIRE(fresh.Bind(on));
    REQUIRE(scene.Step(runner, 2, left.View()));
    REQUIRE(scene.Step(fresh, 2, right.View()));
    CHECK(SamePoses(left, right));

    // 이미 연결한 것이면 기억도 그대로다.
    REQUIRE(runner.SwitchProfiles(on));
    REQUIRE(runner.Bind(on));
    REQUIRE(scene.Step(runner, 3, left.View()));
    REQUIRE(scene.Step(fresh, 3, right.View()));
    CHECK(SamePoses(left, right));
    CHECK(scene.ready);
}

TEST(RetargetSwitch_KeepsTheOldBindingWithoutMemory) {
    SwitchScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddProfile("A");
    (void)scene.AddProfile("B");
    const Bound first = scene.Find({"A"});
    const Bound second = scene.Find({"B"});
    REQUIRE(first.Get() != nullptr && second.Get() != nullptr);
    Array<Transform3f> left(scene.env.allocator);
    Array<Transform3f> right(scene.env.allocator);
    REQUIRE(left.TryResize(scene.body.target.Count()));
    REQUIRE(right.TryResize(scene.body.target.Count()));
    test::NFailAllocator failing(scene.env.allocator);
    RetargetRunner runner(failing);
    RetargetRunner steady(scene.env.allocator);
    REQUIRE(runner.Bind(first));
    REQUIRE(steady.Bind(first));
    const uint64 attempts = failing.Attempts();
    CHECK(attempts > 20);
    uint32 frame = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto changed = runner.SwitchProfiles(second);
        failing.DisableFailure();
        CHECK(!changed && changed.Error() == ErrorCode::OutOfMemory);
        CHECK(runner.Binding() == first.Get());
        REQUIRE(scene.Step(runner, frame, left.View()));
        REQUIRE(scene.Step(steady, frame, right.View()));
        CHECK(SamePoses(left, right));
        ++frame;
    }

    REQUIRE(runner.SwitchProfiles(second));
    REQUIRE(scene.Step(runner, frame, left.View()));
    REQUIRE(scene.Step(steady, frame, right.View()));
    CHECK(SamePoses(left, right));
    CHECK(scene.ready);
}

// 솔버의 기억은 같은 IK rig의 연결을 함께 쓸 때만 이어진다.
TEST(RetargetSwitch_KeepsTheSolverMemoryWithTheSharedRig) {
    IkScene scene(910);
    scene.reach.holds = true;
    scene.AddLimbGoals();
    REQUIRE(scene.BindWithIk());
    const RetargetBindInput meshes{scene.source.Input(), scene.target.Input()};
    RetargetBindInput near = meshes;
    near.siblings = {&scene.binding, 1};
    auto shared = BindRetarget(scene.retarget, near, scene.allocator);
    auto apart = BindRetarget(scene.retarget, meshes, scene.allocator);
    REQUIRE(shared && apart);
    REQUIRE(scene.binding->IkRigs().Size() == 1 && shared.Value()->IkRigs().Size() == 1);
    CHECK(shared.Value()->IkRigs()[0].Get() == scene.binding->IkRigs()[0].Get());
    CHECK(apart.Value()->IkRigs()[0].Get() != scene.binding->IkRigs()[0].Get());

    const uint32 hand = scene.target.Find("hand_l");
    const auto handAfter = [&](const Bound& next, bool switches) noexcept {
        REQUIRE(scene.runner.Bind(scene.binding));
        scene.runner.Forget();
        scene.source.ResetPose();
        (void)scene.Run();
        const Vec3d first = scene.result[hand].translation;
        REQUIRE(switches ? scene.runner.SwitchProfiles(next) : scene.runner.Bind(next));
        scene.source.Turn(scene.source.Find("upperarm_l"),
                          Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.9));
        (void)scene.Run();
        const bool isHeld = Distance(scene.result[hand].translation, first) < 1.0e-3;
        CHECK(isHeld == (switches && next.Get() == shared.Value().Get()));
    };
    handAfter(shared.Value(), true);
    handAfter(shared.Value(), false);
    handAfter(apart.Value(), true);
    CHECK(scene.ready);
}

// 기준 pose나 본이 다른 메시의 연결은 함께 쓰지 않는다.
TEST(RetargetSwitch_SharesNoRigWithAnotherMesh) {
    IkScene scene(911);
    scene.AddLimbGoals();
    REQUIRE(scene.BindWithIk());
    scene.target.reference[5].translation.x += 1.0f;
    RetargetBindInput changed{scene.source.Input(), scene.target.Input()};
    changed.siblings = {&scene.binding, 1};
    auto bound = BindRetarget(scene.retarget, changed, scene.allocator);
    REQUIRE(bound && bound.Value()->IkRigs().Size() == 1);
    CHECK(bound.Value()->IkRigs()[0].Get() != scene.binding->IkRigs()[0].Get());
    CHECK(bound.Value()->IkRigs()[0]->Hierarchy().Matches(scene.target.Input()));
}

// 한 발가락의 줄에 다른 본을 적은 프로필은 그 줄의 기억을 새로 시작한다.
TEST(RetargetSwitch_StartsAgainOnAnotherToe) {
    SwitchScene scene;
    REQUIRE(scene.ready);
    scene.steps.plant->isEnabled = false;
    scene.steps.filter->isEnabled = false;
    (void)scene.AddProfile("A");
    scene.Override(scene.AddProfile("Other"), "Floor", "", "settings.toes[0].bone", "foot_r");
    REQUIRE(scene.ready);
    const Bound first = scene.Find({"A"});
    const Bound other = scene.Find({"Other"});
    REQUIRE(first.Get() != nullptr && other.Get() != nullptr);
    const usize bones = scene.body.target.Count();
    Array<Transform3f> fresh(scene.env.allocator);
    Array<Transform3f> switched(scene.env.allocator);
    REQUIRE(fresh.TryResize(bones) && switched.TryResize(bones));
    RetargetRunner runner(scene.env.allocator);
    REQUIRE(runner.Bind(first));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(scene.Step(runner, frame, switched.View()));
    }

    REQUIRE(runner.SwitchProfiles(other));
    REQUIRE(scene.Step(runner, 4, switched.View()));
    RetargetRunner started(scene.env.allocator);
    REQUIRE(started.Bind(other));
    REQUIRE(scene.Step(started, 4, fresh.View()));
    const uint32 foot = scene.body.target.Find("foot_r");
    const uint32 toe = scene.body.target.Find("toe_l");
    CHECK(switched[foot].rotation == fresh[foot].rotation);
    CHECK(switched[toe].rotation != fresh[toe].rotation);
    CHECK(scene.ready);
}

// 다른 모듈의 step도 MemoryKind와 CarryMemory만 만들면 이어진다.
struct FrameCount final : RetargetStepWork {
    uint32 frames = 0;
};

const uint8 CountingKind = 0;

class CountingStep final : public RetargetStep {
public:
    CountingStep(bool remembers, uint32& seen) noexcept : remembers_(remembers), seen_(seen) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        auto made = UniquePtr<CountingStep>::TryMake(allocator, remembers_, seen_);
        return made ? Result<UniquePtr<RetargetStep>>::Success(Move(made.Value()))
                    : Result<UniquePtr<RetargetStep>>::Failure(made.Error());
    }

    Result<bool> Bind(RetargetBindContext&) noexcept override {
        return Result<bool>::Success(true);
    }

    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override {
        auto made = UniquePtr<FrameCount>::TryMake(allocator);
        return made ? Result<UniquePtr<RetargetStepWork>>::Success(Move(made.Value()))
                    : Result<UniquePtr<RetargetStepWork>>::Failure(made.Error());
    }

    bool Run(RetargetFrame&, RetargetStepWork& work) const noexcept override {
        seen_ = ++static_cast<FrameCount&>(work).frames;
        return true;
    }

    const void* MemoryKind() const noexcept override {
        return remembers_ ? &CountingKind : nullptr;
    }

    void CarryMemory(const RetargetStep&, RetargetStepWork& beforeWork,
                     RetargetStepWork& work) const noexcept override {
        static_cast<FrameCount&>(work).frames = static_cast<FrameCount&>(beforeWork).frames;
    }

private:
    bool remembers_;
    uint32& seen_;
};

class CountingGoalStep final : public RetargetGoalStep {
public:
    CountingGoalStep(bool remembers, uint32& seen) noexcept : remembers_(remembers), seen_(seen) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        auto made = UniquePtr<CountingGoalStep>::TryMake(allocator, remembers_, seen_);
        return made ? Result<UniquePtr<RetargetGoalStep>>::Success(Move(made.Value()))
                    : Result<UniquePtr<RetargetGoalStep>>::Failure(made.Error());
    }

    Result<bool> Bind(RetargetGoalBindContext&) noexcept override {
        return Result<bool>::Success(true);
    }

    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override {
        auto made = UniquePtr<FrameCount>::TryMake(allocator);
        return made ? Result<UniquePtr<RetargetStepWork>>::Success(Move(made.Value()))
                    : Result<UniquePtr<RetargetStepWork>>::Failure(made.Error());
    }

    void Run(RetargetGoalFrame&, RetargetStepWork& work) const noexcept override {
        seen_ = ++static_cast<FrameCount&>(work).frames;
    }

    const void* MemoryKind() const noexcept override {
        return remembers_ ? &CountingKind : nullptr;
    }

    void CarryMemory(const RetargetGoalStep&, RetargetStepWork& beforeWork,
                     RetargetStepWork& work) const noexcept override {
        static_cast<FrameCount&>(work).frames = static_cast<FrameCount&>(beforeWork).frames;
    }

private:
    bool remembers_;
    uint32& seen_;
};

TEST(RetargetSwitch_KeepsTheMemoryOfOtherModules) {
    for (const bool remembers : {true, false}) {
        IkScene scene(912);
        scene.AddLimbGoals();
        uint32 steps = 0;
        uint32 goalSteps = 0;
        auto step = UniquePtr<CountingStep>::TryMake(scene.allocator, remembers, steps);
        auto goalStep = UniquePtr<CountingGoalStep>::TryMake(scene.allocator, remembers, goalSteps);
        REQUIRE(step && goalStep);
        scene.AddStep(Move(step.Value()));
        scene.AddGoalStep(Result<UniquePtr<RetargetGoalStep>>::Success(Move(goalStep.Value())));
        REQUIRE(scene.BindWithIk());
        auto next = BindRetarget(scene.retarget, {scene.source.Input(), scene.target.Input()},
                                 scene.allocator);
        REQUIRE(next);
        (void)scene.Run();
        (void)scene.Run();
        CHECK(steps == 2 && goalSteps == 2);
        REQUIRE(scene.runner.SwitchProfiles(next.Value()));
        (void)scene.Run();
        CHECK(steps == (remembers ? 3 : 1));
        CHECK(goalSteps == (remembers ? 3 : 1));
        CHECK(scene.ready);
    }
}

// 두 연결의 메시가 다르면 기억을 잇지 않는다. 종류나 번호가 다른 step도 같다.
TEST(RetargetSwitch_CarriesNothingBetweenOtherSteps) {
    enum Difference : uint32 {
        None,
        SourceBone,
        TargetBone,
        Index,
        Kind,
        DifferenceCount
    };
    for (uint32 difference = 0; difference < DifferenceCount; ++difference) {
        SwitchScene scene;
        REQUIRE(scene.ready);
        scene.steps.plant->isEnabled = false;
        scene.steps.floor->isEnabled = false;
        const Bound first = scene.Find({});
        REQUIRE(first.Get() != nullptr);
        if (difference == SourceBone) {
            scene.body.source.boneNames[scene.body.source.Find("neck_0")] = scene.Intern("other");
        } else if (difference == TargetBone) {
            scene.body.target.boneNames[scene.body.target.Find("neck_0")] = scene.Intern("other");
        }

        // step 목록을 고친 것처럼 번호를 바꾼다. 모두 하나씩 밀거나, 필터와 IK의 번호를 바꾼다.
        auto made = scene.variants.Find(scene.access, {});
        REQUIRE(made);
        auto copied =
            SharedPtr<RetargetTemplate>::TryMake(scene.env.allocator, scene.env.allocator);
        REQUIRE(copied);
        RetargetTemplate& next = *copied.Value();
        const auto copyRig = [](const RetargetRig& from, RetargetRig& to) noexcept {
            to.pelvisBone = from.pelvisBone;
            to.rootBone = from.rootBone;
            return to.chains.TryAppend(from.chains.View()).IsOk();
        };
        REQUIRE(copyRig(made.Value()->source, next.source));
        REQUIRE(copyRig(made.Value()->target, next.target));
        REQUIRE(next.chainMap.TryAppend(made.Value()->chainMap.View()));
        for (const RetargetTemplate::Step& step : made.Value()->steps) {
            uint32 index = step.index;
            if (difference == Index) {
                ++index;
            } else if (difference == Kind && index == All::Ik) {
                index = All::Filter;
            } else if (difference == Kind && index == All::Filter) {
                index = All::Ik;
            }

            auto cloned = step.step->CloneUnbound(scene.env.allocator);
            REQUIRE(cloned);
            REQUIRE(next.steps.TryPushBack(
                RetargetTemplate::Step{index, step.lodLimit, Move(cloned.Value())}));
        }

        const Bound second = scene.BindTo(SharedPtr<const RetargetTemplate>(Move(copied.Value())));
        REQUIRE(second.Get() != nullptr && second->Steps().Size() == All::StepCount);
        RetargetRunner runner(scene.env.allocator);
        RetargetRunner fresh(scene.env.allocator);
        Array<Transform3f> left(scene.env.allocator);
        Array<Transform3f> right(scene.env.allocator);
        REQUIRE(left.TryResize(scene.body.target.Count()));
        REQUIRE(right.TryResize(scene.body.target.Count()));
        REQUIRE(runner.Bind(first));
        REQUIRE(scene.Step(runner, 0, left.View()));
        REQUIRE(runner.SwitchProfiles(second));
        REQUIRE(fresh.Bind(second));
        REQUIRE(scene.Step(runner, 1, left.View()));
        REQUIRE(scene.Step(fresh, 1, right.View()));
        CHECK(SamePoses(left, right) == (difference != None));
        CHECK(scene.ready);
    }
}

} // namespace retarget_switch_tests_file

} // namespace rocks
