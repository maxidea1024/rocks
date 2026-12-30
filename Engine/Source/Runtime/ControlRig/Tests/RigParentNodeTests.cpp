#include "RigNodeCase.h"

#include <Base/InitializerList.h>

// 부모를 바꾸는 노드와 커브의 노드를 시험한다(Docs/Design/ControlRig 9.5, 9.6절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_parent_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView ParentNodes[] = {
    "Rig.SwitchParent",  "Rig.GetParentWeights", "Rig.SetParentWeights",
    "Rig.GetCurveValue", "Rig.SetCurveValue",    "Rig.UnsetCurveValue",
};

// 칼은 부모가 없고, 방패는 왼손과 등을 섞어 따른다.
struct ParentNodeScene : RigNodeProbe {
    explicit ParentNodeScene(StringView key, const RigNodeSettings& settings = {},
                             RigEvent runEvent = RigEvent::Forward) noexcept
        : RigNodeProbe(key, Type::Float, settings, runEvent) {
        CHECK(builder.AddParent(shield, back, RigParentWeight(3.0), RigParentChange::KeepLocal));
        CHECK(builder.AddCurve(Text("smile")));
        smile = hierarchy.Find({RigElementKind::Curve, Text("smile")});
    }

    double Weight(uint32 element, uint32 parent,
                  RigPoseKind pose = RigPoseKind::Current) const noexcept {
        for (uint32 index = 0; index < hierarchy.ParentCount(element); ++index) {
            if (hierarchy.Parent(element, index) == parent) {
                return hierarchy.ParentWeight(element, index, pose).translation;
            }
        }

        return -1.0;
    }

    uint32 left = Bone("left", NoElement, At(0.0, -10.0, 0.0));
    uint32 right = Bone("right", NoElement, At(0.0, 10.0, 0.0));
    uint32 back = Bone("back", NoElement, At(-5.0, 0.0, 0.0));
    uint32 sword = Control("sword", NoElement, RigControlType::Transform, At(1.0, 0.0, 0.0));
    uint32 shield = Pivot("shield", left, At(2.0, 0.0, 0.0));
    uint32 smile = NoElement;
};

// Switch Parent의 핀이다. Target이 Parent가 아니면 Parent 핀이 없다.
enum SwitchPin : uint32 {
    SwitchChild,
    SwitchTo,
    SwitchKeepGlobal
};

enum WeightPin : uint32 {
    WeightChild,
    WeightParents,
    WeightValues,
    WeightKeepGlobal
};

template <typename... Values>
void SetWeights(ParentNodeScene& scene, Values... values) noexcept {
    const double list[] = {static_cast<double>(values)...};
    const RigValueSlot slot = scene.Input(WeightValues);
    CHECK(slot.Resize(sizeof...(values)));
    for (uint32 index = 0; index < sizeof...(values); ++index) {
        slot.Values<double>()[index] = list[index];
    }
}

} // namespace

} // namespace rig_parent_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ParentNodeTests() noexcept {
    return rig_parent_node_tests_file::ParentNodes;
}

} // namespace rocks::rig_test

