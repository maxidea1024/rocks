#include "RigNodeCase.h"

#include <Base/InitializerList.h>

// 요소의 변환을 읽고 쓰는 노드를 시험한다(Docs/Design/ControlRig 9.3절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_element_transform_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView TransformNodes[] = {
    "Rig.GetTransform",        "Rig.GetTransforms",        "Rig.SetTransform",
    "Rig.SetTranslation",      "Rig.SetRotation",          "Rig.SetScale",
    "Rig.SetTransforms",       "Rig.OffsetTransform",      "Rig.GetRelativeTransform",
    "Rig.ProjectToNewParent",  "Rig.SetRelativeTransform", "Rig.SetRelativeTranslation",
    "Rig.SetRelativeRotation", "Rig.ToWorldSpace",         "Rig.ToRigSpace",
};

constexpr int32 LocalSpace = static_cast<int32>(RigSpace::Local);
constexpr int32 GlobalSpace = static_cast<int32>(RigSpace::Global);

// 쓰는 노드의 핀이다. Set Transform, Set Transforms와 성분을 쓰는 노드가 같다.
enum SetPin : uint32 {
    SetItem,
    SetSpace,
    SetInitial,
    SetValue,
    SetWeight,
    SetChildren
};

// 기준을 받는 노드의 핀이다.
enum RelativePin : uint32 {
    RelativeChild,
    RelativeParent,
    RelativeInitial,
    RelativeValue,
    RelativeWeight,
    RelativeChildren
};

bool IsSameTransform(const Transform3d& left, const Transform3d& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

RigControlValue TransformValue(const Transform3d& local) noexcept {
    return RigControlValue::FromTransform(local.translation, Rotator<double>(), local.scale);
}

// 본 셋이 이어지고, 그 밖에 피벗과 컨트롤과 커브가 하나씩 있다.
struct TransformNodeScene : RigNodeProbe {
    explicit TransformNodeScene(StringView key, const RigNodeSettings& settings = {},
                                RigEvent runEvent = RigEvent::Forward) noexcept
        : RigNodeProbe(key, Type::Float, settings, runEvent) {
        CHECK(builder.AddCurve(Text("smile")));
        curve = hierarchy.Find({RigElementKind::Curve, Text("smile")});
    }

    uint32 root = Bone("root", NoElement, Turned(0.0, 90.0, 0.0, 10.0));
    uint32 middle = Bone("middle", root, At(10.0, 0.0, 0.0));
    uint32 tip = Bone("tip", middle, At(5.0, 0.0, 0.0));
    uint32 pivot = Pivot("pivot", root, At(0.0, 0.0, 7.0));
    uint32 control = Control("control", root, RigControlType::Transform, At(5.0, 0.0, 0.0));
    uint32 curve = NoElement;
};

} // namespace

} // namespace rig_element_transform_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ElementTransformNodeTests() noexcept {
    return rig_element_transform_node_tests_file::TransformNodes;
}

} // namespace rocks::rig_test

namespace rig_element_transform_node_tests_file {

TEST(RigTransformNodes_ReadEverySpaceAndPose) {
    TransformNodeScene scene("Rig.GetTransform");
    RigHierarchy& rig = scene.hierarchy;
    CHECK(rig.SetTransform(scene.middle, At(12.0, 1.0, 0.0), RigSpace::Local));
    CHECK(rig.SetTransform(scene.control, At(1.0, 0.0, 0.0), RigSpace::Local));
    for (const uint32 element : {scene.root, scene.middle, scene.tip, scene.pivot, scene.control}) {
        scene.Aim(0, element);
        for (const bool isInitial : {false, true}) {
            const RigPoseKind pose = isInitial ? RigPoseKind::Initial : RigPoseKind::Current;
            scene.Input(2).Get<bool>() = isInitial;
            for (const RigSpace space : {RigSpace::Local, RigSpace::Global}) {
                scene.Input(1).Get<int32>() = static_cast<int32>(space);
                CHECK(scene.Run().failureCount == 0);
                const bool isOffset =
                    element == scene.control && isInitial && space == RigSpace::Local;
                CHECK(IsSameTransform(scene.Output(0).Get<Transform3d>(),
                                      isOffset ? At(5.0, 0.0, 0.0)
                                               : rig.Transform(element, space, pose)));
            }
        }
    }

    scene.Aim(0, scene.curve);
    CHECK(IsFailure(scene.Run(), RigNodeError::WrongElementKind, rig.Key(scene.curve)));
    CHECK(IsIdentity(scene.Output(0).Get<Transform3d>()));
    const RigElementKey missing{RigElementKind::Bone, scene.Text("nobody")};
    scene.Input(0).Get<RigElementRef>() = RigElementRef{missing};
    CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, missing));
    CHECK(IsIdentity(scene.Output(0).Get<Transform3d>()));
}

