#include "RigModuleScene.h"
#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigDebugOutput.h>
#include <ControlRig/RigElementFilter.h>
#include <ControlRig/RigItemScopeProperties.generated.h>
#include <ControlRig/RigMetadataScopeProperties.generated.h>
#include <ControlRig/RigTextMatch.h>

// 조립 rig의 모듈 안에서 도는 노드를 시험한다(Docs/Design/ControlRig 18.3, 18.9절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_module_node_tests_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoModule = RigHierarchy::NoModule;
constexpr auto Connector = RigElementKind::Connector;
constexpr RigMetadataScope Scopes[] = {RigMetadataScope::Module, RigMetadataScope::Parent,
                                       RigMetadataScope::Root, RigMetadataScope::Named,
                                       RigMetadataScope::Rig};

RigNodeSettings WholeRig() noexcept {
    return RigNodeSettings::With<RigItemScopeProperties>(
        [](auto& writer) noexcept { CHECK(writer.WriteBool("isWholeRig", true)); });
}

RigNodeSettings ScopeOf(RigMetadataScope scope) noexcept {
    return RigNodeSettings::With<RigMetadataScopeProperties>(
        [scope](auto& writer) noexcept { CHECK(writer.WriteEnum("scope", scope)); });
}

RigNodeSettings ScopeOf(RigMetadataScope scope, RigMetadataType type) noexcept {
    return RigNodeSettings::With<RigMetadataProperties>([scope, type](auto& writer) noexcept {
        CHECK(writer.WriteEnum("type", type));
        CHECK(writer.WriteEnum("scope", scope));
    });
}

// left에서 scope가 고르는 모듈이다. Named는 right를 적는다.
uint32 OwnerOf(const RigModuleScene& scene, RigMetadataScope scope) noexcept {
    switch (scope) {
    case RigMetadataScope::Module:
        return scene.left;
    case RigMetadataScope::Parent:
    case RigMetadataScope::Root:
        return scene.spine;
    case RigMetadataScope::Named:
        return scene.right;
    case RigMetadataScope::Rig:
        break;
    }

    return NoModule;
}

// Named의 핀에 이름을 적는다. 핀은 입력의 끝이다.
void NameModule(RigModuleScene& scene, StringView name) noexcept {
    scene.Input(static_cast<uint32>(scene.inputs.Size()) - 1).Get<Name>() = scene.Text(name);
}

RigPoseItem PoseOf(const RigElementRef& element, double x) noexcept {
    RigPoseItem item;
    item.element = element;
    item.local = At(x, 0.0, 0.0);
    item.global = At(x, 0.0, 0.0);
    return item;
}

} // namespace

TEST(RigModuleNodes_NamesAreReadFromTheModule) {
    RigModuleScene scene("Rig.BreakItem");
    // 핀의 값을 그대로 두고 모듈을 바꿔 가며 부른다. 앞의 모듈이 찾은 번호가 남아 있어도 답이 맞다.
    scene.Write(0, "hand");
    for (uint32 round = 0; round < 2; ++round) {
        for (const uint32 module : {scene.left, scene.right, scene.spine, NoModule}) {
            const uint32 expected = module == scene.left    ? scene.leftHand
                                    : module == scene.right ? scene.rightHand
                                                            : scene.hand;
            CHECK(scene.RunIn(module).failureCount == 0);
            CHECK(scene.Output(0).Get<int32>() == static_cast<int32>(RigElementKind::Bone) &&
                  scene.Output(1).Get<Name>() == scene.hierarchy.Key(expected).name &&
                  scene.Output(2).Get<Name>() == scene.Text("hand"));
        }
    }

    // 다른 모듈의 요소는 전체 이름으로 가리킨다.
    scene.Write(0, "arm_r/finger_l");
    CHECK(scene.RunIn(scene.left).failureCount == 0);
    CHECK(scene.Output(1).Get<Name>() == scene.Text("arm_r/finger_l") &&
          scene.Output(2).Get<Name>() == scene.Text("finger_l"));
    // 커넥터는 이은 요소다.
    scene.Write(0, "grip", Connector);
    CHECK(scene.RunIn(scene.left).failureCount == 0);
    CHECK(scene.Output(0).Get<int32>() == static_cast<int32>(RigElementKind::Bone) &&
          scene.Output(1).Get<Name>() == scene.Text("arm_r/hand"));
    // 없는 요소는 적은 그대로다.
    scene.Write(0, "nowhere");
    CHECK(scene.RunIn(scene.left).failureCount == 0);
    CHECK(scene.Output(1).Get<Name>() == scene.Text("nowhere") &&
          scene.Output(2).Get<Name>() == scene.Text("nowhere"));
}

