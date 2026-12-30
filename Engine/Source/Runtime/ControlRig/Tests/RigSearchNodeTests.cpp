#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigElementFilter.h>
#include <ControlRig/RigTextMatch.h>

// 계층에서 요소를 찾는 노드와 요소의 배열을 다루는 노드를 시험한다(Docs/Design/ControlRig 9.7절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_search_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView SearchNodes[] = {
    "Rig.GetItems",           "Rig.GetChildren", "Rig.GetParents", "Rig.GetParent",
    "Rig.GetSiblings",        "Rig.GetChain",    "Rig.ItemExists", "Rig.FindClosestItem",
    "Rig.GetParentIndices",   "Rig.MakeItem",    "Rig.BreakItem",  "Rig.ReplaceItems",
    "Rig.GetFirstChildChain",
};

constexpr int32 FilterOf(RigElementFilter filter) noexcept {
    return static_cast<int32>(filter);
}

// 팔과 다리다. 팔의 손가락은 피벗을 사이에 두고 이어진다.
struct SearchScene : RigNodeProbe {
    explicit SearchScene(StringView key) noexcept : RigNodeProbe(key, Type::Float) {
        CHECK(builder.AddCurve(Text("arm_smile")));
        curve = hierarchy.Find({RigElementKind::Curve, Text("arm_smile")});
        CHECK(builder.AddParent(sword, leg, RigParentWeight(0.0), RigParentChange::KeepLocal));
    }

    uint32 root = Bone("root", NoElement, At(0.0, 0.0, 0.0));
    uint32 arm = Bone("arm_l", root, At(1.0, 0.0, 0.0));
    uint32 leg = Bone("leg_l", root, At(0.0, 1.0, 0.0));
    uint32 knuckle = Pivot("knuckle", arm, At(1.0, 0.0, 0.0));
    uint32 finger = Bone("Arm_finger", knuckle, At(1.0, 0.0, 0.0));
    uint32 sword = Control("sword", arm, RigControlType::Transform, At(0.0, 0.0, 1.0));
    uint32 other = Pivot("other", NoElement, At(50.0, 0.0, 0.0));
    uint32 curve = NoElement;
};

} // namespace

} // namespace rig_search_node_tests_file

namespace rocks::rig_test {

Span<const StringView> SearchNodeTests() noexcept {
    return rig_search_node_tests_file::SearchNodes;
}

} // namespace rocks::rig_test

namespace rig_search_node_tests_file {

TEST(RigSearchNodes_ItemsByNameAndKind) {
    SearchScene scene("Rig.GetItems");
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Gives(0, scene.root, scene.arm, scene.leg, scene.knuckle, scene.finger, scene.sword,
                      scene.other, scene.curve));

    // 글이 들어 있으면 되고 대소문자는 구별하지 않는다.
    scene.Input(0).Get<Name>() = scene.Text("ARM");
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Gives(0, scene.arm, scene.finger, scene.curve));
    scene.Input(1).Get<int32>() = FilterOf(RigElementFilter::Bone);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.arm, scene.finger));

    // 와일드카드가 있으면 이름 전체를 견준다.
    scene.Input(1).Get<int32>() = FilterOf(RigElementFilter::All);
    scene.Input(0).Get<Name>() = scene.Text("*_l");
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.arm, scene.leg));
    scene.Input(0).Get<Name>() = scene.Text("?rm_*");
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.arm, scene.finger, scene.curve));
    scene.Input(0).Get<Name>() = scene.Text("?rm");
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0));

    scene.Input(0).Get<Name>() = Name();
    scene.Input(1).Get<int32>() = FilterOf(RigElementFilter::Control);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.sword));
    scene.Input(1).Get<int32>() = FilterOf(RigElementFilter::Curve);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.curve));
}