// 읽지 못한 자리는 항등으로 남아 번호가 밀리지 않는다.
TEST(RigTransformNodes_ReadManyKeepsThePlaces) {
    TransformNodeScene scene("Rig.GetTransforms");
    scene.AimAll(0, scene.tip, NoElement, scene.curve, scene.root);
    const RigExecuteResult result = scene.Run();
    CHECK(result.isComplete && result.failureCount == 2);
    const Span<const Transform3d> found = scene.Output(0).Values<Transform3d>();
    REQUIRE(found.Size() == 4);
    CHECK(IsSameTransform(found[0], scene.Global(scene.tip)) && IsIdentity(found[1]) &&
          IsIdentity(found[2]) && IsSameTransform(found[3], scene.Global(scene.root)));
    scene.AimAll(0, scene.middle);
    scene.Input(1).Get<int32>() = LocalSpace;
    CHECK(scene.Run().failureCount == 0);
    REQUIRE(scene.Output(0).AsArray().Count() == 1);
    CHECK(IsSameTransform(scene.Output(0).Values<Transform3d>()[0], At(10.0, 0.0, 0.0)));
}

// 읽은 global이 넘치면 하나를 읽을 때처럼 알리고 항등을 둔다.
TEST(RigTransformNodes_ReadManyReportsOverflow) {
    RigNodeProbe probe("Rig.GetTransforms", RigValueType::Transform);
    Transform3d large = At(1.0, 0.0, 0.0);
    large.scale = Vec3d::Splat(1.0e200);
    const uint32 parent = probe.Bone("parent", NoElement, large);
    const uint32 child = probe.Bone("child", parent, large);
    const uint32 other = probe.Bone("other", NoElement, At(3.0, 0.0, 0.0));
    probe.AimAll(0, child, other);
    CHECK(IsFailure(probe.Run(), RigNodeError::NotFinite, probe.hierarchy.Key(child)));
    const Span<Transform3d> values = probe.Output(0).Values<Transform3d>();
    CHECK(values.Size() == 2 && IsIdentity(values[0]) &&
          NearTransform(values[1], At(3.0, 0.0, 0.0)));
}

// 섞은 목표가 넘치면 컨트롤의 값도 그대로다.
TEST(RigTransformNodes_FailedPlacementKeepsTheValue) {
    RigNodeProbe probe("Rig.SetTransform", RigValueType::Transform, {}, RigEvent::Construction);
    Transform3d large = At(0.0, 0.0, 0.0);
    large.scale = Vec3d::Splat(1.0e200);
    const uint32 parent = probe.Bone("parent", NoElement, large);
    const uint32 control = probe.Control("control", parent, RigControlType::Transform);
    CHECK(probe.hierarchy.SetTransform(control, large, RigSpace::Local, RigPoseKind::Initial));
    const RigControlValue before = probe.hierarchy.ControlValue(control, RigPoseKind::Initial);
    probe.Aim(0, control);
    probe.Input(2).Get<bool>() = true;
    probe.Input(4).Get<double>() = 0.5;
    const RigExecuteResult result = probe.Run();
    CHECK(result.failureCount != 0 && result.firstFailure.error == RigNodeError::NotFinite);
    CHECK(probe.hierarchy.ControlValue(control, RigPoseKind::Initial) == before);
}