TEST(RigModuleNodes_ConnectorsFindOneItem) {
    RigModuleScene scene("Rig.GetParent");
    scene.Write(0, "grip", Connector);
    CHECK(scene.RunIn(scene.left).failureCount == 0 && scene.GivesOne(0, scene.root));
    // 여럿을 이은 것과 없는 것은 까닭이 다르다.
    scene.Write(0, "both", Connector);
    CHECK(scene.RunIn(scene.left).firstFailure.error == RigNodeError::InvalidValue);
    scene.Write(0, "none", Connector);
    CHECK(scene.RunIn(scene.left).firstFailure.error == RigNodeError::MissingElement);
    // 커넥터가 없는 rig에서도 적을 수는 있다.
    scene.input.connections = nullptr;
    scene.Write(0, "grip", Connector);
    CHECK(scene.RunIn(scene.left).firstFailure.error == RigNodeError::MissingElement);
}

// 만드는 동안 기다리는 커넥터는 이은 것이 없는 것으로 보이고, 까닭을 따로 알린다.
TEST(RigModuleNodes_LateConnectorsAreEmptyWhileConstructing) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    RigHierarchy hierarchy(allocator);
    const Name root = names.TryIntern("root").Value();
    const Name soon = names.TryIntern("soon").Value();
    const Name late = names.TryIntern("late").Value();
    REQUIRE(RigHierarchyBuilder(hierarchy).AddBone(root, RigHierarchy::NoElement,
                                                   Transform3d::Identity()));
    const RigElementKey key{RigElementKind::Bone, root};
    RigConnections connections(allocator);
    CHECK(connections.IsEmpty());
    REQUIRE(connections.Add(soon, Span<const RigElementKey>(&key, 1)));
    REQUIRE(connections.Add(late, Span<const RigElementKey>(&key, 1), true));
    CHECK(!connections.IsEmpty() && !connections.IsWaiting(late));
    connections.Refresh(hierarchy);
    CHECK(connections.Find(hierarchy, late) == 0);

    connections.SetConstructed(false);
    CHECK(connections.IsWaiting(late) && !connections.IsWaiting(soon) &&
          !connections.IsWaiting(root));
    CHECK(connections.Targets(late).IsEmpty() && connections.Targets(soon).Size() == 1);
    CHECK(connections.Find(hierarchy, late) == RigHierarchy::NoElement &&
          connections.Find(hierarchy, soon) == 0);
    RigConnections copy(allocator);
    REQUIRE(copy.CopyFrom(connections));
    CHECK(copy.IsWaiting(late) && copy.Targets(late).IsEmpty());
    copy.SetConstructed(true);
    CHECK(copy.Targets(late).Size() == 1 && connections.IsWaiting(late));
}

TEST(RigModuleNodes_EqualResolvesBothSides) {
    struct Pair {
        StringView first;
        StringView second;
        RigElementKind kind;
        bool isSameInLeft;
        bool isSameInRight;
        bool isSameOutside;
    };

    constexpr auto Bone = RigElementKind::Bone;
    const Pair pairs[] = {
        {"hand", "arm_l/hand", Bone, true, false, false},
        {"arm_r/hand", "hand", Bone, false, true, false},
        {"hand", "hand", Bone, true, true, true},
        {"finger_l", "finger_r", Bone, false, false, false},
        {"arm_r/hand", "grip", Connector, true, true, true},
        {"hand", "grip", Connector, false, true, false},
        {"nowhere", "nowhere", Bone, true, true, true},
        {"nowhere", "none", Connector, false, false, false},
    };
    for (const bool isEqual : {true, false}) {
        RigModuleScene scene(isEqual ? "Rig.Logic.Equal" : "Rig.Logic.NotEqual", Type::Element);
        for (const Pair& pair : pairs) {
            scene.Write(0, pair.first);
            scene.Write(1, pair.second, pair.kind);
            CHECK(scene.RunIn(scene.left).failureCount == 0 &&
                  scene.Output(0).Get<bool>() == (pair.isSameInLeft == isEqual));
            CHECK(scene.RunIn(scene.right).failureCount == 0 &&
                  scene.Output(0).Get<bool>() == (pair.isSameInRight == isEqual));
            CHECK(scene.RunIn(NoModule).failureCount == 0 &&
                  scene.Output(0).Get<bool>() == (pair.isSameOutside == isEqual));
        }
    }
}