// 기억한 글은 요소의 이름과 번호가 바뀌면 다시 읽는다.
TEST(RigSearchNodes_NamesFollowTheHierarchy) {
    SearchScene scene("Rig.GetItems");
    scene.Input(0).Get<Name>() = scene.Text("arm");
    scene.Input(1).Get<int32>() = FilterOf(RigElementFilter::Bone);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.arm, scene.finger));
    CHECK(scene.builder.Rename(scene.arm, scene.Text("upper")));
    CHECK(scene.builder.Rename(scene.leg, scene.Text("arm_2")));
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.leg, scene.finger));
    scene.builder.Remove(scene.arm);
    // 뒤의 번호가 하나씩 당겨진다.
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.leg - 1, scene.finger - 1));

    // 글을 담을 자리가 없으면 알리고, 다음에는 된다.
    SearchScene fails("Rig.GetItems");
    fails.Input(0).Get<Name>() = fails.Text("arm");
    fails.counting.FailFromAttempt(1);
    const RigExecuteResult failed = fails.Run();
    CHECK(failed.failureCount != 0 && failed.firstFailure.error == RigNodeError::OutOfMemory);
    fails.counting.DisableFailure();
    CHECK(fails.Run().failureCount == 0 && fails.Gives(0, fails.arm, fails.finger, fails.curve));
}

TEST(RigSearchNodes_ChildrenGoThroughOtherKinds) {
    SearchScene scene("Rig.GetChildren");
    scene.Aim(0, scene.arm);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.knuckle, scene.sword));
    scene.Input(2).Get<bool>() = true;
    CHECK(scene.Run().failureCount == 0 &&
          scene.Gives(0, scene.knuckle, scene.sword, scene.finger));
    scene.Input(3).Get<int32>() = FilterOf(RigElementFilter::Bone);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.finger));
    scene.Input(1).Get<bool>() = true;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.arm, scene.finger));

    // 가중이 0인 부모를 따르는 것이 아니다.
    scene.Aim(0, scene.leg);
    scene.Input(3).Get<int32>() = FilterOf(RigElementFilter::All);
    scene.Input(1).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0));
    CHECK(scene.hierarchy.SwitchParent(scene.sword, scene.leg));
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.sword));

    scene.Aim(0, NoElement);
    CHECK(scene.Run().firstFailure.error == RigNodeError::MissingElement && scene.Gives(0));
}

TEST(RigSearchNodes_ParentsAndSiblings) {
    SearchScene parents("Rig.GetParents");
    parents.Aim(0, parents.finger);
    CHECK(parents.Run().failureCount == 0 &&
          parents.Gives(0, parents.root, parents.arm, parents.knuckle));
    parents.Input(1).Get<bool>() = true;
    parents.Input(2).Get<bool>() = true;
    CHECK(parents.Run().failureCount == 0 &&
          parents.Gives(0, parents.finger, parents.knuckle, parents.arm, parents.root));

    SearchScene parent("Rig.GetParent");
    parent.Aim(0, parent.sword);
    CHECK(parent.Run().failureCount == 0);
    CHECK(parent.Output(0).Get<RigElementRef>().key == parent.hierarchy.Key(parent.arm) &&
          parent.Output(1).Get<bool>());
    CHECK(parent.hierarchy.SwitchParent(parent.sword, parent.leg));
    CHECK(parent.Run().failureCount == 0 &&
          parent.Output(0).Get<RigElementRef>().key == parent.hierarchy.Key(parent.leg));
    parent.Aim(0, parent.root);
    CHECK(parent.Run().failureCount == 0 && !parent.Output(1).Get<bool>() &&
          parent.Output(0).Get<RigElementRef>().key.name.IsNone());

    SearchScene siblings("Rig.GetSiblings");
    siblings.Aim(0, siblings.arm);
    CHECK(siblings.Run().failureCount == 0 && siblings.Gives(0, siblings.leg));
    siblings.Input(1).Get<bool>() = true;
    CHECK(siblings.Run().failureCount == 0 && siblings.Gives(0, siblings.arm, siblings.leg));
    siblings.Aim(0, siblings.root);
    CHECK(siblings.Run().failureCount == 0 && siblings.Gives(0, siblings.root, siblings.other));
    siblings.Aim(0, siblings.curve);
    CHECK(siblings.Run().failureCount == 0 && siblings.Gives(0));
}