TEST(RigTransformNodes_WriteWithWeightAndChildren) {
    TransformNodeScene scene("Rig.SetTransform");
    RigHierarchy& rig = scene.hierarchy;
    const auto reset = [&rig]() noexcept { rig.ResetToInitial(); };
    scene.Aim(SetItem, scene.middle);
    const Transform3d start = scene.Global(scene.middle);
    const Transform3d target = Turned(0.0, 0.0, 40.0, 30.0);
    scene.Input(SetValue).Get<Transform3d>() = target;
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearTransform(scene.Global(scene.middle), target));
    CHECK(NearTransform(scene.Local(scene.tip), At(5.0, 0.0, 0.0)));

    reset();
    const Transform3d held = scene.Global(scene.tip);
    scene.Input(SetChildren).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearTransform(scene.Global(scene.middle), target) &&
          NearTransform(scene.Global(scene.tip), held));

    reset();
    scene.Input(SetSpace).Get<int32>() = LocalSpace;
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearTransform(scene.Local(scene.middle), target));

    reset();
    scene.Input(SetSpace).Get<int32>() = GlobalSpace;
    scene.Input(SetWeight).Get<double>() = 0.25;
    CHECK(scene.Run().failureCount == 0);
    const Transform3d mixed = scene.Global(scene.middle);
    CHECK((mixed.translation - (start.translation * 0.75 + target.translation * 0.25)).Length() <
          1.0e-9);
    CHECK(NearRotation(mixed.rotation, Slerp(start.rotation, target.rotation, 0.25)));

    // 가중은 0에서 1로 자른다.
    for (const double weight : {0.0, -3.0, 1.0e-9, 1.0 - 1.0e-9, 7.0}) {
        reset();
        scene.Input(SetWeight).Get<double>() = weight;
        CHECK(scene.Run().failureCount == 0);
        CHECK(NearTransform(scene.Global(scene.middle), weight < 0.5 ? start : target));
    }
}

TEST(RigTransformNodes_RejectWhatCannotBeWritten) {
    TransformNodeScene scene("Rig.SetTransform");
    scene.Aim(SetItem, scene.middle);
    const Transform3d start = scene.Global(scene.middle);
    const RigElementKey key = scene.hierarchy.Key(scene.middle);
    Transform3d bad = At(1.0, NotNumber, 0.0);
    scene.Input(SetValue).Get<Transform3d>() = bad;
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, key));
    bad = At(1.0, 0.0, 0.0);
    bad.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    scene.Input(SetValue).Get<Transform3d>() = bad;
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, key));
    scene.Input(SetValue).Get<Transform3d>() = At(1.0, 0.0, 0.0);
    scene.Input(SetWeight).Get<double>() = NotNumber;
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, RigElementKey()));
    CHECK(IsSameTransform(scene.Global(scene.middle), start));

    // 길이가 1이 아닌 회전은 맞춰 쓴다.
    bad.rotation = Quatd(0.0, 0.0, 5.0, 5.0);
    scene.Input(SetWeight).Get<double>() = 1.0;
    scene.Input(SetValue).Get<Transform3d>() = bad;
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearRotation(scene.Global(scene.middle).rotation,
                       Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    scene.Aim(SetItem, scene.curve);
    CHECK(IsFailure(scene.Run(), RigNodeError::WrongElementKind, scene.hierarchy.Key(scene.curve)));
}