namespace rig_parent_node_tests_file {

TEST(RigParentNodes_SwitchFollowsOneParent) {
    for (const bool keepsGlobal : {true, false}) {
        ParentNodeScene scene("Rig.SwitchParent");
        RigHierarchy& rig = scene.hierarchy;
        scene.Aim(SwitchChild, scene.sword);
        scene.Aim(SwitchTo, scene.right);
        scene.Input(SwitchKeepGlobal).Get<bool>() = keepsGlobal;
        CHECK(scene.Run().failureCount == 0);
        CHECK(rig.FirstParent(scene.sword) == scene.right && rig.ParentCount(scene.sword) == 1);
        const Transform3d placed = scene.Global(scene.sword);
        CHECK(NearTransform(placed, keepsGlobal ? At(1.0, 0.0, 0.0) : At(1.0, 10.0, 0.0)));
        // 만들기가 아니면 Initial은 그대로다.
        CHECK(rig.FirstParent(scene.sword, RigPoseKind::Initial) == NoElement);

        // 매 프레임 불러도 자리가 밀리지 않는다.
        for (uint32 frame = 0; frame < 20; ++frame) {
            CHECK(scene.Run().failureCount == 0);
        }

        CHECK(scene.Global(scene.sword).translation == placed.translation &&
              rig.ParentCount(scene.sword) == 1);
        CHECK(rig.SetTransform(scene.right, At(0.0, 20.0, 0.0), RigSpace::Global));
        CHECK(NearTransform(scene.Global(scene.sword),
                            keepsGlobal ? At(1.0, 10.0, 0.0) : At(1.0, 20.0, 0.0)));

        scene.Aim(SwitchChild, scene.shield);
        CHECK(scene.Run().failureCount == 0);
        CHECK(rig.FirstParent(scene.shield) == scene.right &&
              scene.Weight(scene.shield, scene.left) == 0.0 &&
              scene.Weight(scene.shield, scene.back) == 0.0);
    }
}

// Default는 목록의 첫째가 아니라 Initial의 부모들이다. 칼은 원점으로, 방패는 두 부모로 돌아간다.
TEST(RigParentNodes_DefaultReturnsToTheInitialParents) {
    ParentNodeScene scene("Rig.SwitchParent", RigParentTarget::Default);
    RigHierarchy& rig = scene.hierarchy;
    CHECK(scene.inputs.Size() == 2);
    const Transform3d sword = scene.Global(scene.sword);
    const Transform3d shield = scene.Global(scene.shield);
    for (const uint32 element : {scene.sword, scene.shield}) {
        CHECK(rig.SwitchParent(element, scene.right, RigParentChange::KeepLocal));
        scene.Aim(SwitchChild, element);
        scene.Input(1).Get<bool>() = false;
        CHECK(scene.Run().failureCount == 0);
    }

    CHECK(rig.FirstParent(scene.sword) == NoElement &&
          NearTransform(scene.Global(scene.sword), sword));
    CHECK(scene.Weight(scene.shield, scene.left) == 1.0 &&
          scene.Weight(scene.shield, scene.back) == 3.0 &&
          scene.Weight(scene.shield, scene.right) == 0.0);
    CHECK(NearTransform(scene.Global(scene.shield), shield));

    // 부모가 하나도 없던 요소도 된다.
    ParentNodeScene alone("Rig.SwitchParent", RigParentTarget::Default);
    alone.Aim(SwitchChild, alone.sword);
    CHECK(alone.Run().failureCount == 0 && alone.hierarchy.ParentCount(alone.sword) == 0);
}

TEST(RigParentNodes_OriginAndConstruction) {
    ParentNodeScene origin("Rig.SwitchParent", RigParentTarget::Origin);
    origin.Aim(SwitchChild, origin.shield);
    const Transform3d placed = origin.Global(origin.shield);
    CHECK(origin.Run().failureCount == 0);
    CHECK(origin.hierarchy.FirstParent(origin.shield) == NoElement &&
          NearTransform(origin.Global(origin.shield), placed));

    ParentNodeScene built("Rig.SwitchParent", RigParentTarget::Parent, RigEvent::Construction);
    built.Aim(SwitchChild, built.sword);
    built.Aim(SwitchTo, built.right);
    CHECK(built.Run().failureCount == 0);
    for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
        CHECK(built.hierarchy.FirstParent(built.sword, pose) == built.right);
        CHECK(NearTransform(built.hierarchy.Transform(built.sword, RigSpace::Global, pose),
                            At(1.0, 0.0, 0.0)));
    }
}