TEST(RigSearchNodes_ChainsNeedAPath) {
    SearchScene scene("Rig.GetChain");
    scene.Aim(0, scene.root);
    scene.Aim(1, scene.finger);
    CHECK(scene.Run().failureCount == 0 &&
          scene.Gives(0, scene.root, scene.arm, scene.knuckle, scene.finger));
    scene.Input(2).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.arm, scene.knuckle, scene.finger));
    scene.Input(3).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.arm, scene.knuckle));
    scene.Input(4).Get<bool>() = true;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.knuckle, scene.arm));

    // 양쪽이 같으면 하나이고, 한쪽이라도 빼면 없다.
    scene.Aim(1, scene.root);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0));
    scene.Input(2).Get<bool>() = true;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0));
    scene.Input(3).Get<bool>() = true;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.root));

    scene.Aim(0, scene.leg);
    scene.Aim(1, scene.finger);
    CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, scene.hierarchy.Key(scene.finger)));
    CHECK(scene.Gives(0));
}

// 갈라지면 번호가 가장 작은 자식을 따라간다.
TEST(RigSearchNodes_FirstChildChainsGoToTheEnd) {
    SearchScene scene("Rig.GetFirstChildChain");
    scene.Aim(0, scene.root);
    CHECK(scene.Run().failureCount == 0 &&
          scene.Gives(0, scene.root, scene.arm, scene.knuckle, scene.finger));
    scene.Aim(0, scene.finger);
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, scene.finger));
    scene.Aim(0, uint32{NoElement});
    CHECK(scene.Run().firstFailure.error == RigNodeError::MissingElement);
    CHECK(scene.Gives(0));
}

TEST(RigItemNodes_ExistMakeAndBreak) {
    SearchScene exists("Rig.ItemExists");
    exists.Aim(0, exists.arm);
    CHECK(exists.Run().failureCount == 0 && exists.Output(0).Get<bool>());
    exists.Input(0).Get<RigElementRef>() = {{RigElementKind::Pivot, exists.Text("arm_l")}};
    CHECK(exists.Run().failureCount == 0 && !exists.Output(0).Get<bool>());

    SearchScene make("Rig.MakeItem");
    make.Input(0).Get<int32>() = static_cast<int32>(RigElementKind::Control);
    make.Input(1).Get<Name>() = make.Text("nowhere");
    CHECK(make.Run().failureCount == 0);
    CHECK(make.Output(0).Get<RigElementRef>().key ==
          (RigElementKey{RigElementKind::Control, make.Text("nowhere")}));
    make.Input(0).Get<int32>() = 99;
    CHECK(make.Run().firstFailure.error == RigNodeError::InvalidValue);

    SearchScene split("Rig.BreakItem");
    split.Aim(0, split.sword);
    CHECK(split.Run().failureCount == 0);
    CHECK(split.Output(0).Get<int32>() == static_cast<int32>(RigElementKind::Control) &&
          split.Output(1).Get<Name>() == split.Text("sword"));
}