// 성분 하나를 쓰면 나머지는 그대로다. 회전은 쓸 때마다 길이를 맞춰 끝자리가 달라질 수 있다.
TEST(RigTransformNodes_WriteOnePart) {
    const Transform3d start(Rotator<double>(10.0, 20.0, 30.0).ToQuaternion(), Vec3d(1.0, 2.0, 3.0),
                            Vec3d(2.0, 3.0, 4.0));
    for (const int32 space : {LocalSpace, GlobalSpace}) {
        TransformNodeScene move("Rig.SetTranslation");
        TransformNodeScene turn("Rig.SetRotation");
        TransformNodeScene grow("Rig.SetScale");
        for (TransformNodeScene* const scene : {&move, &turn, &grow}) {
            CHECK(scene->hierarchy.SetTransform(scene->root, start, RigSpace::Global));
            scene->Aim(SetItem, scene->root);
            scene->Input(SetSpace).Get<int32>() = space;
        }

        const Quatd turned = Rotator<double>(0.0, 0.0, 77.0).ToQuaternion();
        move.Input(SetValue).Get<Vec3d>() = Vec3d(9.0, 8.0, 7.0);
        turn.Input(SetValue).Get<Quatd>() = turned;
        CHECK(move.Run().failureCount == 0 && turn.Run().failureCount == 0);
        const Transform3d moved = move.Global(move.root);
        CHECK(moved.translation == Vec3d(9.0, 8.0, 7.0) &&
              NearRotation(moved.rotation, start.rotation) && moved.scale == start.scale);
        const Transform3d after = turn.Global(turn.root);
        CHECK(after.translation == start.translation && after.scale == start.scale &&
              NearRotation(after.rotation, turned));
        // 크기의 기본값은 1이다.
        CHECK(grow.Run().failureCount == 0);
        const Transform3d grown = grow.Global(grow.root);
        CHECK(grown.translation == start.translation &&
              NearRotation(grown.rotation, start.rotation) && grown.scale == Vec3d::One());
    }
}

// 만들기에서 컨트롤의 Initial에 쓰면 값이 아니라 오프셋이 바뀌고 Current도 함께다.
TEST(RigTransformNodes_ConstructionPlacesControls) {
    for (const int32 space : {LocalSpace, GlobalSpace}) {
        TransformNodeScene scene("Rig.SetTransform", {}, RigEvent::Construction);
        RigHierarchy& rig = scene.hierarchy;
        CHECK(rig.SetControlValue(scene.control, TransformValue(At(3.0, 0.0, 0.0)),
                                  RigPoseKind::Initial));
        scene.Aim(SetItem, scene.control);
        scene.Input(SetSpace).Get<int32>() = space;
        scene.Input(SetInitial).Get<bool>() = true;
        const Transform3d target = Turned(0.0, 30.0, 0.0, 44.0);
        scene.Input(SetValue).Get<Transform3d>() = target;
        CHECK(scene.Run().failureCount == 0);
        for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
            CHECK(IsIdentity(rig.Transform(scene.control, RigSpace::Local, pose)));
            CHECK(NearTransform(space == LocalSpace
                                    ? rig.PlacedLocal(scene.control, pose)
                                    : rig.Transform(scene.control, RigSpace::Global, pose),
                                target));
        }
    }
}

// UE는 읽으면 값을, 쓰면 오프셋을 가리켜 회전만 바꾼 컨트롤이 부모의 원점으로 튄다.
TEST(RigTransformNodes_TurningAPlacedControlKeepsItsPlace) {
    TransformNodeScene scene("Rig.SetRotation", {}, RigEvent::Construction);
    scene.Aim(SetItem, scene.control);
    scene.Input(SetSpace).Get<int32>() = LocalSpace;
    scene.Input(SetInitial).Get<bool>() = true;
    const Quatd turn = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    scene.Input(SetValue).Get<Quatd>() = turn;
    scene.Input(SetWeight).Get<double>() = 0.5;
    CHECK(scene.Run().failureCount == 0);
    const Transform3d placed = scene.hierarchy.PlacedLocal(scene.control, RigPoseKind::Initial);
    CHECK((placed.translation - Vec3d(5.0, 0.0, 0.0)).Length() < 1.0e-9);
    CHECK(NearRotation(placed.rotation, Rotator<double>(0.0, 45.0, 0.0).ToQuaternion()));
}

