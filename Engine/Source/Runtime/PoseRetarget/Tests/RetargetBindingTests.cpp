#include "RetargetProbeStep.h"
#include "RetargetTestScene.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리타깃을 메시 짝에 연결하는 규칙이다(Docs/Design/PoseRetarget 2.1–2.3절).
namespace rocks::retarget_binding_tests_file {

namespace {

using namespace rocks::retarget_test;
using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

// 사슬을 아직 적지 않은, 같은 모양의 두 몸이다.
struct TwoBodies : RetargetScene {
    TwoBodies() noexcept {
        FillBody(source, {});
        FillBody(target, {});
        Rig(RetargetSide::Source).pelvisBone = Intern("pelvis");
        Rig(RetargetSide::Target).pelvisBone = Intern("pelvis");
    }

    // 양쪽에 같은 이름과 본으로 사슬을 적고 짝짓는다.
    void AddBoth(StringView name, StringView start, StringView end) noexcept {
        AddChain(RetargetSide::Source, name, start, end);
        AddChain(RetargetSide::Target, name, start, end);
        Map(name, name);
    }

    bool IsPaired(usize index, StringView chain) noexcept {
        const RetargetChainPair& pair = binding->ChainPairs()[index];
        return binding->Target().Chains()[pair.target].ChainName() == Intern(chain);
    }
};

const RetargetBindIssue* FindIssue(const RetargetBinding& binding, Issue kind) noexcept {
    for (const RetargetBindIssue& issue : binding.Issues()) {
        if (issue.kind == kind) {
            return &issue;
        }
    }

    return nullptr;
}

} // namespace

// 풀지 못한 사슬만 빠지고 나머지는 돈다.
TEST(RetargetBinding_ReportsBrokenChains) {
    TwoBodies scene;
    const uint32 attach = scene.target.AddVirtual("attach", 1);
    CHECK(attach == scene.target.Count() - 1);
    (void)scene.source.AddVirtual("attach", 1);
    scene.AddBoth("spine", "spine_0", "spine_2");
    scene.AddBoth("tail", "tail_0", "tail_4");
    scene.AddBoth("ear", "head", "ear");
    scene.AddBoth("backwards", "hand_l", "clavicle_l");
    scene.AddBoth("virtual", "attach", "attach");
    scene.Map("spine", "wings");
    scene.Map("wings", "spine");
    scene.Map("nothing", "");
    scene.AddChains();
    REQUIRE(scene.Bind());

    REQUIRE(scene.binding->ChainPairs().Size() == 1);
    CHECK(scene.IsPaired(0, "spine"));
    CHECK(scene.CountIssues(Issue::MissingBone, "tail_0") == 2);
    CHECK(scene.CountIssues(Issue::MissingBone, "ear") == 2);
    CHECK(scene.CountIssues(Issue::NotAnAncestor, "backwards") == 2);
    // 원본의 사슬에는 가상 본이 있어도 된다.
    CHECK(scene.CountIssues(Issue::VirtualBone, "attach") == 1);
    CHECK(FindIssue(*scene.binding, Issue::VirtualBone)->side == RetargetSide::Target);
    CHECK(scene.binding->Source().Chains().Size() == 2);
    // "spine"의 둘째 줄은 쓰지 않으므로 그 원본 사슬도 알리지 않는다.
    CHECK(scene.CountIssues(Issue::MissingChain, "wings") == 1);
    CHECK(FindIssue(*scene.binding, Issue::MissingChain)->side == RetargetSide::Target);
    CHECK(scene.binding->Issues().Size() == 8);
    for (const RetargetBindIssue& issue : scene.binding->Issues()) {
        CHECK(issue.step == RetargetBindIssue::NoStep);
        CHECK(!issue.isResting);
    }

    REQUIRE(scene.binding->Steps().Size() == 1);
    scene.source.Turn(scene.source.Find("spine_1"), Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.5));
    (void)scene.Run();
    const Array<Transform3d> expected = scene.source.ComponentOf(scene.source.pose.View());
    CHECK(NearPose(expected.View().Left(attach), scene.result.View().Left(attach), 1.0e-3, 1.0e-4));
}