// 노드가 낸 바탕의 hand는 hand를 가진 모듈에서도 바탕의 것이다.
TEST(RigModuleNodes_FoundItemsAreNotHidden) {
    RigModuleScene equal("Rig.Logic.Equal", Type::Element);
    const auto isSame = [&](const RigElementRef& left, const RigElementRef& right) noexcept {
        equal.Input(0).Get<RigElementRef>() = left;
        equal.Input(1).Get<RigElementRef>() = right;
        CHECK(equal.RunIn(equal.left).failureCount == 0);
        return equal.Output(0).Get<bool>();
    };
    const RigElementRef base = equal.Found(equal.hand);
    CHECK(!isSame(base, equal.Written("hand")) && isSame(base, base));
    CHECK(!isSame(base, equal.Found(equal.leftHand)));
    CHECK(isSame(equal.Written("hand"), equal.Found(equal.leftHand)));

    // 계층이 바뀌어 번호가 낡아도 같다.
    RigModuleScene set("Rig.SetTranslation");
    for (const uint32 last : {set.hand, set.leftHand, 9999u}) {
        RigElementRef target = set.Found(set.hand);
        target.lastFound = last;
        set.Input(0).Get<RigElementRef>() = target;
        set.Input(3).Get<Vec3d>() = Vec3d(7.0, 0.0, 0.0);
        const Transform3d own = set.Global(set.leftHand);
        CHECK(set.RunIn(set.left).failureCount == 0);
        CHECK(NearTransform(set.Global(set.hand), At(7.0, 0.0, 0.0)));
        CHECK(NearTransform(set.Global(set.leftHand), own));
        CHECK(set.hierarchy.SetTransform(set.hand, At(1.0, 0.0, 0.0), RigSpace::Global));
    }

    // 자세를 읽어 그대로 쓰면 아무것도 바뀌지 않는다.
    RigModuleScene get("Rig.GetPose");
    CHECK(get.RunIn(get.left).failureCount == 0);
    const Span<const RigPoseItem> pose = get.Output(0).Values<RigPoseItem>();
    RigModuleScene put("Rig.SetPose");
    CHECK(put.Input(0).Resize(static_cast<uint32>(pose.Size())));
    for (usize index = 0; index < pose.Size(); ++index) {
        RigPoseItem& item = put.Input(0).Values<RigPoseItem>()[index];
        item = pose[index];
        // 두 장면의 이름은 서로 다른 풀의 것이다.
        item.element = put.Found(pose[index].element.lastFound);
    }

    const Transform3d hand = put.Global(put.hand);
    const Transform3d own = put.Global(put.leftHand);
    CHECK(put.RunIn(put.left).failureCount == 0);
    CHECK(NearTransform(put.Global(put.hand), hand) &&
          NearTransform(put.Global(put.leftHand), own));

    // 커넥터가 바탕의 hand를 이었다.
    RigModuleScene connected("Rig.GetConnection");
    const RigElementKey target = connected.hierarchy.Key(connected.hand);
    CHECK(
        connected.connections.Add(connected.Text("wrist"), Span<const RigElementKey>(&target, 1)));
    connected.Write(0, "wrist", Connector);
    CHECK(connected.RunIn(connected.left).failureCount == 0);
    const RigElementRef& item = connected.Output(0).Get<RigElementRef>();
    CHECK(item.key == target && item.lastFound == connected.hand &&
          item.scope == RigHierarchy::NoModule);
}

TEST(RigModuleNodes_ArraysCompareResolvedItems) {
    RigModuleScene unique("Rig.Array.Unique", Type::Element);
    unique.WriteAll(0, unique.Written("hand"), unique.Written("arm_l/hand"),
                    unique.Written("grip", Connector), unique.Written("arm_r/hand"));
    CHECK(unique.RunIn(unique.left).failureCount == 0 && unique.Output(0).AsArray().Count() == 2);
    CHECK(unique.RunIn(unique.right).failureCount == 0 && unique.Output(0).AsArray().Count() == 2);
    CHECK(unique.RunIn(NoModule).failureCount == 0 && unique.Output(0).AsArray().Count() == 3);

    RigModuleScene find("Rig.Array.Find", Type::Element);
    find.WriteAll(0, find.RefTo(find.root), find.RefTo(find.rightHand), find.RefTo(find.leftHand));
    find.Write(1, "hand");
    CHECK(find.RunIn(find.left).failureCount == 0 && find.Output(0).Get<int32>() == 2);
    CHECK(find.RunIn(find.right).failureCount == 0 && find.Output(0).Get<int32>() == 1);
    CHECK(find.RunIn(NoModule).failureCount == 0 && find.Output(0).Get<int32>() == -1);
    // 이미 찾은 바탕의 것과 자기 것은 이름이 같아도 다르다.
    find.WriteAll(0, find.Found(find.hand), find.Found(find.leftHand));
    CHECK(find.RunIn(find.left).failureCount == 0 && find.Output(0).Get<int32>() == 1);
    CHECK(find.RunIn(NoModule).failureCount == 0 && find.Output(0).Get<int32>() == 0);
    find.Input(1).Get<RigElementRef>() = find.Found(find.hand);
    CHECK(find.RunIn(find.left).failureCount == 0 && find.Output(0).Get<int32>() == 0);

    RigModuleScene both("Rig.Array.Intersection", Type::Element);
    both.WriteAll(0, both.Written("hand"), both.Written("finger_l"));
    both.WriteAll(1, both.Written("arm_l/hand"), both.Written("arm_r/finger_l"));
    CHECK(both.RunIn(both.left).failureCount == 0 && both.Output(0).AsArray().Count() == 1);
    CHECK(both.Output(0).Values<RigElementRef>()[0].key.name == both.Text("hand"));
    CHECK(both.RunIn(both.right).failureCount == 0 && both.Output(0).AsArray().Count() == 1);
    CHECK(both.Output(0).Values<RigElementRef>()[0].key.name == both.Text("finger_l"));
}