// 정방향에서 Initial에 쓰면 값과 Current는 그대로다.
TEST(RigTransformNodes_ForwardWritesOfInitialKeepTheRest) {
    TransformNodeScene scene("Rig.SetTransform");
    RigHierarchy& rig = scene.hierarchy;
    CHECK(rig.SetControlValue(scene.control, TransformValue(At(3.0, 0.0, 0.0)),
                              RigPoseKind::Initial));
    const Transform3d current = scene.Global(scene.control);
    scene.Aim(SetItem, scene.control);
    scene.Input(SetInitial).Get<bool>() = true;
    const Transform3d target = At(1.0, 2.0, 3.0);
    scene.Input(SetValue).Get<Transform3d>() = target;
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearTransform(rig.Transform(scene.control, RigSpace::Global, RigPoseKind::Initial),
                        target));
    CHECK(IsSameTransform(rig.Transform(scene.control, RigSpace::Local, RigPoseKind::Initial),
                          At(3.0, 0.0, 0.0)));
    CHECK(IsSameTransform(scene.Global(scene.control), current));

    scene.Aim(SetItem, scene.middle);
    const Transform3d middle = scene.Global(scene.middle);
    CHECK(scene.Run().failureCount == 0);
    CHECK(
        NearTransform(rig.Transform(scene.middle, RigSpace::Global, RigPoseKind::Initial), target));
    CHECK(IsSameTransform(scene.Global(scene.middle), middle));
}

// 부모 0→10, 자식 10→20을 반만 쓰면 자식은 15다. 하나씩 읽고 쓰면 17.5가 된다.
TEST(RigTransformNodes_WriteManyMovesEachOnce) {
    for (const bool isChildFirst : {false, true}) {
        TransformNodeScene scene("Rig.SetTransforms");
        const uint32 parent = scene.Bone("parent", NoElement, At(0.0, 0.0, 0.0));
        const uint32 child = scene.Bone("child", parent, At(10.0, 0.0, 0.0));
        scene.AimAll(SetItem, isChildFirst ? child : parent, isChildFirst ? parent : child);
        const RigValueSlot values = scene.Input(SetValue);
        CHECK(values.Resize(2));
        values.Values<Transform3d>()[isChildFirst ? 1 : 0] = At(10.0, 0.0, 0.0);
        values.Values<Transform3d>()[isChildFirst ? 0 : 1] = At(20.0, 0.0, 0.0);
        scene.Input(SetWeight).Get<double>() = 0.5;
        CHECK(scene.Run().failureCount == 0);
        CHECK(NearTransform(scene.Global(parent), At(5.0, 0.0, 0.0)));
        CHECK(NearTransform(scene.Global(child), At(15.0, 0.0, 0.0)));
    }
}

TEST(RigTransformNodes_WriteManyHandlesBadItems) {
    TransformNodeScene scene("Rig.SetTransforms");
    const Transform3d start = scene.Global(scene.middle);
    scene.AimAll(SetItem, scene.middle, scene.tip);
    const RigValueSlot values = scene.Input(SetValue);
    CHECK(values.Resize(1));
    CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, RigElementKey()));
    CHECK(IsSameTransform(scene.Global(scene.middle), start));

    // 틀린 항목만 건너뛰고, 같은 요소는 뒤의 것이 남는다.
    scene.AimAll(SetItem, scene.middle, NoElement, scene.tip, scene.middle);
    CHECK(values.Resize(4));
    values.Values<Transform3d>()[0] = At(1.0, 0.0, 0.0);
    values.Values<Transform3d>()[2] = At(NotNumber, 0.0, 0.0);
    values.Values<Transform3d>()[3] = At(4.0, 0.0, 0.0);
    const RigExecuteResult result = scene.Run();
    CHECK(result.isComplete && result.failureCount == 2);
    CHECK(NearTransform(scene.Global(scene.middle), At(4.0, 0.0, 0.0)));
    CHECK(NearTransform(scene.Local(scene.tip), At(5.0, 0.0, 0.0)));

    scene.AimAll(SetItem);
    CHECK(values.Resize(0));
    CHECK(scene.Run().failureCount == 0);
}