// 할 수 없으면 앞 부모가 남는다.
TEST(RigParentNodes_SwitchRejectsWrongElements) {
    ParentNodeScene scene("Rig.SwitchParent");
    RigHierarchy& rig = scene.hierarchy;
    CHECK(rig.SwitchParent(scene.shield, scene.sword));
    const auto run = [&scene](uint32 child, uint32 parent) noexcept {
        scene.Aim(SwitchChild, child);
        scene.Aim(SwitchTo, parent);
        return scene.Run();
    };
    CHECK(
        IsFailure(run(scene.sword, scene.shield), RigNodeError::ParentCycle, rig.Key(scene.sword)));
    CHECK(
        IsFailure(run(scene.sword, scene.sword), RigNodeError::ParentCycle, rig.Key(scene.sword)));
    CHECK(IsFailure(run(scene.left, scene.right), RigNodeError::WrongElementKind,
                    rig.Key(scene.left)));
    CHECK(IsFailure(run(scene.sword, scene.smile), RigNodeError::WrongElementKind,
                    rig.Key(scene.smile)));
    // 빈 이름은 원점이 아니다.
    CHECK(IsFailure(run(scene.shield, NoElement), RigNodeError::MissingElement, RigElementKey()));
    CHECK(rig.FirstParent(scene.sword) == NoElement &&
          rig.FirstParent(scene.shield) == scene.sword);
}

TEST(RigParentNodes_ReadEveryParent) {
    ParentNodeScene scene("Rig.GetParentWeights");
    RigHierarchy& rig = scene.hierarchy;
    CHECK(rig.SetParentWeight(scene.shield, scene.back, RigParentWeight(0.0, 2.0, 0.5)));
    CHECK(rig.SetParentWeight(scene.shield, scene.left, RigParentWeight(0.0)));
    scene.Aim(0, scene.shield);
    for (const bool isInitial : {false, true}) {
        scene.Input(1).Get<bool>() = isInitial;
        CHECK(scene.Run().failureCount == 0);
        const Span<const RigElementRef> parents = scene.Output(0).Values<RigElementRef>();
        const Span<const Vec3d> weights = scene.Output(1).Values<Vec3d>();
        REQUIRE(parents.Size() == 2 && weights.Size() == 2);
        CHECK(parents[0].key == rig.Key(scene.left) && parents[1].key == rig.Key(scene.back));
        CHECK(weights[0] == (isInitial ? Vec3d::One() : Vec3d::Zero()));
        CHECK(weights[1] == (isInitial ? Vec3d::Splat(3.0) : Vec3d(0.0, 2.0, 0.5)));
    }

    scene.Aim(0, scene.sword);
    CHECK(scene.Run().failureCount == 0 && scene.Output(0).AsArray().Count() == 0);
    scene.Aim(0, scene.left);
    CHECK(IsFailure(scene.Run(), RigNodeError::WrongElementKind, rig.Key(scene.left)));
}

// 적지 않은 부모는 0이 되고, 목록에 없던 부모는 더한다. 섞는 슬라이더는 Keep Global이 꺼져야
// 움직인다.
TEST(RigParentNodes_WeightsFollowTheList) {
    for (const bool keepsGlobal : {false, true}) {
        ParentNodeScene scene("Rig.SetParentWeights");
        scene.Aim(WeightChild, scene.shield);
        scene.AimAll(WeightParents, scene.left, scene.right);
        scene.Input(WeightKeepGlobal).Get<bool>() = keepsGlobal;
        const Transform3d start = scene.Global(scene.shield);
        for (const double blend : {0.0, 0.25, 1.0}) {
            SetWeights(scene, 1.0 - blend, blend);
            CHECK(scene.Run().failureCount == 0);
            CHECK(scene.Weight(scene.shield, scene.left) == 1.0 - blend &&
                  scene.Weight(scene.shield, scene.right) == blend &&
                  scene.Weight(scene.shield, scene.back) == 0.0);
            CHECK(NearTransform(scene.Global(scene.shield),
                                keepsGlobal ? start : At(2.0, -10.0 + 20.0 * blend, 0.0)));
        }

        CHECK(scene.hierarchy.ParentCount(scene.shield) == 3);
        // Initial은 만들기에서만 바뀐다.
        CHECK(scene.Weight(scene.shield, scene.back, RigPoseKind::Initial) == 3.0);
    }

    // Keep Global의 기본은 거짓이다.
    ParentNodeScene parts("Rig.SetParentWeights", RigNodeSettings::PerComponent(),
                          RigEvent::Construction);
    CHECK(!parts.Input(WeightKeepGlobal).Get<bool>());
    parts.Aim(WeightChild, parts.sword);
    parts.AimAll(WeightParents, parts.right);
    CHECK(parts.Input(WeightValues).Type() == Type::Vec3 && parts.Input(WeightValues).Resize(1));
    parts.Input(WeightValues).Values<Vec3d>()[0] = Vec3d(1.0, 0.0, 0.5);
    CHECK(parts.Run().failureCount == 0);
    for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
        CHECK(parts.hierarchy.ParentWeight(parts.sword, 0, pose) == RigParentWeight(1.0, 0.0, 0.5));
    }
}