TEST(RetargetBinding_ReportsRestingSteps) {
    TwoBodies scene;
    PelvisRetargetSettings missing;
    missing.sourceBone = scene.Intern("hips");
    PelvisRetargetSettings invalid;
    invalid.globalOffset = Vec3(0, NotANumber, 0);
    ProbeLog rests;
    rests.binds = false;
    ProbeLog runs;
    scene.AddPelvis(missing);
    scene.AddPelvis(invalid);
    scene.AddChains();
    scene.AddStep(ProbeStep::Make(rests, scene.allocator));
    scene.AddStep(ProbeStep::Make(runs, scene.allocator));
    REQUIRE(scene.Bind());

    const Span<const RetargetBindIssue> issues = scene.binding->Issues();
    REQUIRE(issues.Size() == 4);
    const Issue kinds[] = {Issue::MissingBone, Issue::InvalidSetting, Issue::NoChains,
                           Issue::NoChains};
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(issues[index].kind == kinds[index]);
        CHECK(issues[index].step == index);
        CHECK(issues[index].isResting);
    }

    CHECK(issues[0].side == RetargetSide::Source);
    CHECK(issues[0].name == scene.Intern("hips"));
    REQUIRE(scene.binding->Steps().Size() == 1);
    CHECK(scene.binding->Steps()[0].index == 4);
    CHECK(rests.works == 0);
    (void)scene.Run();
    CHECK(rests.runs == 0);
    CHECK(runs.runs == 1);
    const Array<Transform3d> reference = scene.target.ComponentOf(scene.target.reference.View());
    CHECK(NearPose(reference.View(), scene.result.View(), 1.0e-4, 1.0e-5));
}

// 바닥에 있는 골반은 알리고, 움직임을 비율 없이 옮긴다.
TEST(RetargetBinding_ReportsAPelvisOnTheFloor) {
    for (const RetargetSide low : {RetargetSide::Source, RetargetSide::Target}) {
        TwoBodies scene;
        TestSkeleton& skeleton = low == RetargetSide::Source ? scene.source : scene.target;
        skeleton.reference[1].translation.z = 0.0f;
        skeleton.ResetPose();
        ProbeLog seen;
        scene.AddPelvis();
        scene.AddStep(ProbeStep::Make(seen, scene.allocator));
        REQUIRE(scene.Bind());
        CHECK(scene.CountIssues(Issue::PelvisOnFloor, "pelvis") == 1);
        const RetargetBindIssue* const issue = FindIssue(*scene.binding, Issue::PelvisOnFloor);
        REQUIRE(issue != nullptr);
        CHECK(issue->side == low);
        CHECK(!issue->isResting);
        CHECK(issue->step == 0);
        scene.source.pose[1].translation += Vec3(5, 6, 7);
        (void)scene.Run();
        CHECK(seen.pelvis.scale == Vec3d::One());
        CHECK(scene.result[1].translation == Vec3d(scene.source.pose[1].translation));
    }
}

// 부모의 사슬이 먼저 돌고, 한 본이 두 사슬에 들면 뒤의 것이 이긴다.
TEST(RetargetBinding_OrdersTheChains) {
    TwoBodies scene;
    scene.AddBoth("leg", "thigh_l", "foot_l");
    scene.AddBoth("long", "spine_0", "spine_2");
    scene.AddBoth("arm", "clavicle_l", "hand_l");
    scene.AddBoth("short", "spine_0", "spine_1");
    RetargetChainSettings still;
    still.chain = scene.Intern("short");
    still.isEnabled = false;
    scene.AddChains({&still, 1});
    REQUIRE(scene.Bind());

    REQUIRE(scene.binding->ChainPairs().Size() == 4);
    const StringView expected[] = {"short", "long", "arm", "leg"};
    // 팔과 다리의 차례는 본 번호가 정한다.
    const bool isArmFirst = scene.target.Find("clavicle_l") < scene.target.Find("thigh_l");
    CHECK(isArmFirst);
    for (usize index = 0; index < 4; ++index) {
        CHECK(scene.IsPaired(index, expected[index]));
    }

    CHECK(scene.CountIssues(Issue::SharedBone, "spine_0") == 1);
    CHECK(scene.CountIssues(Issue::SharedBone, "spine_1") == 1);
    CHECK(scene.binding->Issues().Size() == 2);
    const uint32 bone = scene.source.Find("spine_1");
    scene.source.Turn(bone, Quatd::FromUnitAxisAngle(Vec3d::UnitY(), 0.4));
    (void)scene.Run();
    CHECK(AngularDistance(scene.result[bone].rotation, Quatd(scene.source.pose[bone].rotation)) <
          1.0e-4);
}