// 부모를 섞어 따르는 요소가 있어도, 목록의 차례가 어떻든 모두 제 목표에 간다.
TEST(RigTransformNodes_WriteManyIgnoresTheOrder) {
    RandomStream random(404);
    for (uint32 round = 0; round < 60; ++round) {
        const bool isConstruction = round % 3 == 0;
        TransformNodeScene scene("Rig.SetTransforms", {},
                                 isConstruction ? RigEvent::Construction : RigEvent::Forward);
        RigHierarchy& rig = scene.hierarchy;
        constexpr uint32 Count = 14;
        uint32 elements[Count];
        for (uint32 index = 0; index < Count; ++index) {
            const Name name = scene.Numbered("e", index);
            const uint32 parent = index == 0 ? NoElement : elements[random.NextUInt32Below(index)];
            const auto added = index % 3 == 1
                                   ? scene.builder.AddControl(name, parent, RigControlSettings(),
                                                              RandomTransform(random))
                                   : scene.builder.AddPivot(name, parent, RandomTransform(random));
            REQUIRE(added);
            elements[index] = added.Value();
            if (index > 2 && random.NextUInt32Below(2) == 0) {
                const uint32 other = elements[random.NextUInt32Below(index)];
                if (other != parent) {
                    CHECK(scene.builder.AddParent(elements[index], other,
                                                  RigParentWeight(random.NextDouble01())));
                }
            }
        }

        for (uint32 index = Count - 1; index != 0; --index) {
            const uint32 other = random.NextUInt32Below(index + 1);
            const uint32 moved = elements[index];
            elements[index] = elements[other];
            elements[other] = moved;
        }

        const RigValueSlot items = scene.Input(SetItem);
        const RigValueSlot values = scene.Input(SetValue);
        CHECK(items.Resize(Count) && values.Resize(Count));
        for (uint32 index = 0; index < Count; ++index) {
            items.Values<RigElementRef>()[index] = scene.RefTo(elements[index]);
            values.Values<Transform3d>()[index] = RandomTransform(random);
        }

        scene.Input(SetInitial).Get<bool>() = isConstruction;
        scene.Input(SetChildren).Get<bool>() = round % 2 == 0;
        CHECK(scene.Run().failureCount == 0);
        for (uint32 index = 0; index < Count; ++index) {
            const Transform3d& target = values.Values<Transform3d>()[index];
            CHECK(NearTransform(scene.Global(elements[index]), target, 1.0e-5));
            CHECK(!isConstruction || NearTransform(rig.Transform(elements[index], RigSpace::Global,
                                                                 RigPoseKind::Initial),
                                                   target, 1.0e-5));
        }
    }
}

// 오프셋을 먼저, 지금 global을 나중에 한다.
TEST(RigTransformNodes_OffsetIsInTheSpaceOfTheItem) {
    TransformNodeScene scene("Rig.OffsetTransform");
    scene.Aim(0, scene.middle);
    const Transform3d start = scene.Global(scene.middle);
    const Transform3d offset = Turned(0.0, 0.0, 25.0, 3.0);
    scene.Input(1).Get<Transform3d>() = offset;
    CHECK(scene.Run().failureCount == 0);
    const Transform3d expected = Transform3d::MultiplyDiscardShear(offset, start);
    CHECK(NearTransform(scene.Global(scene.middle), expected));
    // root가 yaw 90°이므로 X로 3은 global에서 Y로 3이다.
    CHECK((scene.Global(scene.middle).translation - start.translation - Vec3d(0.0, 3.0, 0.0))
              .Length() < 1.0e-9);
    scene.hierarchy.ResetToInitial();
    scene.Input(2).Get<double>() = 0.5;
    CHECK(scene.Run().failureCount == 0);
    CHECK((scene.Global(scene.middle).translation - start.translation - Vec3d(0.0, 1.5, 0.0))
              .Length() < 1.0e-9);
}

