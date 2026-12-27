#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/StretchChainStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 사슬을 늘이는 step이다(Docs/Design/PoseRetarget 4.3절).
namespace rocks::retarget_stretch_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr StringView ArmBones[] = {"clavicle_l", "upperarm_l", "lowerarm_l", "hand_l"};

struct StretchScene : BoneScene {
    explicit StretchScene(uint64 seed) noexcept : BoneScene(seed), settings(allocator) {
    }

    StretchChainSettings& AddSettings(StringView chain, float match, float scale) noexcept {
        StretchChainSettings one;
        one.chain = Intern(chain);
        one.isEnabled = true;
        one.matchSourceLength = match;
        one.lengthScale = scale;
        ready = ready && settings.chains.TryPushBack(one).IsOk();
        return settings.chains.Last();
    }

    bool BindStretch() noexcept {
        AddBoneStep(StretchChainStep::Make(settings, allocator));
        return BindBones();
    }

    double SourceArmLength() noexcept {
        const Array<Transform3d> now = SourceNow();
        double length = 0.0;
        for (usize link = 1; link < 4; ++link) {
            length += Distance(now[source.Find(ArmBones[link - 1])].translation,
                               now[source.Find(ArmBones[link])].translation);
        }

        return length;
    }

    double ArmLength(Span<const Transform3d> pose) noexcept {
        double length = 0.0;
        for (usize link = 1; link < 4; ++link) {
            length += Distance(pose[target.Find(ArmBones[link - 1])].translation,
                               pose[target.Find(ArmBones[link])].translation);
        }

        return length;
    }

    StretchChainStepSettings settings;
};

} // namespace

// 뼈마다 앞 본에서 온 거리에 같은 배율을 곱한다(UE FIKRetargetStretchChainOp::Run).
TEST(RetargetStretch_MovesBonesAlongTheChain) {
    RandomStream random(801);
    for (uint64 round = 0; round < 40; ++round) {
        StretchScene scene(8000 + round);
        const float match = round % 3 == 0 ? 0.0f : static_cast<float>(random.NextDouble01());
        const float scale = static_cast<float>(0.2 + 1.5 * random.NextDouble01());
        (void)scene.AddSettings("arm_l", match, scale);
        if (round % 2 == 0) {
            scene.TurnRetargetPoses();
        }

        REQUIRE(scene.BindStretch());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        // 원본의 뼈도 늘어난다.
        scene.source.pose[scene.source.Find("hand_l")].translation *= 1.3f;
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
        const double length = scene.ArmLength(scene.before.View());
        const double wanted =
            length + (scene.SourceArmLength() - length) * static_cast<double>(match);
        const double factor = wanted / length * static_cast<double>(scale);
        Vec3d expected = scene.Before("clavicle_l").translation;
        CHECK(scene.IsStill("clavicle_l"));
        for (usize link = 1; link < 4; ++link) {
            const Vec3d bone = scene.Before(ArmBones[link]).translation -
                               scene.Before(ArmBones[link - 1]).translation;
            expected += bone * factor;
            CHECK(ik_test::NearPoint(expected, scene.After(ArmBones[link]).translation, 2.0e-3));
            CHECK(ik_test::NearRotation(scene.Before(ArmBones[link]).rotation,
                                        scene.After(ArmBones[link]).rotation, 1.0e-4));
        }

        CHECK(scene.FollowsParent("finger_l"));
        for (const StringView other : {"spine_2", "hand_r", "head", "toe_l", "finger_r"}) {
            CHECK(scene.IsStill(other));
        }
    }
}

TEST(RetargetStretch_MatchesTheSourceLength) {
    StretchScene scene(802);
    (void)scene.AddSettings("arm_l", 1.0f, 1.0f);
    REQUIRE(scene.BindStretch());
    scene.PoseSource();
    (void)scene.RunBones();
    CHECK(math::Abs(scene.ArmLength(scene.before.View()) - scene.SourceArmLength()) > 1.0);
    CHECK(math::Abs(scene.ArmLength(scene.result.View()) - scene.SourceArmLength()) < 1.0e-3);
}

// 끝 본이 LOD로 빠져도 남은 본의 결과가 같다. 앞에서 사슬을 고르게 늘여 두었어도 같다.
TEST(RetargetStretch_KeepsTheResultWithoutTheEnd) {
    StretchScene scene(803);
    (void)scene.AddSettings("arm_l", 0.0f, 1.6f);
    scene.AddBoneStep(StretchChainStep::Make(scene.settings, scene.allocator));
    scene.settings.chains.Clear();
    (void)scene.AddSettings("arm_l", 0.7f, 1.2f);
    REQUIRE(scene.BindStretch());
    CHECK(scene.binding->Issues().IsEmpty() && scene.binding->Steps().Size() == 5);
    scene.PoseSource();
    (void)scene.RunBones();
    const Array<Transform3d> whole = scene.target.ComponentOf(scene.local.View());
    const StringView hand = "hand_l";
    CHECK(scene.RunBones({&hand, 1}).rejectedStep == RetargetResult::None);
    for (usize link = 0; link < 3; ++link) {
        CHECK(ik_test::NearPoint(whole[scene.target.Find(ArmBones[link])].translation,
                                 scene.After(ArmBones[link]).translation, 1.0e-3));
    }

    // 뼈가 하나도 남지 않거나 사슬이 통째로 빠지면 쉰다.
    for (const StringView gone : {"upperarm_l", "clavicle_l"}) {
        CHECK(scene.RunBones({&gone, 1}).rejectedStep == RetargetResult::None);
        CHECK(scene.IsStill("spine_2"));
    }
}