TEST(RigModuleNodes_GivenKeysComeOutWhole) {
    RigModuleScene make("Rig.MakeItem");
    make.Input(0).Get<int32>() = static_cast<int32>(RigElementKind::Bone);
    make.Input(1).Get<Name>() = make.Text("finger_l");
    CHECK(make.RunIn(make.right).failureCount == 0 && make.GivesOne(0, make.rightFinger));
    // 바탕에는 그런 이름이 없다. 적은 그대로 나온다.
    CHECK(make.RunIn(NoModule).failureCount == 0 &&
          make.Output(0).Get<RigElementRef>().key.name == make.Text("finger_l"));
    make.Input(0).Get<int32>() = static_cast<int32>(Connector);
    make.Input(1).Get<Name>() = make.Text("grip");
    CHECK(make.RunIn(make.left).failureCount == 0 && make.GivesOne(0, make.rightHand));

    RigModuleScene closest("Rig.FindClosestItem");
    closest.WriteAll(0, closest.Written("root"), closest.Written("finger_l"));
    closest.Input(1).Get<Vec3d>() = Vec3d(1.0, 1.0, 0.0);
    CHECK(closest.RunIn(closest.left).failureCount == 0 && closest.GivesOne(0, closest.leftFinger));

    RigModuleScene filter("Rig.FilterItemsByTags");
    filter.WriteAll(0, filter.Written("hand"), filter.Written("finger_l"));
    filter.NameAll(1, "limb");
    CHECK(filter.hierarchy.AddTag(filter.leftHand, filter.Text("limb"), filter.left));
    CHECK(filter.RunIn(filter.left).failureCount == 0 && filter.Gives(0, filter.leftHand));
}

TEST(RigModuleNodes_PoseItemsAreFoundByShortNames) {
    RigModuleScene find("Rig.FindPoseItem");
    CHECK(find.Input(0).Resize(3));
    const Span<RigPoseItem> pose = find.Input(0).Values<RigPoseItem>();
    pose[0] = PoseOf(find.RefTo(find.leftHand), 1.0);
    pose[1] = PoseOf(find.RefTo(find.rightHand), 2.0);
    pose[2] = PoseOf(find.RefTo(find.root), 3.0);
    find.Write(1, "hand");
    CHECK(find.RunIn(find.left).failureCount == 0 && find.Output(1).Get<int32>() == 0);
    CHECK(find.RunIn(find.right).failureCount == 0 && find.Output(1).Get<int32>() == 1);
    CHECK(find.RunIn(NoModule).failureCount == 0 && find.Output(1).Get<int32>() == -1);

    RigModuleScene make("Rig.MakePoseItem");
    make.Write(0, "hand");
    CHECK(make.RunIn(make.right).failureCount == 0 &&
          make.Output(0).Get<RigPoseItem>().element.key == make.hierarchy.Key(make.rightHand));

    RigModuleScene blend("Rig.BlendPoses");
    CHECK(blend.Input(0).Resize(1) && blend.Input(1).Resize(1));
    blend.Input(0).Values<RigPoseItem>()[0] = PoseOf(blend.Written("hand"), 0.0);
    blend.Input(1).Values<RigPoseItem>()[0] = PoseOf(blend.RefTo(blend.leftHand), 4.0);
    CHECK(blend.RunIn(blend.left).failureCount == 0);
    CHECK(blend.Output(0).Values<RigPoseItem>()[0].local.translation.x == 2.0);
    CHECK(blend.RunIn(blend.right).failureCount == 0);
    CHECK(blend.Output(0).Values<RigPoseItem>()[0].local.translation.x == 0.0);

    RigModuleScene compare("Rig.ComparePoses");
    CHECK(compare.Input(0).Resize(1) && compare.Input(1).Resize(1));
    compare.Input(0).Values<RigPoseItem>()[0] = PoseOf(compare.Written("hand"), 0.0);
    compare.Input(1).Values<RigPoseItem>()[0] = PoseOf(compare.RefTo(compare.leftHand), 4.0);
    CHECK(compare.RunIn(compare.left).failureCount == 0 && compare.Gives(1, compare.leftHand));
    CHECK(compare.RunIn(compare.right).failureCount == 0 &&
          compare.Gives(1, compare.rightHand, compare.leftHand));
}

TEST(RigModuleNodes_GetItemsStaysInTheModule) {
    RigModuleScene own("Rig.GetItems");
    CHECK(own.RunIn(own.left).failureCount == 0 &&
          own.Gives(0, own.root, own.hand, own.leftHand, own.leftFinger, own.leftOther));
    CHECK(own.RunIn(own.spine).failureCount == 0 && own.Gives(0, own.root, own.hand));
    CHECK(own.RunIn(NoModule).failureCount == 0 &&
          own.Output(0).AsArray().Count() == own.hierarchy.ElementCount());

    // 글은 짧은 이름에서 찾는다. 모듈의 이름은 글에 없다.
    RigModuleScene all("Rig.GetItems", Type::Float, WholeRig());
    all.Input(0).Get<Name>() = all.Text("finger*");
    for (const uint32 module : {all.left, all.right, all.spine, NoModule}) {
        CHECK(all.RunIn(module).failureCount == 0 &&
              all.Gives(0, all.leftFinger, all.leftOther, all.rightFinger));
    }

    all.Input(0).Get<Name>() = all.Text("arm");
    CHECK(all.RunIn(all.left).failureCount == 0 && all.Gives(0));
}

