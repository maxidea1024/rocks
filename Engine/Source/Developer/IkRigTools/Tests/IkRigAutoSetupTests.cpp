#include "../../../Runtime/IkRig/Tests/IkRigTestSupport.h"

#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/IkRig.generated.h>
#include <IkRigTools/IkRigAutoSetup.h>
#include <IkRigTools/IkRigChainEdit.h>
#include <IkRigTools/RigTemplateMatch.h>
#include <TestSupport/Test.h>

// 템플릿을 맞춘 결과를 rig에 적는 일의 시험이다(Docs/Design/IkRig 6.15절).

namespace rocks {
namespace {

using ik_test::RigScene;

IkRigChain ChainOf(RigScene& scene, StringView name, StringView start, StringView end,
                   StringView goal) noexcept {
    IkRigChain chain;
    chain.name = scene.Intern(name);
    chain.startBone = scene.Intern(start);
    chain.endBone = scene.Intern(end);
    chain.goal = goal.IsEmpty() ? Name{} : scene.Intern(goal);
    return chain;
}

// 척추와 두 팔, 다리 하나의 결과다.
struct MatchScene : RigScene {
    MatchScene() noexcept : match(env.allocator) {
        match.templateName = "Test";
        match.pelvisBone = Intern("Pelvis");
        match.rootBone = Intern("Root");
        FullBodyIkBone stiff;
        stiff.bone = Intern("Spine");
        stiff.rotationStiffness = 0.75f;
        ready = ready && match.chains.TryPushBack(ChainOf(*this, "Spine", "Spine", "Chest", "")) &&
                match.chains.TryPushBack(
                    ChainOf(*this, "LeftArm", "LeftUpperArm", "LeftHand", "LeftHandIK")) &&
                match.chains.TryPushBack(
                    ChainOf(*this, "RightArm", "RightUpperArm", "RightHand", "RightHandIK")) &&
                match.chains.TryPushBack(
                    ChainOf(*this, "LeftLeg", "LeftThigh", "LeftFoot", "LeftFootIK")) &&
                match.ikBones.TryPushBack(stiff) &&
                match.excludedBones.TryPushBack(Intern("twist"));
    }

    bool AddChain(StringView name, StringView start, StringView end, StringView goal) noexcept {
        return Rig().chains.TryPushBack(ChainOf(*this, name, start, end, goal)).IsOk();
    }

    Result<void> AddGoals(Array<Name>& goals, Array<Name>& loose) noexcept {
        return AddRigTemplateGoals(Rig(), match, body.names, goals, loose);
    }

    RigTemplateMatch match;
};

} // namespace

TEST(IkRigAutoSetup_ReplacesTheChainsAndKeepsTheirGoals) {
    MatchScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("grip", "RightHand");
    REQUIRE(scene.AddChain("Old", "RightLowerArm", "RightHand", "grip"));
    REQUIRE(scene.AddChain("Tail", "Head", "Head", "gone"));
    REQUIRE(ApplyRigTemplateChains(scene.Rig(), scene.match));

    const IkRig& rig = scene.Rig();
    REQUIRE(rig.chains.Size() == 4);
    CHECK(rig.pelvisBone == scene.Intern("Pelvis"));
    CHECK(rig.rootBone == scene.Intern("Root"));
    // 아직 만들지 않은 목표는 적지 않는다.
    CHECK(rig.chains[1].name == scene.Intern("LeftArm"));
    CHECK(rig.chains[1].goal == Name{});
    CHECK(rig.chains[2].goal == scene.Intern("grip"));
    CHECK(rig.chains[3].goal == Name{});
}

TEST(IkRigAutoSetup_AnEmptyMatchChangesNothing) {
    MatchScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddChain("Old", "RightLowerArm", "RightHand", ""));
    scene.Rig().pelvisBone = scene.Intern("Pelvis");
    const RigTemplateMatch empty(scene.env.allocator);
    REQUIRE(ApplyRigTemplateChains(scene.Rig(), empty));
    CHECK(scene.Rig().chains.Size() == 1);
    CHECK(scene.Rig().pelvisBone == scene.Intern("Pelvis"));
}