// 한 원본 사슬을 여러 대상 사슬이 쓴다.
TEST(RetargetBinding_SharesASourceChain) {
    TwoBodies scene;
    scene.AddChain(RetargetSide::Source, "arm", "clavicle_l", "hand_l");
    scene.AddChain(RetargetSide::Target, "left", "clavicle_l", "hand_l");
    scene.AddChain(RetargetSide::Target, "right", "clavicle_r", "hand_r");
    scene.Map("left", "arm");
    scene.Map("right", "arm");
    scene.AddChains();
    REQUIRE(scene.Bind());
    CHECK(scene.binding->Issues().IsEmpty());
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.5);
    scene.source.Turn(scene.source.Find("upperarm_l"), turn);
    (void)scene.Run();
    CHECK(AngularDistance(scene.result[scene.target.Find("hand_l")].rotation, turn) < 1.0e-4);
    CHECK(AngularDistance(scene.result[scene.target.Find("hand_r")].rotation, turn) < 1.0e-4);
}

// 잘못된 세기를 적은 사슬만 리타깃 pose에 남는다.
TEST(RetargetBinding_SkipsAChainWithInvalidSettings) {
    TwoBodies scene;
    scene.AddBoth("left", "clavicle_l", "hand_l");
    scene.AddBoth("right", "clavicle_r", "hand_r");
    RetargetChainSettings settings[2];
    settings[0].chain = scene.Intern("left");
    settings[0].rotationAlpha = NotANumber;
    settings[1].chain = scene.Intern("right");
    settings[1].rotationAlpha = 7.0f;
    scene.AddChains(settings);
    REQUIRE(scene.Bind());
    CHECK(scene.CountIssues(Issue::InvalidSetting, "left") == 1);
    CHECK(scene.binding->Issues().Size() == 1);
    CHECK(!scene.binding->Issues()[0].isResting);
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.5);
    scene.source.Turn(scene.source.Find("upperarm_l"), turn);
    scene.source.Turn(scene.source.Find("upperarm_r"), turn);
    (void)scene.Run();
    CHECK(AngularDistance(scene.result[scene.target.Find("hand_l")].rotation, Quatd::Identity()) <
          1.0e-4);
    // 1보다 큰 세기는 1이다.
    CHECK(AngularDistance(scene.result[scene.target.Find("hand_r")].rotation, turn) < 1.0e-4);
}

// 리타깃 pose는 메시의 기준 pose에서 골반을 옮기고 적은 본만 돌린 것이다.
TEST(RetargetPose_ChangesTheReference) {
    TwoBodies scene;
    // 부모의 크기가 2라도 메시 공간에서 옮긴다.
    scene.target.reference[0].scale = Vec3(2, 2, 2);
    scene.target.reference[1].translation = Vec3(0, 0, 50);
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.7);
    RetargetPose& pose = scene.Rig(RetargetSide::Target).pose;
    pose.pelvisOffset = Vec3(1, 2, -10);
    const uint32 upper = scene.target.Find("upperarm_l");
    const Quatd before = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.3);
    scene.target.reference[upper].rotation = Quat(before);
    REQUIRE(pose.rotations.TryPushBack({scene.Intern("upperarm_l"), turn}));
    // 메시에 없는 본은 알리지 않는다.
    REQUIRE(pose.rotations.TryPushBack({scene.Intern("tail_0"), turn}));
    REQUIRE(pose.rotations.TryPushBack({scene.Intern("head"), Quatd(0, 0, 0, 0)}));
    REQUIRE(scene.Bind());

    CHECK(scene.CountIssues(Issue::InvalidSetting, "head") == 1);
    CHECK(scene.binding->Issues().Size() == 1);
    (void)scene.Run();
    CHECK(Distance(scene.result[1].translation, Vec3d(1, 2, 90)) < 1.0e-4);
    // 본의 축으로 더 돌린다.
    CHECK(AngularDistance(Quatd(scene.local[upper].rotation), before * turn) < 1.0e-4);
    CHECK(scene.local[0].scale == Vec3(2, 2, 2));
    for (uint32 bone = 2; bone < scene.target.Count(); ++bone) {
        CHECK(scene.local[bone].translation == scene.target.reference[bone].translation);
        CHECK(bone == upper ||
              AngularDistance(Quatd(scene.local[bone].rotation),
                              Quatd(scene.target.reference[bone].rotation)) < 1.0e-4);
    }
}