TEST(RigItemNodes_ClosestItem) {
    SearchScene scene("Rig.FindClosestItem");
    CHECK(scene.Run().failureCount == 0 && scene.Output(1).Get<int32>() == -1 &&
          !scene.Output(3).Get<bool>());

    // arm은 (1, 0, 0), leg는 (0, 1, 0), finger는 (3, 0, 0)이다.
    scene.AimAll(0, scene.finger, scene.leg, scene.arm);
    scene.Input(1).Get<Vec3d>() = Vec3d(1.0, 0.0, 2.0);
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Output(0).Get<RigElementRef>().key == scene.hierarchy.Key(scene.arm) &&
          scene.Output(1).Get<int32>() == 2 && scene.Output(2).Get<double>() == 2.0 &&
          scene.Output(3).Get<bool>());

    // 같은 거리면 앞의 것이다.
    scene.Input(1).Get<Vec3d>() = Vec3d(0.0, 0.0, 0.0);
    CHECK(scene.Run().failureCount == 0 && scene.Output(1).Get<int32>() == 1);

    // 커브는 자리가 없다. 알리고 나머지에서 찾는다.
    scene.AimAll(0, scene.curve, scene.finger);
    CHECK(IsFailure(scene.Run(), RigNodeError::WrongElementKind, scene.hierarchy.Key(scene.curve)));
    CHECK(scene.Output(1).Get<int32>() == 1 && scene.Output(3).Get<bool>());

    scene.Input(1).Get<Vec3d>().y = NotNumber;
    CHECK(scene.Run().firstFailure.error == RigNodeError::NotFinite &&
          !scene.Output(3).Get<bool>());
}

// 넘친 자리가 앞에 있어도 고르지 않는다.
TEST(RigItemNodes_ClosestSkipsOverflow) {
    SearchScene scene("Rig.FindClosestItem");
    Transform3d large = Transform3d::Identity();
    large.scale = Vec3d::Splat(1.0e200);
    const uint32 parent = scene.Bone("large", NoElement, large);
    const uint32 lost = scene.Bone("lost", parent, At(1.0e200, 0.0, 0.0));
    REQUIRE(!scene.Global(lost).translation.IsFinite());
    scene.AimAll(0, lost, scene.arm);
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, scene.hierarchy.Key(lost)));
    CHECK(scene.Output(0).Get<RigElementRef>().key == scene.hierarchy.Key(scene.arm) &&
          scene.Output(1).Get<int32>() == 1 && scene.Output(2).Get<double>() == 1.0);
    scene.AimAll(0, lost);
    CHECK(scene.Run().failureCount == 1 && !scene.Output(3).Get<bool>() &&
          scene.Output(1).Get<int32>() == -1);
}

TEST(RigItemNodes_ParentIndices) {
    SearchScene scene("Rig.GetParentIndices");
    // knuckle이 없으므로 finger의 조상은 arm이다. arm이 두 번 있으면 앞의 자리다.
    scene.AimAll(0, scene.finger, scene.arm, scene.arm, scene.root, scene.other, scene.curve);
    CHECK(scene.Run().failureCount == 0);
    const Span<const int32> found = scene.Output(0).AsArray().Values<int32>();
    const int32 expected[] = {1, 3, 3, -1, -1, -1};
    CHECK(found.Size() == 6);
    for (uint32 index = 0; index < 6 && found.Size() == 6; ++index) {
        CHECK(found[index] == expected[index]);
    }

    scene.AimAll(0, scene.arm, NoElement, scene.root);
    CHECK(scene.Run().firstFailure.error == RigNodeError::MissingElement);
    const Span<const int32> partial = scene.Output(0).AsArray().Values<int32>();
    CHECK(partial.Size() == 3 && partial[0] == 2 && partial[1] == -1 && partial[2] == -1);
}

TEST(RigItemNodes_ReplaceNames) {
    SearchScene scene("Rig.ReplaceItems");
    const uint32 right = scene.Bone("leg_r", scene.root, At(0.0, -1.0, 0.0));
    scene.AimAll(0, scene.leg, scene.arm, scene.sword);
    scene.Input(1).Get<Name>() = scene.Text("_L");
    scene.Input(2).Get<Name>() = scene.Text("_r");
    scene.Input(3).Get<int32>() = static_cast<int32>(RigTextMatch::End);
    CHECK(scene.Run().failureCount == 0);
    const Span<const RigElementRef> found = scene.Output(0).AsArray().Values<RigElementRef>();
    CHECK(found.Size() == 3);
    if (found.Size() == 3) {
        CHECK(found[0].key == scene.hierarchy.Key(right) && found[0].lastFound == right);
        // rig에 없어도 이름을 바꾸어 남긴다. 왼쪽과 번호가 맞는다.
        CHECK(found[1].key == (RigElementKey{RigElementKind::Bone, scene.Text("arm_r")}) &&
              found[1].lastFound == NoElement);
        CHECK(found[2].key == scene.hierarchy.Key(scene.sword));
    }

    scene.Input(4).Get<bool>() = true;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0, right, scene.sword));
}