TEST(RigModuleNodes_SiblingsWithoutParents) {
    const auto check = [](bool isWhole) noexcept {
        RigModuleScene scene("Rig.GetSiblings", Type::Float,
                             isWhole ? WholeRig() : RigNodeSettings());
        const uint32 mine = AddOwned(scene, scene.left, RigElementKind::Pivot, "free", NoElement,
                                     At(0.0, 0.0, 0.0));
        const uint32 theirs = AddOwned(scene, scene.right, RigElementKind::Pivot, "free", NoElement,
                                       At(0.0, 0.0, 0.0));
        scene.Aim(0, mine);
        CHECK(scene.RunIn(scene.left).failureCount == 0 &&
              (isWhole ? scene.Gives(0, scene.root, theirs) : scene.Gives(0, scene.root)));
        // 남의 요소를 물어도 그 요소는 결과에 든다.
        scene.Aim(0, theirs);
        scene.Input(1).Get<bool>() = true;
        CHECK(scene.RunIn(scene.left).failureCount == 0 &&
              scene.Gives(0, scene.root, mine, theirs));
    };
    check(false);
    check(true);
}

TEST(RigModuleNodes_DrawsItsOwnHierarchy) {
    struct LineCounter final : RigDebugOutput {
        void DrawLines(Span<const Vec3d> points, const LinearColor&, double) noexcept override {
            count += points.Size() / 2;
        }

        void DrawPoints(Span<const Vec3d>, const LinearColor&, double) noexcept override {
            CHECK(false);
        }

        void Print(uint32, uint32, uint32, StringView) noexcept override {
            CHECK(false);
        }

        usize count = 0;
    };
    const auto draws = [](bool isWhole, usize expected) noexcept {
        RigModuleScene scene("Rig.Debug.DrawHierarchy", Type::Float,
                             isWhole ? WholeRig() : RigNodeSettings());
        LineCounter lines;
        scene.input.debug = &lines;
        return scene.RunIn(scene.left).failureCount == 0 && lines.count == expected;
    };
    // 요소마다 축 셋이고, 부모가 있으면 하나가 더 있다. 바탕의 것은 자기 것과 함께 그린다.
    CHECK(draws(false, 5 * 3 + 4));
    CHECK(draws(true, 7 * 3 + 6));
}

TEST(RigModuleNodes_PosesOfAllItemsStayInTheModule) {
    RigModuleScene get("Rig.GetPose");
    CHECK(get.RunIn(get.left).failureCount == 0 && get.Output(0).AsArray().Count() == 5);
    RigModuleScene whole("Rig.GetPose", Type::Float, WholeRig());
    CHECK(whole.RunIn(whole.left).failureCount == 0 &&
          whole.Output(0).AsArray().Count() == whole.hierarchy.ElementCount());

    for (const bool isWhole : {false, true}) {
        RigModuleScene set("Rig.SetPose", Type::Float, isWhole ? WholeRig() : RigNodeSettings());
        CHECK(set.Input(0).Resize(2));
        set.Input(0).Values<RigPoseItem>()[0] = PoseOf(set.RefTo(set.leftFinger), 7.0);
        set.Input(0).Values<RigPoseItem>()[1] = PoseOf(set.RefTo(set.rightFinger), 9.0);
        const Transform3d before = set.Global(set.rightFinger);
        CHECK(set.RunIn(set.left).failureCount == 0);
        CHECK(NearTransform(set.Global(set.leftFinger), At(7.0, 0.0, 0.0)));
        CHECK(NearTransform(set.Global(set.rightFinger), isWhole ? At(9.0, 0.0, 0.0) : before));
    }
}

TEST(RigModuleNodes_ReplaceKeepsTheModule) {
    RigModuleScene scene("Rig.ReplaceItems");
    scene.WriteAll(0, scene.Written("finger_l"), scene.RefTo(scene.rightFinger),
                   scene.Written("gone_l"));
    scene.Input(1).Get<Name>() = scene.Text("l");
    scene.Input(2).Get<Name>() = scene.Text("r");
    scene.Input(3).Get<int32>() = static_cast<int32>(RigTextMatch::End);
    CHECK(scene.RunIn(scene.left).failureCount == 0);
    const auto name = [&scene](uint32 index) noexcept {
        return scene.Output(0).Values<RigElementRef>()[index].key.name;
    };
    REQUIRE(scene.Output(0).AsArray().Count() == 3);
    CHECK(name(0) == scene.Text("arm_l/finger_r") && name(1) == scene.Text("arm_r/finger_r") &&
          name(2) == scene.Text("gone_r"));
    // arm_r에는 finger_r가 없다.
    scene.Input(4).Get<bool>() = true;
    CHECK(scene.RunIn(scene.left).failureCount == 0 && scene.Gives(0, scene.leftOther));

    // 모듈의 이름에 있는 글은 바꾸지 않는다.
    scene.Input(1).Get<Name>() = scene.Text("arm");
    scene.Input(2).Get<Name>() = scene.Text("leg");
    scene.Input(3).Get<int32>() = static_cast<int32>(RigTextMatch::Anywhere);
    CHECK(scene.RunIn(scene.left).failureCount == 0 &&
          scene.Gives(0, scene.leftFinger, scene.rightFinger));

    // 이름을 모두 지우면 모듈의 이름만 남기지 않고 빈 이름이 된다.
    scene.Input(1).Get<Name>() = scene.Text("finger_l");
    scene.Input(2).Get<Name>() = Name{};
    scene.Input(3).Get<int32>() = static_cast<int32>(RigTextMatch::Anywhere);
    scene.Input(4).Get<bool>() = false;
    scene.WriteAll(0, scene.RefTo(scene.rightFinger));
    CHECK(scene.RunIn(scene.left).failureCount == 0);
    REQUIRE(scene.Output(0).AsArray().Count() == 1);
    CHECK(name(0).IsNone());
    // "_7"은 이름이 되지 못한다. 모듈의 요소도 그렇게 알린다.
    scene.Input(1).Get<Name>() = scene.Text("finger");
    scene.Input(2).Get<Name>() = Name{};
    const uint32 numbered = AddOwned(scene, scene.right, RigElementKind::Bone, "finger_7",
                                     scene.rightHand, At(0.0, 0.0, 0.0));
    scene.WriteAll(0, scene.RefTo(numbered));
    CHECK(IsFailure(scene.RunIn(scene.left), RigNodeError::InvalidValue,
                    scene.hierarchy.Key(numbered)));
}