// 길이를 바꾸지 않는 사슬만 있으면 쉰다.
TEST(RetargetStretch_DropsChainsItWouldNotChange) {
    StretchScene scene(809);
    (void)scene.AddSettings("arm_l", 0.0f, 1.0f);
    (void)scene.AddSettings("leg_l", 0.0f, 1.0f);
    REQUIRE(scene.BindStretch());
    CHECK(scene.binding->Issues().IsEmpty());
    CHECK(scene.binding->Steps().Size() == 3);

    StretchScene one(809);
    (void)one.AddSettings("arm_l", 0.0f, 1.0f);
    (void)one.AddSettings("leg_l", 0.0f, 1.5f);
    REQUIRE(one.BindStretch());
    CHECK(one.binding->Steps().Size() == 4);
    one.PoseSource();
    (void)one.RunBones();
    CHECK(one.IsStill("hand_l"));
    CHECK(!one.IsStill("toe_l"));
}

// 배율이 0이면 한 점에 모인다. 사슬에 길이가 없으면 그대로 둔다.
TEST(RetargetStretch_CollapsesAndSkipsWithoutLength) {
    StretchScene scene(804);
    (void)scene.AddSettings("arm_l", 0.0f, -3.0f);
    REQUIRE(scene.BindStretch());
    scene.PoseSource();
    CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
    CHECK(ik_test::NearPoint(scene.Before("clavicle_l").translation,
                             scene.After("hand_l").translation, 1.0e-3));

    StretchScene point(804);
    for (const StringView bone : {"upperarm_l", "lowerarm_l", "hand_l"}) {
        point.target.reference[point.target.Find(bone)].translation = Vec3::Zero();
    }

    (void)point.AddSettings("arm_l", 1.0f, 2.0f);
    REQUIRE(point.BindStretch());
    point.PoseSource();
    CHECK(point.RunBones().rejectedStep == RetargetResult::None);
    CHECK(point.IsStill("hand_l"));
    CHECK(point.result[point.target.Find("hand_l")].translation.IsFinite());
}

TEST(RetargetStretch_ReportsChainsItCannotUse) {
    StretchScene scene(805);
    // 짝이 없는 대상 사슬이다.
    scene.AddChain(RetargetSide::Target, "neck", "neck_0", "head");
    (void)scene.AddSettings("tail", 0.0f, 2.0f);
    (void)scene.AddSettings("head", 0.0f, 2.0f);
    (void)scene.AddSettings("arm_l", NotANumber, 2.0f);
    (void)scene.AddSettings("arm_r", 0.5f, NotANumber);
    // 길이만 곱하면 원본이 없어도 된다.
    (void)scene.AddSettings("neck", 0.0f, 2.0f);
    (void)scene.AddSettings("neck", 1.0f, 3.0f);
    // 꺼 둔 것은 알리지 않는다.
    scene.AddSettings("wing", NotANumber, 1.0f).isEnabled = false;
    REQUIRE(scene.BindStretch());
    CHECK(scene.CountIssues(Issue::UnmappedChain, "tail") == 1);
    CHECK(scene.CountIssues(Issue::ChainTooShort, "head") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "arm_l") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "arm_r") == 1);
    CHECK(scene.binding->Issues().Size() == 4);
    scene.PoseSource();
    (void)scene.RunBones();
    const Vec3d neck = scene.Before("neck_0").translation;
    CHECK(ik_test::NearPoint(neck + (scene.Before("head").translation - neck) * 2.0,
                             scene.After("head").translation, 1.0e-3));

    StretchScene unmapped(806);
    unmapped.AddChain(RetargetSide::Target, "neck", "neck_0", "head");
    (void)unmapped.AddSettings("neck", 0.5f, 1.0f);
    REQUIRE(unmapped.BindStretch());
    CHECK(unmapped.CountIssues(Issue::UnmappedChain, "neck") == 1);
    CHECK(unmapped.binding->Issues().Last().isResting);
}

// 겹친 사슬은 부모 쪽부터 늘인다. 적은 차례는 상관없다.
TEST(RetargetStretch_DoesNotDependOnTheListOrder) {
    StretchScene first(807);
    StretchScene second(807);
    for (StretchScene* const scene : {&first, &second}) {
        scene->AddChain(RetargetSide::Target, "forearm", "lowerarm_l", "finger_l");
    }

    (void)first.AddSettings("arm_l", 0.0f, 1.5f);
    (void)first.AddSettings("forearm", 0.0f, 0.5f);
    (void)second.AddSettings("forearm", 0.0f, 0.5f);
    (void)second.AddSettings("arm_l", 0.0f, 1.5f);
    for (StretchScene* const scene : {&first, &second}) {
        REQUIRE(scene->BindStretch());
        scene->PoseSource();
        (void)scene->RunBones();
    }

    CHECK(NearPose(first.result.View(), second.result.View(), 1.0e-6, 1.0e-6));
}

TEST(RetargetStretch_FailsWithoutMemory) {
    StretchScene scene(808);
    (void)scene.AddSettings("arm_l", 0.0f, 2.0f);
    const auto make = [&](Allocator& allocator) noexcept {
        return StretchChainStep::Make(scene.settings, allocator).Error();
    };
    test::NFailAllocator counted(scene.allocator);
    CHECK(make(counted) == ErrorCode::None);
    CHECK(counted.Attempts() == 2);
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        failing.FailOnAttempt(attempt);
        CHECK(make(failing) == ErrorCode::OutOfMemory);
    }
}

} // namespace rocks::retarget_stretch_tests_file