// 원본은 T자, 대상은 A자다. 리타깃 pose로 팔을 맞추면 T자에서 T자가 나온다.
TEST(RetargetPose_MatchesDifferentReferences) {
    constexpr double Drop = 0.8;
    RetargetScene scene;
    const BodyShape shape;
    FillBody(scene.source, shape);
    FillBody(scene.target, {.armDrop = Drop});
    AddBodyChains(scene, shape, shape);
    scene.AddPelvis();
    scene.AddChains();
    RetargetPose& pose = scene.Rig(RetargetSide::Target).pose;
    REQUIRE(pose.rotations.TryPushBack(
        {scene.Intern("upperarm_r"), Quatd::FromUnitAxisAngle(Vec3d::UnitX(), Drop)}));
    REQUIRE(pose.rotations.TryPushBack(
        {scene.Intern("upperarm_l"), Quatd::FromUnitAxisAngle(Vec3d::UnitX(), -Drop)}));
    REQUIRE(scene.Bind());
    (void)scene.Run();
    const Array<Transform3d> expected = scene.source.ComponentOf(scene.source.pose.View());
    for (const StringView name : {"hand_l", "hand_r", "finger_l", "head", "toe_r"}) {
        CHECK(Distance(scene.result[scene.target.Find(name)].translation,
                       expected[scene.source.Find(name)].translation) < 1.0e-3);
    }
}

TEST(RetargetPose_IgnoresAnOffsetThatIsNotFinite) {
    TwoBodies scene;
    scene.Rig(RetargetSide::Source).pose.pelvisOffset = Vec3(NotANumber, 0, 0);
    REQUIRE(scene.Bind());
    CHECK(scene.CountIssues(Issue::InvalidSetting, "pelvis") == 1);
    CHECK(scene.binding->Issues()[0].side == RetargetSide::Source);
    CHECK(scene.binding->Source().PoseComponent(1).translation == Vec3d(0, 0, 100));
}

TEST(RetargetBinding_RejectsABrokenSkeleton) {
    for (const RetargetSide broken : {RetargetSide::Source, RetargetSide::Target}) {
        TwoBodies scene;
        REQUIRE(scene.ready);
        (broken == RetargetSide::Source ? scene.source : scene.target).parents[3] = 9;
        auto made = BindRetarget(scene.retarget, {scene.source.Input(), scene.target.Input()},
                                 scene.allocator);
        CHECK(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(RetargetBinding_FailsWithoutMemory) {
    TwoBodies scene;
    scene.AddBoth("spine", "spine_0", "spine_2");
    scene.AddBoth("neck", "spine_2", "head");
    scene.AddBoth("tail", "tail_0", "tail_4");
    scene.Map("nothing", "spine");
    REQUIRE(scene.Rig(RetargetSide::Target)
                .pose.rotations.TryPushBack({scene.Intern("head"), Quatd(0, 0, 0, 0)}));
    PelvisRetargetSettings missing;
    missing.sourceBone = scene.Intern("hips");
    ProbeLog seen;
    scene.AddPelvis(missing);
    scene.AddPelvis();
    scene.AddChains();
    scene.AddStep(ProbeStep::Make(seen, scene.allocator));
    REQUIRE(scene.ready);
    const RetargetBindInput input{scene.source.Input(), scene.target.Input()};

    test::NFailAllocator failing(scene.allocator);
    usize issueCount = 0;
    {
        auto whole = BindRetarget(scene.retarget, input, failing);
        REQUIRE(whole.IsOk());
        issueCount = whole.Value()->Issues().Size();
        CHECK(issueCount == 6);
    }

    const uint64 attempts = failing.Attempts();
    CHECK(attempts > 20);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        test::NFailAllocator limited(scene.allocator);
        limited.FailOnAttempt(attempt);
        auto made = BindRetarget(scene.retarget, input, limited);
        limited.DisableFailure();
        CHECK(!made);
        CHECK(made.Error() == ErrorCode::OutOfMemory);
    }
}

TEST(RetargetBindIssue_DescribesEveryKind) {
    StringView before;
    for (const Issue kind :
         {Issue::MissingBone, Issue::NotAnAncestor, Issue::VirtualBone, Issue::MissingChain,
          Issue::SharedBone, Issue::NoChains, Issue::PelvisOnFloor, Issue::InvalidSetting}) {
        const StringView text(DescribeRetargetBindIssue(kind));
        CHECK(!text.IsEmpty());
        CHECK(text != before);
        before = text;
    }
}

} // namespace rocks::retarget_binding_tests_file