// 이름이 되지 못하는 글이면 어느 항목인지 함께 알린다.
TEST(RigItemNodes_ReplaceReportsTheItem) {
    SearchScene scene("Rig.ReplaceItems");
    const uint32 numbered = scene.Bone("hand_7", scene.root, At(0.0, 0.0, 0.0));
    scene.AimAll(0, scene.arm, numbered);
    scene.Input(1).Get<Name>() = scene.Text("hand");
    CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, scene.hierarchy.Key(numbered)));
    // "_7"은 이름 풀에서 빈 이름이다.
    CHECK(scene.Text("_7").IsNone());
}

// 찾는 노드는 훑은 만큼을 센다.
TEST(RigSearchNodes_SearchesSpendInstructions) {
    for (const StringView key :
         {"Rig.GetItems", "Rig.GetChildren", "Rig.GetParents", "Rig.GetSiblings", "Rig.GetChain",
          "Rig.GetFirstChildChain", "Rig.GetItemsWithTags", "Rig.GetItemsWithMetadata"}) {
        SearchScene scene(key);
        for (uint32 index = 0; index < 500; ++index) {
            (void)scene.Bone(scene.Numbered("extra", index), scene.other, At(1.0, 0.0, 0.0));
        }

        if (key == "Rig.GetChain") {
            scene.Aim(1, scene.arm);
        }

        if (scene.Input(0).Type() == Type::Element) {
            scene.Aim(0, scene.arm);
        }

        scene.input.maxInstructions = 400;
        CHECK(!scene.Run().isComplete);
        scene.input.maxInstructions = 5000;
        CHECK(scene.Run().isComplete);
    }
}

// 무작위 계층에서 따르는 요소를 하나씩 물어 모은 것과 견준다.
TEST(RigHierarchy_CollectFollowersMatchesTheParents) {
    RandomStream random(909);
    for (uint32 round = 0; round < 30; ++round) {
        RigScene scene;
        constexpr uint32 Count = 24;
        for (uint32 index = 0; index < Count; ++index) {
            const uint32 parent = index == 0 || random.NextUInt32Below(4) == 0
                                      ? NoElement
                                      : random.NextUInt32Below(index);
            CHECK(scene.builder.AddPivot(scene.Numbered("e", index), parent, At(1.0, 0.0, 0.0)));
            if (index > 2 && random.NextUInt32Below(3) == 0) {
                (void)scene.builder.AddParent(index, random.NextUInt32Below(index),
                                              RigParentWeight(random.NextUInt32Below(2) * 1.0));
            }
        }

        const RigHierarchy& rig = scene.hierarchy;
        for (uint32 element = 0; element < Count; ++element) {
            for (const bool isRecursive : {false, true}) {
                uint32 found[Count];
                const uint32 count =
                    rig.CollectFollowers(element, isRecursive, found, RigPoseKind::Current);
                bool isFound[Count] = {};
                for (uint32 index = 0; index < count; ++index) {
                    CHECK(!isFound[found[index]] && found[index] != element);
                    isFound[found[index]] = true;
                }

                for (uint32 other = 0; other < Count; ++other) {
                    bool isExpected = other != element && rig.DependsOn(other, element);
                    if (!isRecursive) {
                        isExpected = false;
                        for (uint32 index = 0; index < rig.ParentCount(other); ++index) {
                            isExpected =
                                isExpected || (rig.Parent(other, index) == element &&
                                               rig.ParentWeight(other, index).AffectsAny());
                        }
                    }

                    CHECK(isFound[other] == isExpected);
                }
            }
        }
    }
}

} // namespace rig_search_node_tests_file
