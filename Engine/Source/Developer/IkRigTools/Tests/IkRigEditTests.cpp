#include "../../../Runtime/IkRig/Tests/IkRigTestSupport.h"

#include <Base/Compiler.h>
#include <IkRig/IkRig.generated.h>
#include <IkRigTools/IkRigChainEdit.h>
#include <IkRigTools/IkRigEdit.h>
#include <TestSupport/Test.h>

// rig 객체를 고치는 함수의 시험이다(Docs/Design/IkRig 6.15절).

namespace rocks {
namespace {

using ik_test::RigScene;

StringView TextOf(RigScene& scene, Name name, NameLease& lease) noexcept {
    auto read = scene.body.names.Acquire(name);
    lease = read ? Move(read.Value()) : NameLease{};
    return lease.View();
}

bool HasText(RigScene& scene, const Result<Name>& name, StringView text) noexcept {
    NameLease lease;
    return name && TextOf(scene, name.Value(), lease) == text;
}

void AddChain(RigScene& scene, StringView name, StringView start, StringView end,
              StringView goal = {}) noexcept {
    IkRigChain chain;
    chain.startBone = scene.Intern(start);
    chain.endBone = scene.Intern(end);
    chain.goal = goal.IsEmpty() ? Name{} : scene.Intern(goal);
    scene.ready = scene.ready && AddIkRigChain(scene.Rig(), name, chain, scene.body.names).IsOk();
}

} // namespace

TEST(IkRigEdit_GoalNamesKeepOnlyUsableCharacters) {
    RigScene scene;
    REQUIRE(scene.ready);
    NamePool& names = scene.body.names;
    const IkRig& rig = scene.Rig();
    CHECK(HasText(scene, ChooseIkGoalName(rig, "hand_Goal", names), "hand_Goal"));
    CHECK(HasText(scene, ChooseIkGoalName(rig, "hand.l-Goal 2", names), "hand.l-Goal_2"));
    CHECK(HasText(scene, ChooseIkGoalName(rig, "2hand", names), "_hand"));
    CHECK(HasText(scene, ChooseIkGoalName(rig, "a b/c", names), "a_b_c"));
    CHECK(!ChooseIkGoalName(rig, "", names));

    String longText(scene.env.allocator);
    for (usize index = 0; index < 150; ++index) {
        REQUIRE(longText.TryAppend("g"));
    }

    auto cut = ChooseIkGoalName(rig, longText.View(), names);
    REQUIRE(cut);
    NameLease lease;
    CHECK(TextOf(scene, cut.Value(), lease).ByteCount() == MaxIkGoalNameBytes);
}

TEST(IkRigEdit_GoalNamesCountWhenTheyAreTaken) {
    RigScene scene;
    REQUIRE(scene.ready);
    NamePool& names = scene.body.names;
    IkRig& rig = scene.Rig();
    const Name hand = scene.Intern("RightHand");
    CHECK(HasText(scene, AddIkRigGoal(rig, "hand", hand, names), "hand"));
    CHECK(HasText(scene, AddIkRigGoal(rig, "HAND", hand, names), "HAND_1"));
    CHECK(HasText(scene, AddIkRigGoal(rig, "hand_1", hand, names), "hand_2"));
    REQUIRE(rig.goals.Size() == 3);
    CHECK(rig.goals[2].bone == hand);

    // 자기 이름은 겹친 것이 아니다.
    CHECK(HasText(scene, ChooseIkGoalName(rig, "Hand", names, 0), "Hand"));
    CHECK(HasText(scene, ChooseIkGoalName(rig, "hand", names, 1), "hand_3"));
}

TEST(IkRigEdit_RenamingAGoalRenamesItsChains) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("hand", "RightHand");
    scene.AddGoal("foot", "LeftFoot");
    AddChain(scene, "RightArm", "RightUpperArm", "RightHand", "Hand");
    AddChain(scene, "LeftLeg", "LeftThigh", "LeftFoot", "foot");
    AddChain(scene, "Spine", "Spine", "Chest");
    REQUIRE(scene.ready);

    IkRig& rig = scene.Rig();
    CHECK(RenameIkRigGoal(rig, 0, scene.Intern("grip")));
    CHECK(rig.goals[0].name == scene.Intern("grip"));
    CHECK(rig.chains[0].goal == scene.Intern("grip"));
    CHECK(rig.chains[1].goal == scene.Intern("foot"));
    CHECK(rig.chains[2].goal == Name{});

    // 대소문자만 바꾼 것도 바뀐 것이다.
    CHECK(!RenameIkRigGoal(rig, 0, scene.Intern("grip")));
    CHECK(RenameIkRigGoal(rig, 0, scene.Intern("Grip")));
    NameLease lease;
    CHECK(TextOf(scene, rig.goals[0].name, lease) == "Grip");
    CHECK(TextOf(scene, rig.chains[0].goal, lease) == "Grip");
    CHECK(!RenameIkRigGoal(rig, 2, scene.Intern("none")));
}