TEST(RigTransformNodes_RelativeReadsAndWritesAgree) {
    RandomStream random(77);
    TransformNodeScene get("Rig.GetRelativeTransform");
    TransformNodeScene set("Rig.SetRelativeTransform");
    TransformNodeScene project("Rig.ProjectToNewParent");
    for (uint32 round = 0; round < 200; ++round) {
        for (TransformNodeScene* const scene : {&get, &set, &project}) {
            scene->hierarchy.ResetToInitial();
        }

        const Transform3d parent = RandomTransform(random);
        const Transform3d wanted = RandomTransform(random);
        CHECK(set.hierarchy.SetTransform(set.pivot, parent, RigSpace::Global));
        set.Aim(RelativeChild, set.tip);
        set.Aim(RelativeParent, set.pivot);
        set.Input(RelativeValue).Get<Transform3d>() = wanted;
        CHECK(set.Run().failureCount == 0);
        const Transform3d placed = set.Global(set.tip);
        CHECK(NearTransform(placed, Transform3d::MultiplyDiscardShear(wanted, parent)));

        CHECK(get.hierarchy.SetTransform(get.tip, placed, RigSpace::Global) &&
              get.hierarchy.SetTransform(get.pivot, parent, RigSpace::Global));
        get.Aim(0, get.tip);
        get.Aim(2, get.pivot);
        CHECK(get.Run().failureCount == 0);
        CHECK(NearTransform(get.Output(0).Get<Transform3d>(), wanted));

        const Transform3d next = RandomTransform(random);
        CHECK(project.hierarchy.SetTransform(project.tip, placed, RigSpace::Global) &&
              project.hierarchy.SetTransform(project.pivot, parent, RigSpace::Global) &&
              project.hierarchy.SetTransform(project.control, next, RigSpace::Global));
        project.Aim(0, project.tip);
        project.Aim(2, project.pivot);
        project.Aim(4, project.control);
        CHECK(project.Run().failureCount == 0);
        CHECK(NearTransform(project.Output(0).Get<Transform3d>(),
                            Transform3d::MultiplyDiscardShear(wanted, next)));
    }
}

// Initial 핀은 요소마다 따로다.
TEST(RigTransformNodes_RelativeCanUseTheInitialPose) {
    TransformNodeScene scene("Rig.GetRelativeTransform");
    CHECK(scene.hierarchy.SetTransform(scene.root, At(100.0, 0.0, 0.0), RigSpace::Global));
    scene.Aim(0, scene.tip);
    scene.Aim(2, scene.root);
    for (const bool isChildInitial : {false, true}) {
        for (const bool isParentInitial : {false, true}) {
            scene.Input(1).Get<bool>() = isChildInitial;
            scene.Input(3).Get<bool>() = isParentInitial;
            CHECK(scene.Run().failureCount == 0);
            const auto global = [&scene](uint32 element, bool isInitial) noexcept {
                return scene.hierarchy.Transform(element, RigSpace::Global,
                                                 isInitial ? RigPoseKind::Initial
                                                           : RigPoseKind::Current);
            };
            CHECK(NearTransform(scene.Output(0).Get<Transform3d>(),
                                global(scene.tip, isChildInitial)
                                    .RelativeToDiscardShear(global(scene.root, isParentInitial))));
        }
    }
}

// 부모의 크기가 0이어도 정한 성분만 바뀌고 자식이 눌리지 않는다.
TEST(RigTransformNodes_RelativePartsKeepTheRest) {
    for (const double scale : {1.0, 0.0, -2.0}) {
        TransformNodeScene move("Rig.SetRelativeTranslation");
        TransformNodeScene turn("Rig.SetRelativeRotation");
        Transform3d parent = Turned(0.0, 90.0, 0.0, 50.0);
        parent.scale = Vec3d::Splat(scale);
        for (TransformNodeScene* const scene : {&move, &turn}) {
            CHECK(scene->hierarchy.SetTransform(scene->pivot, parent, RigSpace::Global));
            scene->Aim(RelativeChild, scene->middle);
            scene->Aim(RelativeParent, scene->pivot);
        }

        const Transform3d start = move.Global(move.middle);
        move.Input(RelativeValue).Get<Vec3d>() = Vec3d(1.0, 2.0, 3.0);
        CHECK(move.Run().failureCount == 0);
        const Transform3d moved = move.Global(move.middle);
        CHECK((moved.translation - parent.TransformPoint(Vec3d(1.0, 2.0, 3.0))).Length() < 1.0e-9);
        CHECK(NearRotation(moved.rotation, start.rotation) &&
              (moved.scale - start.scale).Length() < 1.0e-9);

        const Quatd wanted = Rotator<double>(0.0, 15.0, 0.0).ToQuaternion();
        turn.Input(RelativeValue).Get<Quatd>() = wanted;
        CHECK(turn.Run().failureCount == 0);
        const Transform3d turned = turn.Global(turn.middle);
        // 세 축을 모두 뒤집으면 회전은 그대로다.
        CHECK(NearRotation(turned.rotation, parent.rotation * wanted));
        CHECK((turned.translation - start.translation).Length() < 1.0e-9 &&
              (turned.scale - start.scale).Length() < 1.0e-9);
    }
}