TEST(RigParentNodes_WeightsHandleBadItems) {
    ParentNodeScene scene("Rig.SetParentWeights");
    RigHierarchy& rig = scene.hierarchy;
    scene.Aim(WeightChild, scene.shield);
    const auto isUnchanged = [&scene]() noexcept {
        return scene.Weight(scene.shield, scene.left) == 1.0 &&
               scene.Weight(scene.shield, scene.back) == 3.0 &&
               scene.hierarchy.ParentCount(scene.shield) == 2;
    };
    scene.AimAll(WeightParents, scene.left, scene.right);
    SetWeights(scene, 1.0);
    CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, RigElementKey()) && isUnchanged());
    // 적은 것을 하나도 쓸 수 없으면 원점으로 떨어지지 않고 앞 부모가 남는다.
    scene.AimAll(WeightParents, NoElement, scene.smile);
    SetWeights(scene, 1.0, 1.0);
    CHECK(scene.Run().failureCount == 2 && isUnchanged());
    scene.AimAll(WeightParents, scene.right);
    SetWeights(scene, NotNumber);
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, rig.Key(scene.right)) && isUnchanged());
    scene.AimAll(WeightParents, scene.right, scene.shield);
    SetWeights(scene, 1.0, 1.0);
    CHECK(IsFailure(scene.Run(), RigNodeError::ParentCycle, rig.Key(scene.shield)) &&
          isUnchanged());

    const RigValueSlot parents = scene.Input(WeightParents);
    CHECK(parents.Resize(RigHierarchy::MaxParents + 1) &&
          scene.Input(WeightValues).Resize(RigHierarchy::MaxParents + 1));
    CHECK(IsFailure(scene.Run(), RigNodeError::LimitExceeded, rig.Key(scene.shield)) &&
          isUnchanged());

    // 틀린 항목만 건너뛰고, 같은 부모는 뒤의 것이 남는다.
    scene.AimAll(WeightParents, scene.right, NoElement, scene.right);
    SetWeights(scene, 5.0, 1.0, 2.0);
    CHECK(scene.Run().failureCount == 1);
    CHECK(scene.Weight(scene.shield, scene.right) == 2.0 &&
          scene.Weight(scene.shield, scene.left) == 0.0);
    // 빈 목록은 원점을 따르는 것이다.
    scene.AimAll(WeightParents);
    CHECK(scene.Input(WeightValues).Resize(0));
    CHECK(scene.Run().failureCount == 0 && rig.FirstParent(scene.shield) == NoElement);
}

// 같은 부모를 두 번 적으면 뒤의 가중이다. 버려지는 앞의 것은 순환으로도 보지 않는다.
TEST(RigParentNodes_LaterDuplicatesDecideTheCycle) {
    ParentNodeScene scene("Rig.SetParentWeights");
    RigHierarchy& rig = scene.hierarchy;
    CHECK(rig.SwitchParent(scene.sword, scene.shield, RigParentChange::KeepLocal));
    scene.Aim(WeightChild, scene.shield);
    scene.AimAll(WeightParents, scene.sword, scene.sword, scene.left);
    SetWeights(scene, 1.0, 0.0, 1.0);
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Weight(scene.shield, scene.sword) == 0.0 &&
          scene.Weight(scene.shield, scene.left) == 1.0);

    SetWeights(scene, 0.0, 1.0, 1.0);
    CHECK(IsFailure(scene.Run(), RigNodeError::ParentCycle, rig.Key(scene.shield)));
    CHECK(scene.Weight(scene.shield, scene.sword) == 0.0);
}