TEST(IkRigAutoSetup_ChoosesLinkedThenPlacedThenNewGoals) {
    MatchScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("linked", "Head");
    scene.AddGoal("other", "LeftHand");
    scene.AddGoal("placed", "RightHand");
    scene.AddGoal("LeftFootIK", "Head");
    REQUIRE(ApplyRigTemplateChains(scene.Rig(), scene.match));
    scene.Rig().chains[1].goal = scene.Intern("linked");

    Array<Name> goals(scene.env.allocator);
    Array<Name> loose(scene.env.allocator);
    REQUIRE(scene.AddGoals(goals, loose));
    const IkRig& rig = scene.Rig();
    REQUIRE(goals.Size() == 3);
    CHECK(goals[0] == scene.Intern("linked"));
    CHECK(goals[1] == scene.Intern("placed"));
    // 템플릿의 이름을 다른 본의 목표가 쓰고 있으면 번호를 붙인다.
    CHECK(goals[2] == scene.Intern("LeftFootIK_1"));
    REQUIRE(rig.goals.Size() == 5);
    CHECK(rig.goals[4].bone == scene.Intern("LeftFoot"));
    CHECK(rig.chains[2].goal == goals[1]);
    CHECK(rig.chains[3].goal == goals[2]);
    CHECK(loose.IsEmpty());
    REQUIRE(rig.excludedBones.Size() == 1);

    // 다시 불러도 늘지 않는다.
    goals.Clear();
    REQUIRE(scene.AddGoals(goals, loose));
    CHECK(goals.Size() == 3);
    CHECK(scene.Rig().goals.Size() == 5);
    CHECK(scene.Rig().excludedBones.Size() == 1);
}

TEST(IkRigAutoSetup_MakesGoalsWithoutChains) {
    MatchScene scene;
    REQUIRE(scene.ready);
    Array<Name> goals(scene.env.allocator);
    Array<Name> loose(scene.env.allocator);
    REQUIRE(scene.AddGoals(goals, loose));
    CHECK(goals.Size() == 3);
    REQUIRE(loose.Size() == 3);
    CHECK(loose[0] == scene.Intern("LeftArm"));
    CHECK(scene.Rig().goals.Size() == 3);
    CHECK(scene.Rig().chains.IsEmpty());
}

TEST(IkRigAutoSetup_WritesTheSolverOnce) {
    MatchScene scene;
    REQUIRE(scene.ready);
    FullBodyIkSettings settings(scene.env.allocator);
    FullBodyIkGoal kept;
    kept.goal = scene.Intern("a");
    kept.strengthAlpha = 0.5f;
    FullBodyIkBone soft;
    soft.bone = scene.Intern("Spine");
    soft.rotationStiffness = 0.1f;
    REQUIRE(settings.goals.TryPushBack(kept));
    REQUIRE(settings.bones.TryPushBack(soft));

    const Name goals[] = {scene.Intern("a"), scene.Intern("b")};
    for (uint32 round = 0; round < 2; ++round) {
        auto applied = ApplyRigTemplateSolver(settings, scene.match, goals);
        CHECK((applied && applied.Value()));
        REQUIRE(settings.goals.Size() == 2);
        REQUIRE(settings.bones.Size() == 1);
    }

    CHECK(settings.goals[0].strengthAlpha == 0.5f);
    CHECK(settings.goals[0].chainDepth == 2);
    CHECK(settings.goals[1].chainDepth == 2);
    CHECK(settings.bones[0].rotationStiffness == 0.75f);
    CHECK(settings.rootBone == scene.Intern("Pelvis"));
    CHECK(settings.rootBehavior == FullBodyIkRootBehavior::Free);
    CHECK(settings.pullChainAlpha == 0.0f);
    CHECK(settings.subIterations == 10);
}

TEST(IkRigAutoSetup_StopsAtTheGoalsWithoutAPelvis) {
    MatchScene scene;
    REQUIRE(scene.ready);
    scene.match.pelvisBone = Name{};
    Array<Name> goals(scene.env.allocator);
    Array<Name> loose(scene.env.allocator);
    REQUIRE(scene.AddGoals(goals, loose));
    CHECK(scene.Rig().excludedBones.IsEmpty());

    FullBodyIkSettings settings(scene.env.allocator);
    auto applied = ApplyRigTemplateSolver(settings, scene.match, goals.View());
    CHECK((applied && !applied.Value()));
    REQUIRE(settings.goals.Size() == 3);
    CHECK(settings.goals[0].chainDepth == 0);
    CHECK(settings.bones.IsEmpty());
    CHECK(settings.rootBehavior == FullBodyIkRootBehavior::PrePull);
}

} // namespace rocks