// 부모와 자식이 같은 요소거나 자식이 부모의 아래여도 읽은 값으로 한 번만 쓴다.
TEST(RigTransformNodes_RelativeToAChildReadsOnce) {
    TransformNodeScene scene("Rig.SetRelativeTransform");
    scene.Aim(RelativeChild, scene.root);
    scene.Aim(RelativeParent, scene.tip);
    const Transform3d tip = scene.Global(scene.tip);
    scene.Input(RelativeValue).Get<Transform3d>() = At(1.0, 0.0, 0.0);
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearTransform(scene.Global(scene.root),
                        Transform3d::MultiplyDiscardShear(At(1.0, 0.0, 0.0), tip)));
}

TEST(RigTransformNodes_WorldAndRigSpaceComeBack) {
    RandomStream random(9);
    for (const RigSpaceValueType type :
         {RigSpaceValueType::Position, RigSpaceValueType::Vector, RigSpaceValueType::Rotation,
          RigSpaceValueType::Transform}) {
        TransformNodeScene world("Rig.ToWorldSpace", type);
        TransformNodeScene rig("Rig.ToRigSpace", type);
        for (uint32 round = 0; round < 100; ++round) {
            Transform3d place = RandomTransform(random);
            place.scale = place.scale * (round % 2 == 0 ? 1.0 : -1.0);
            world.input.rigToWorld = place;
            rig.input.rigToWorld = place;
            const Transform3d value = RandomTransform(random);
            const RigValueSlot given = world.Input(0);
            const RigValueSlot found = world.Output(0);
            if (type == RigSpaceValueType::Transform) {
                given.Get<Transform3d>() = value;
                CHECK(world.Run().failureCount == 0);
                CHECK(NearTransform(found.Get<Transform3d>(),
                                    Transform3d::MultiplyDiscardShear(value, place)));
                rig.Input(0).Get<Transform3d>() = found.Get<Transform3d>();
                CHECK(rig.Run().failureCount == 0);
                CHECK(NearTransform(rig.Output(0).Get<Transform3d>(), value));
            } else if (type == RigSpaceValueType::Rotation) {
                given.Get<Quatd>() = value.rotation;
                CHECK(world.Run().failureCount == 0);
                CHECK(NearRotation(found.Get<Quatd>(), place.rotation * value.rotation));
                rig.Input(0).Get<Quatd>() = found.Get<Quatd>();
                CHECK(rig.Run().failureCount == 0);
                CHECK(NearRotation(rig.Output(0).Get<Quatd>(), value.rotation));
            } else {
                given.Get<Vec3d>() = value.translation;
                CHECK(world.Run().failureCount == 0);
                const Vec3d expected = type == RigSpaceValueType::Position
                                           ? place.TransformPoint(value.translation)
                                           : place.TransformVector(value.translation);
                CHECK((found.Get<Vec3d>() - expected).Length() < 1.0e-9);
                rig.Input(0).Get<Vec3d>() = found.Get<Vec3d>();
                CHECK(rig.Run().failureCount == 0);
                CHECK((rig.Output(0).Get<Vec3d>() - value.translation).Length() < 1.0e-6);
            }
        }
    }
}

} // namespace rig_element_transform_node_tests_file