// 긴 사슬을 훑는 노드도 명령의 한도에 걸린다. 그러지 않으면 반복 안에서 편집기가 멈춘다.
TEST(RigParentNodes_LongChainsSpendInstructions) {
    constexpr uint32 Length = 6400;
    for (const StringView key : {"Rig.SwitchParent", "Rig.SetParentWeights", "Rig.SetTransforms",
                                 "Rig.SetTransform", "Rig.GetTransform"}) {
        ParentNodeScene scene(key);
        RigHierarchy& rig = scene.hierarchy;
        uint32 last = scene.left;
        for (uint32 index = 0; index < Length; ++index) {
            last = scene.Bone(scene.Numbered("chain", index), last, At(1.0, 0.0, 0.0));
        }

        // 낡은 변환을 모두 구해 두고 시작한다.
        CHECK(NearTransform(scene.Global(last), At(Length, -10.0, 0.0)));
        if (key == "Rig.SwitchParent") {
            scene.Aim(SwitchChild, scene.sword);
            scene.Aim(SwitchTo, last);
        } else if (key == "Rig.SetParentWeights") {
            scene.Aim(WeightChild, scene.sword);
            scene.AimAll(WeightParents, last);
            SetWeights(scene, 1.0);
        } else if (key == "Rig.SetTransforms") {
            scene.AimAll(0, scene.left);
            CHECK(scene.Input(3).Resize(1));
        } else {
            scene.Aim(0, key == "Rig.SetTransform" ? scene.left : last);
            if (key == "Rig.GetTransform") {
                CHECK(rig.SetTransform(scene.left, At(0.0, 5.0, 0.0), RigSpace::Local));
            }
        }

        // 가운데의 값은 요소의 수보다 훨씬 작고, 훑은 만큼 세면 넘는다.
        scene.input.maxInstructions = 100;
        CHECK(!scene.Run().isComplete);
        CHECK(rig.SetTransform(scene.left, At(0.0, 7.0, 0.0), RigSpace::Local));
        scene.input.maxInstructions = 5000;
        CHECK(scene.Run().isComplete);
    }
}

TEST(RigCurveNodes_SetReadAndUnset) {
    ParentNodeScene get("Rig.GetCurveValue");
    ParentNodeScene set("Rig.SetCurveValue");
    ParentNodeScene unset("Rig.UnsetCurveValue");
    for (ParentNodeScene* const scene : {&get, &set, &unset}) {
        scene->Aim(0, scene->smile);
    }

    CHECK(get.Run().failureCount == 0);
    CHECK(get.Output(0).Get<double>() == 0.0 && !get.Output(1).Get<bool>());
    CHECK(get.hierarchy.SetCurveValue(get.smile, 0.5));
    CHECK(get.Run().failureCount == 0);
    CHECK(get.Output(0).Get<double>() == 0.5 && get.Output(1).Get<bool>());

    set.Input(1).Get<double>() = 0.75;
    CHECK(set.Run().failureCount == 0);
    CHECK(set.hierarchy.HasCurveValue(set.smile) && set.hierarchy.CurveValue(set.smile) == 0.75);
    set.Input(1).Get<double>() = NotNumber;
    CHECK(IsFailure(set.Run(), RigNodeError::NotFinite, set.hierarchy.Key(set.smile)));
    CHECK(set.hierarchy.CurveValue(set.smile) == 0.75);
    set.Aim(0, set.left);
    CHECK(IsFailure(set.Run(), RigNodeError::WrongElementKind, set.hierarchy.Key(set.left)));

    CHECK(unset.hierarchy.SetCurveValue(unset.smile, 1.0));
    CHECK(unset.Run().failureCount == 0 && !unset.hierarchy.HasCurveValue(unset.smile));
}

} // namespace rig_parent_node_tests_file