TEST(RigModuleNodes_MetadataScopes) {
    for (const RigMetadataScope scope : Scopes) {
        RigModuleScene set("Rig.SetMetadata", Type::Float, ScopeOf(scope, RigMetadataType::Float));
        const uint32 owner = OwnerOf(set, scope);
        set.Aim(0, set.root);
        set.Input(1).Get<Name>() = set.Text("length");
        set.Input(2).Get<double>() = 3.0;
        if (scope == RigMetadataScope::Named) {
            NameModule(set, "nowhere");
            CHECK(set.RunIn(set.left).firstFailure.error == RigNodeError::InvalidValue &&
                  set.hierarchy.MetadataCount(set.root) == 0);
            NameModule(set, "arm_r");
        }

        CHECK(set.RunIn(set.left).failureCount == 0);
        CHECK(set.hierarchy.MetadataCount(set.root) == 1 &&
              set.hierarchy.HasMetadata(set.root, set.Text("length"), owner));

        RigModuleScene get("Rig.GetMetadata", Type::Float, ScopeOf(scope, RigMetadataType::Float));
        get.Aim(0, get.root);
        get.Input(1).Get<Name>() = get.Text("length");
        for (const uint32 module : {get.left, get.right, get.spine, NoModule}) {
            auto slot = get.hierarchy.EnsureMetadata(get.root, get.Text("length"), Type::Float,
                                                     false, module);
            REQUIRE(slot);
            slot.Value().Get<double>() = module == owner ? 5.0 : 6.0;
        }

        if (scope == RigMetadataScope::Named) {
            NameModule(get, "arm_r");
        }

        CHECK(get.RunIn(get.left).failureCount == 0 && get.Output(1).Get<bool>() &&
              get.Output(0).Get<double>() == 5.0);
        // 모듈이 아닌 rig에는 하나뿐이다.
        CHECK(get.RunIn(NoModule).failureCount == 0 &&
              get.Output(0).Get<double>() == (owner == NoModule ? 5.0 : 6.0));
    }
}

TEST(RigModuleNodes_MetadataNodesFollowTheScope) {
    for (const RigMetadataScope scope : Scopes) {
        const auto prepare = [scope](RigModuleScene& scene) noexcept {
            scene.Aim(0, scene.root);
            for (const uint32 module : {scene.left, scene.right, scene.spine, NoModule}) {
                CHECK(scene.hierarchy.EnsureMetadata(scene.root, scene.Text("length"), Type::Float,
                                                     false, module));
            }

            if (scope == RigMetadataScope::Named) {
                NameModule(scene, "arm_r");
            }
        };
        RigModuleScene has("Rig.HasMetadata", Type::Float, ScopeOf(scope));
        prepare(has);
        has.Input(1).Get<Name>() = has.Text("length");
        CHECK(has.RunIn(has.left).failureCount == 0 && has.Output(0).Get<bool>());
        CHECK(has.hierarchy.RemoveMetadata(has.root, has.Text("length"), OwnerOf(has, scope)));
        CHECK(has.RunIn(has.left).failureCount == 0 && !has.Output(0).Get<bool>());

        for (const StringView key : {"Rig.RemoveMetadata", "Rig.RemoveAllMetadata"}) {
            RigModuleScene remove(key, Type::Float, ScopeOf(scope));
            prepare(remove);
            if (key == "Rig.RemoveMetadata") {
                remove.Input(1).Get<Name>() = remove.Text("length");
            }

            CHECK(remove.RunIn(remove.left).failureCount == 0 && remove.Output(0).Get<bool>());
            CHECK(remove.hierarchy.MetadataCount(remove.root) == 3 &&
                  !remove.hierarchy.HasMetadata(remove.root, remove.Text("length"),
                                                OwnerOf(remove, scope)));
            CHECK(remove.RunIn(remove.left).failureCount == 0 && !remove.Output(0).Get<bool>());
        }

        RigModuleScene find("Rig.GetItemsWithMetadata", Type::Float, ScopeOf(scope));
        find.Input(0).Get<Name>() = find.Text("length");
        CHECK(find.hierarchy.EnsureMetadata(find.leftHand, find.Text("length"), Type::Float, false,
                                            OwnerOf(find, scope)));
        if (scope == RigMetadataScope::Named) {
            NameModule(find, "arm_r");
        }

        CHECK(find.RunIn(find.left).failureCount == 0 && find.Gives(0, find.leftHand));
    }
}