TEST(IkRigEdit_ARepeatedOrEmptyGoalNameOwnsNothing) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("hand", "RightHand");
    scene.AddGoal("hand", "LeftHand");
    IkRigGoal unnamed;
    unnamed.bone = scene.Intern("Head");
    IkRig& rig = scene.Rig();
    REQUIRE(rig.goals.TryPushBack(unnamed));
    AddChain(scene, "RightArm", "RightUpperArm", "RightHand", "hand");
    AddChain(scene, "Spine", "Spine", "Chest");
    REQUIRE(scene.ready);

    CHECK(OwnsIkGoalName(rig, 0));
    CHECK(!OwnsIkGoalName(rig, 1));
    CHECK(!OwnsIkGoalName(rig, 2));
    CHECK(!OwnsIkGoalName(rig, 3));

    // 빈 이름을 바꿔도 목표가 없는 사슬은 그대로다.
    CHECK(RenameIkRigGoal(rig, 2, scene.Intern("look")));
    CHECK(rig.chains[1].goal == Name{});
    CHECK(RemoveIkRigGoal(rig, 1));
    CHECK(rig.chains[0].goal == scene.Intern("hand"));
    CHECK(RemoveIkRigGoal(rig, 0));
    CHECK(rig.chains[0].goal == Name{});
    REQUIRE(rig.goals.Size() == 1);
    CHECK(rig.goals[0].name == scene.Intern("look"));
}

TEST(IkRigEdit_MovingAGoalResetsItsPreview) {
    RigScene scene;
    REQUIRE(scene.ready);
    scene.AddGoal("hand", "RightHand");
    IkRig& rig = scene.Rig();
    CHECK(!SetIkRigGoalBone(rig, 0, scene.Intern("RightHand")));
#if ROCKS_WITH_EDITOR_DATA
    rig.goals[0].preview.positionOffset = Vec3d(1.0, 2.0, 3.0);
    rig.goals[0].preview.positionAlpha = 0.5f;
#endif
    CHECK(SetIkRigGoalBone(rig, 0, scene.Intern("LeftHand")));
    CHECK(rig.goals[0].bone == scene.Intern("LeftHand"));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(rig.goals[0].preview.positionOffset == Vec3d::Zero());
    CHECK(rig.goals[0].preview.positionAlpha == 0.5f);
#endif
    CHECK(!SetIkRigGoalBone(rig, 1, scene.Intern("LeftHand")));
}

TEST(IkRigEdit_ExcludesABoneOnce) {
    RigScene scene;
    REQUIRE(scene.ready);
    IkRig& rig = scene.Rig();
    const Name twist = scene.Intern("twist");
    auto added = SetIkRigBoneExcluded(rig, twist, true);
    CHECK((added && added.Value()));
    added = SetIkRigBoneExcluded(rig, twist, true);
    CHECK((added && !added.Value()));
    CHECK(rig.excludedBones.Size() == 1);

    REQUIRE(rig.excludedBones.TryPushBack(twist));
    auto removed = SetIkRigBoneExcluded(rig, twist, false);
    CHECK((removed && removed.Value()));
    CHECK(rig.excludedBones.IsEmpty());
    removed = SetIkRigBoneExcluded(rig, twist, false);
    CHECK((removed && !removed.Value()));
    CHECK(!SetIkRigBoneExcluded(rig, Name{}, true));
}

TEST(IkRigEdit_ChainNamesAreTrimmedAndCounted) {
    RigScene scene;
    REQUIRE(scene.ready);
    NamePool& names = scene.body.names;
    AddChain(scene, "  Left Arm ", "LeftUpperArm", "LeftHand");
    AddChain(scene, "left arm", "LeftUpperArm", "LeftHand");
    REQUIRE(scene.ready);

    IkRig& rig = scene.Rig();
    REQUIRE(rig.chains.Size() == 2);
    NameLease lease;
    CHECK(TextOf(scene, rig.chains[0].name, lease) == "Left Arm");
    CHECK(TextOf(scene, rig.chains[1].name, lease) == "left arm_1");
    CHECK(!ChooseIkRigChainName(rig, "   ", names));
    CHECK(HasText(scene, ChooseIkRigChainName(rig, "LEFT ARM", names, 0), "LEFT ARM"));
    CHECK(RenameIkRigChain(rig, 0, scene.Intern("LEFT ARM")));
    CHECK(!RenameIkRigChain(rig, 0, scene.Intern("LEFT ARM")));
    CHECK(!RenameIkRigChain(rig, 2, scene.Intern("Other")));
}

TEST(IkRigEdit_SortsChainsFromTheRoot) {
    RigScene scene;
    REQUIRE(scene.ready);
    AddChain(scene, "RightArm", "RightUpperArm", "RightHand");
    AddChain(scene, "b", "Spine", "Chest");
    AddChain(scene, "Cape", "cape_01", "cape_03");
    AddChain(scene, "A", "Spine", "Spine");
    AddChain(scene, "LeftArm", "LeftUpperArm", "LeftHand");
    REQUIRE(scene.ready);

    IkRig& rig = scene.Rig();
    auto sorted = SortIkRigChains(rig, scene.body.hierarchy, scene.body.names);
    REQUIRE(sorted);
    CHECK(sorted.Value());
    const StringView expected[] = {"Cape", "A", "b", "LeftArm", "RightArm"};
    REQUIRE(rig.chains.Size() == 5);
    for (usize index = 0; index < 5; ++index) {
        NameLease lease;
        CHECK(TextOf(scene, rig.chains[index].name, lease) == expected[index]);
    }

    sorted = SortIkRigChains(rig, scene.body.hierarchy, scene.body.names);
    CHECK((sorted && !sorted.Value()));
}

} // namespace rocks