TEST(RigModuleNodes_StoredItemsAreWhole) {
    RigModuleScene one("Rig.SetMetadata", Type::Float,
                       ScopeOf(RigMetadataScope::Rig, RigMetadataType::Element));
    one.Aim(0, one.root);
    one.Input(1).Get<Name>() = one.Text("target");
    one.Write(2, "hand");
    CHECK(one.RunIn(one.left).failureCount == 0);
    RigValueView value;
    CHECK(one.hierarchy.FindMetadata(one.root, one.Text("target"), value) &&
          value.Get<RigElementRef>().key == one.hierarchy.Key(one.leftHand));

    RigModuleScene many("Rig.SetMetadataArray", Type::Float,
                        ScopeOf(RigMetadataScope::Rig, RigMetadataType::Element));
    many.Aim(0, many.root);
    many.Input(1).Get<Name>() = many.Text("targets");
    many.WriteAll(2, many.Written("hand"), many.Written("grip", Connector), many.Written("gone"));
    CHECK(many.RunIn(many.left).failureCount == 0);
    REQUIRE(many.hierarchy.FindMetadata(many.root, many.Text("targets"), value) &&
            value.AsArray().Count() == 3);
    const Span<const RigElementRef> stored = value.Values<RigElementRef>();
    CHECK(stored[0].key == many.hierarchy.Key(many.leftHand) &&
          stored[1].key == many.hierarchy.Key(many.rightHand) &&
          stored[2].key.name == many.Text("gone"));
}

TEST(RigModuleNodes_TagsFollowTheScope) {
    for (const RigMetadataScope scope : Scopes) {
        const auto named = [scope](RigModuleScene& scene) noexcept {
            if (scope == RigMetadataScope::Named) {
                NameModule(scene, "arm_r");
            }
        };
        RigModuleScene add("Rig.AddTags", Type::Float, ScopeOf(scope));
        add.Aim(0, add.root);
        add.NameAll(1, "limb", "core");
        named(add);
        CHECK(add.RunIn(add.left).failureCount == 0);
        for (const uint32 module : {add.left, add.right, add.spine, NoModule}) {
            CHECK(add.hierarchy.TagCount(add.root, module) ==
                  (module == OwnerOf(add, scope) ? 2u : 0u));
        }

        for (const StringView key : {"Rig.HasTags", "Rig.GetTags", "Rig.RemoveTags"}) {
            RigModuleScene scene(key, Type::Float, ScopeOf(scope));
            const uint32 owner = OwnerOf(scene, scope);
            scene.Aim(0, scene.root);
            if (key != "Rig.GetTags") {
                scene.NameAll(1, "limb");
            }

            named(scene);
            for (const uint32 module : {scene.left, scene.right, scene.spine, NoModule}) {
                CHECK(scene.hierarchy.AddTag(scene.root, scene.Text("limb"), module));
            }

            CHECK(scene.RunIn(scene.left).failureCount == 0);
            if (key == "Rig.HasTags") {
                CHECK(scene.Output(0).Get<bool>());
                CHECK(scene.hierarchy.RemoveTag(scene.root, scene.Text("limb"), owner));
                CHECK(scene.RunIn(scene.left).failureCount == 0 && !scene.Output(0).Get<bool>());
            } else if (key == "Rig.GetTags") {
                CHECK(scene.Output(0).AsArray().Count() == 1 &&
                      scene.Output(0).Values<Name>()[0] == scene.Text("limb"));
            } else {
                for (const uint32 module : {scene.left, scene.right, scene.spine, NoModule}) {
                    CHECK(scene.hierarchy.HasTag(scene.root, scene.Text("limb"), module) ==
                          (module != owner));
                }
            }
        }

        RigModuleScene find("Rig.GetItemsWithTags", Type::Float, ScopeOf(scope));
        find.NameAll(0, "limb");
        named(find);
        CHECK(find.hierarchy.AddTag(find.rightHand, find.Text("limb"), OwnerOf(find, scope)));
        CHECK(find.RunIn(find.left).failureCount == 0 && find.Gives(0, find.rightHand));
    }
}

// 태그를 적지 않으면 읽는 모듈과 바탕의 요소만이다.
TEST(RigModuleNodes_NoTagsKeepsOtherModulesOut) {
    RigModuleScene own("Rig.GetItemsWithTags");
    CHECK(own.RunIn(own.left).failureCount == 0 &&
          own.Gives(0, own.root, own.hand, own.leftHand, own.leftFinger, own.leftOther));
    CHECK(own.RunIn(own.spine).failureCount == 0 && own.Gives(0, own.root, own.hand));

    RigModuleScene all("Rig.GetItemsWithTags", Type::Float, ScopeOf(RigMetadataScope::Rig));
    CHECK(all.RunIn(all.left).failureCount == 0 &&
          all.Output(0).AsArray().Count() == all.hierarchy.ElementCount());
}

TEST(RigModuleNodes_BuildNamesItemsAfterTheModule) {
    RigModuleScene add("Rig.AddBone", Type::Float, {}, RigEvent::Construction);
    add.Write(0, "hand");
    // 앞에 붙은 이름은 뗀다. 다른 모듈의 것을 만들 수는 없다.
    for (const StringView wanted : {"nail", "arm_r/nail", "a/b/nail"}) {
        add.Input(1).Get<Name>() = add.Text(wanted);
        CHECK(add.RunIn(add.left).failureCount == 0);
        const RigElementRef& item = add.Output(0).Get<RigElementRef>();
        const uint32 added = add.hierarchy.Find(item.key);
        REQUIRE(added != NoElement);
        CHECK(add.hierarchy.ModuleOf(added) == add.left &&
              add.hierarchy.FirstParent(added) == add.leftHand);
    }

    const RigElementKind bone = RigElementKind::Bone;
    const uint32 count = add.hierarchy.ElementCount();
    CHECK(add.hierarchy.ShortName(count - 3) == add.Text("nail") &&
          add.hierarchy.ShortName(count - 2) == add.Text("nail_2") &&
          add.hierarchy.ShortName(count - 1) == add.Text("nail_3"));
    CHECK(add.hierarchy.Find({bone, add.Text("arm_l/nail_3")}) == count - 1);
    CHECK(add.hierarchy.FindFrom(add.left, {bone, add.Text("nail_2")}) == count - 2);
}

// 모듈이 만든 커브는 바탕의 같은 커브와 따로 있다.
TEST(RigModuleNodes_CurvesBelongToTheModule) {
    RigModuleScene scene("Rig.AddCurve", Type::Float, {}, RigEvent::Construction);
    const RigElementKey smile{RigElementKind::Curve, scene.Text("smile")};
    scene.Input(0).Get<Name>() = smile.name;
    CHECK(scene.RunIn(NoModule).failureCount == 0 && scene.RunIn(scene.left).failureCount == 0);
    const uint32 base = scene.hierarchy.Find(smile);
    const uint32 own = scene.hierarchy.Find({smile.kind, scene.Text("arm_l/smile")});
    REQUIRE(base != NoElement && own != NoElement);
    CHECK(scene.hierarchy.ModuleOf(base) == NoModule &&
          scene.hierarchy.ModuleOf(own) == scene.left);
    CHECK(scene.Output(0).Get<RigElementRef>().key.name == scene.Text("arm_l/smile"));
}

TEST(RigModuleNodes_RemovesOnlyItsOwn) {
    RigModuleScene remove("Rig.RemoveItem", Type::Float, {}, RigEvent::Construction);
    const uint32 count = remove.hierarchy.ElementCount();
    for (const uint32 element : {remove.root, remove.hand, remove.rightFinger}) {
        remove.Input(0).Get<RigElementRef>() = remove.Found(element);
        CHECK(remove.RunIn(remove.left).firstFailure.error == RigNodeError::NotAllowed);
        REQUIRE(remove.hierarchy.ElementCount() == count);
    }

    // 다른 모듈의 요소가 따르는 것도 빼지 못한다.
    (void)AddOwned(remove, remove.right, RigElementKind::Pivot, "ring", remove.leftFinger,
                   At(0.0, 0.0, 0.0));
    remove.Aim(0, remove.leftFinger);
    CHECK(remove.RunIn(remove.left).firstFailure.error == RigNodeError::NotAllowed);
    remove.Write(0, "finger_r");
    CHECK(remove.RunIn(remove.left).failureCount == 0 && remove.Output(0).Get<bool>());
    CHECK(remove.hierarchy.Find({RigElementKind::Bone, remove.Text("arm_l/finger_r")}) ==
          NoElement);

    RigModuleScene all("Rig.RemoveAllItems", Type::Float, {}, RigEvent::Construction);
    const Name length = all.Text("length");
    for (const uint32 module : {all.left, all.right}) {
        CHECK(all.hierarchy.EnsureModuleMetadata(module, length, Type::Float, false));
    }

    CHECK(all.RunIn(all.left).failureCount == 0);
    CHECK(all.hierarchy.ElementCount() == 4 && all.hierarchy.ModuleCount() == 3);
    for (uint32 element = 0; element < all.hierarchy.ElementCount(); ++element) {
        CHECK(all.hierarchy.ModuleOf(element) != all.left);
    }

    RigValueView value;
    CHECK(!all.hierarchy.FindModuleMetadata(all.left, length, value) &&
          all.hierarchy.FindModuleMetadata(all.right, length, value));
}

} // namespace rig_module_node_tests_file
