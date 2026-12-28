#include "ControlRigTestAsset.h"

#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>

// 에셋에서 계층을 만드는 시험이다(Docs/Design/ControlRig 8.2절).
using namespace rocks;
using namespace rocks::rig_test;
using rocks::test::NFailAllocator;

namespace control_rig_hierarchy_tests_file {
using Kind = ControlRigProblem::Kind;

namespace {

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Pivot = RigElementKind::Pivot;
constexpr RigElementKind Control = RigElementKind::Control;
constexpr RigElementKind Curve = RigElementKind::Curve;

// 네 종류의 요소가 모두 있고 부모가 뒤에 있는 rig다.
void FillRig(RigAssetScene& scene) noexcept {
    const uint32 hand = scene.AddElement(Bone, "hand", At(10.0, 0.0, 0.0));
    scene.AddParent(hand, Bone, "arm");
    const uint32 arm = scene.AddElement(Bone, "arm", At(0.0, 5.0, 0.0));
    scene.AddParent(arm, Bone, "root");
    (void)scene.AddElement(Bone, "root", At(1.0, 0.0, 0.0));
    const uint32 pivot = scene.AddElement(Pivot, "grip", At(0.0, 0.0, 2.0));
    scene.AddParent(pivot, Bone, "hand", Vec3d(1.0, 0.0, 1.0));
    scene.AddParent(pivot, Bone, "root", Vec3d(0.0, 1.0, 0.0));
    const uint32 control = scene.AddControl("reach", RigControlType::Position, 1.0, 2.0, 3.0);
    scene.AddParent(control, Pivot, "grip");
    CHECK(scene.rig.elements[control].tags.TryPushBack(scene.Text("Arm")));
    const uint32 curve = scene.AddElement(Curve, "smile");
    ControlRigMetadata lengths(scene.allocator);
    lengths.name = scene.Text("lengths");
    lengths.isArray = true;
    CHECK(lengths.value.numbers.TryPushBack(3.0));
    CHECK(lengths.value.numbers.TryPushBack(4.0));
    CHECK(scene.rig.elements[curve].metadata.TryPushBack(Move(lengths)));
    ControlRigMetadata target(scene.allocator);
    target.name = scene.Text("target");
    target.type = RigValueType::Element;
    CHECK(target.value.numbers.TryPushBack(static_cast<double>(Control)));
    CHECK(target.value.names.TryPushBack(scene.Text("reach")));
    CHECK(scene.rig.elements[curve].metadata.TryPushBack(Move(target)));
}

} // namespace

TEST(ControlRigHierarchy_BuildsEveryKind) {
    RigAssetScene scene;
    FillRig(scene);
    REQUIRE(scene.Build() == ErrorCode::None);
    CHECK(scene.problems.IsEmpty());
    RigHierarchy& rig = scene.built;
    REQUIRE(rig.ElementCount() == scene.rig.elements.Size());
    for (uint32 index = 0; index < rig.ElementCount(); ++index) {
        const ControlRigElement& source = scene.rig.elements[index];
        CHECK((rig.Key(index) == RigElementKey{source.kind, source.name}));
        CHECK(rig.ParentCount(index) == source.parents.Size());
    }

    // 적힌 변환은 부모 기준이다. 부모가 목록의 뒤에 있어도 같다.
    CHECK(NearTransform(rig.Transform(0, RigSpace::Global), At(11.0, 5.0, 0.0)));
    CHECK(
        NearTransform(rig.Transform(0, RigSpace::Local, RigPoseKind::Initial), At(10.0, 0.0, 0.0)));
    CHECK(rig.ParentWeight(3, 0) == RigParentWeight(1.0, 0.0, 1.0));
    CHECK(rig.ParentWeight(3, 1) == RigParentWeight(0.0, 1.0, 0.0));
    CHECK(NearTransform(rig.Transform(3, RigSpace::Global), At(11.0, 5.0, 2.0)));
    const RigPoseKind poses[] = {RigPoseKind::Initial, RigPoseKind::Current};
    for (const RigPoseKind pose : poses) {
        CHECK(rig.ControlValue(4, pose) == RigControlValue::FromVec3(Vec3d(1.0, 2.0, 3.0)));
        CHECK(NearTransform(rig.Transform(4, RigSpace::Global, pose), At(12.0, 7.0, 5.0)));
    }

    CHECK(rig.HasTag(4, scene.Text("Arm")) && !rig.HasTag(0, scene.Text("Arm")));
    CHECK(!rig.HasCurveValue(5));
    RigValueView value;
    REQUIRE(rig.FindMetadata(5, scene.Text("lengths"), value) && value.IsArray());
    CHECK(value.Values<double>().Size() == 2 && value.Values<double>()[1] == 4.0);
    REQUIRE(rig.FindMetadata(5, scene.Text("target"), value) && !value.IsArray());
    CHECK((value.Get<RigElementRef>().key == RigElementKey{Control, scene.Text("reach")}));
}

TEST(ControlRigHierarchy_ReadsControlSettings) {
    RigAssetScene scene;
    const uint32 lid = scene.AddControl("lid", RigControlType::Float, 50.0);
    scene.rig.elements[lid].transform = At(0.0, 0.0, 7.0);
    ControlRigControl& control = scene.rig.controls[0];
    control.role = RigControlRole::Proxy;
    control.primaryAxis = RigControlAxis::Z;
    control.rotationOrder = RigRotationOrder::ZYX;
    ControlRigLimit limit;
    limit.maximum = 30.0;
    limit.hasMaximum = true;
    CHECK(control.limits.TryPushBack(limit));
    control.isShapeVisible = false;
    control.shapeColor = Color::Green();
    control.shapeName = scene.Text("Circle");
    control.shapeTransform = At(1.0, 2.0, 3.0);
    REQUIRE(scene.Build() == ErrorCode::None);
    const RigControlSettings& settings = scene.built.ControlSettings(0);
    CHECK(settings.type == RigControlType::Float && settings.role == RigControlRole::Proxy);
    CHECK(settings.primaryAxis == RigControlAxis::Z);
    CHECK(settings.rotationOrder == RigRotationOrder::ZYX);
    CHECK(settings.limits[0].hasMaximum && !settings.limits[0].hasMinimum);
    CHECK(!settings.shape.isVisible && settings.shape.color == Color::Green());
    CHECK(settings.shape.name == scene.Text("Circle"));
    CHECK(NearTransform(settings.shape.transform, At(1.0, 2.0, 3.0)));

    // 처음 값도 제한으로 자른다.
    CHECK(scene.built.ControlValue(0).AsFloat() == 30.0);
    CHECK(scene.built.ControlValue(0, RigPoseKind::Initial).AsFloat() == 30.0);
    CHECK(NearTransform(scene.built.ControlOffset(0), At(0.0, 0.0, 7.0)));
}

// 채널은 부모 하나 아래에 있고 자리가 없다.
TEST(ControlRigHierarchy_PutsChannelsUnderTheirControl) {
    RigAssetScene scene;
    const uint32 channel = scene.AddControl("weight", RigControlType::Float, 0.25);
    scene.rig.controls[0].role = RigControlRole::Channel;
    scene.AddParent(channel, Control, "hand");
    (void)scene.AddControl("hand", RigControlType::Transform);
    REQUIRE(scene.Build() == ErrorCode::None);
    CHECK(scene.built.ParentCount(0) == 1 && scene.built.Parent(0, 0) == 1);
    CHECK(scene.built.ControlValue(0).AsFloat() == 0.25);

    scene.AddParent(channel, Control, "hand");
    CHECK(scene.HasOnly({.kind = Kind::InvalidParent, .element = 0, .item = 1}));
}

TEST(ControlRigHierarchy_FindsWrongElements) {
    const double infinite = platform::PlatformMath::Infinity<double>();
    {
        RigAssetScene scene;
        (void)scene.AddElement(Bone, "root");
        scene.rig.elements[0].kind = static_cast<RigElementKind>(RigElementKindCount);
        CHECK(scene.HasOnly({.kind = Kind::InvalidKind, .element = 0}));
        scene.rig.elements[0].kind = Bone;
        scene.rig.elements[0].name = Name();
        CHECK(scene.HasOnly({.kind = Kind::EmptyName, .element = 0}));
        scene.rig.elements[0].name = scene.Text("root");
        scene.rig.elements[0].transform.translation.x = infinite;
        CHECK(scene.HasOnly({.kind = Kind::InvalidTransform, .element = 0}));
        scene.rig.elements[0].transform = Transform3d::Identity();
        CHECK(scene.Build() == ErrorCode::None && scene.problems.IsEmpty());
        CHECK(scene.rig.elements[0].tags.TryPushBack(Name()));
        CHECK(scene.HasOnly({.kind = Kind::EmptyTag, .element = 0, .item = 0}));
    }

    // 종류가 다르면 이름이 같아도 된다.
    RigAssetScene scene;
    (void)scene.AddElement(Bone, "hand");
    (void)scene.AddElement(Pivot, "hand");
    CHECK(scene.Build() == ErrorCode::None);
    const uint32 again = scene.AddElement(Bone, "hand");
    // 앞의 것과 겹친 요소의 부모는 보지 않는다. 앞의 요소에 부모가 생기지 않는다.
    scene.AddParent(again, Bone, "missing");
    CHECK(scene.HasOnly({.kind = Kind::RepeatedName, .element = again}));
}

TEST(ControlRigHierarchy_FindsWrongParents) {
    RigAssetScene scene;
    (void)scene.AddElement(Bone, "a");
    (void)scene.AddElement(Bone, "b");
    const uint32 curve = scene.AddElement(Curve, "smile");
    const uint32 pivot = scene.AddElement(Pivot, "p");
    const auto check = [&scene](uint32 element, Kind kind, uint32 item) noexcept {
        CHECK(scene.HasOnly({.kind = kind, .element = element, .item = item}));
        scene.rig.elements[element].parents.Clear();
    };
    scene.AddParent(0, Bone, "missing");
    check(0, Kind::UnknownParent, 0);
    scene.AddParent(0, Pivot, "a");
    check(0, Kind::UnknownParent, 0);
    scene.AddParent(0, Curve, "smile");
    check(0, Kind::InvalidParent, 0);
    scene.AddParent(curve, Bone, "a");
    check(curve, Kind::InvalidParent, 0);
    scene.AddParent(0, Bone, "b");
    scene.AddParent(0, Pivot, "p");
    check(0, Kind::InvalidParent, 1);
    scene.AddParent(0, static_cast<RigElementKind>(9), "b");
    check(0, Kind::InvalidKind, 0);
    scene.AddParent(0, Bone, "a");
    check(0, Kind::ParentCycle, 0);
    scene.AddParent(pivot, Bone, "a");
    scene.AddParent(pivot, Bone, "a");
    check(pivot, Kind::RepeatedParent, 1);
    scene.AddParent(pivot, Bone, "a", Vec3d(platform::PlatformMath::Infinity<double>(), 1.0, 1.0));
    check(pivot, Kind::InvalidTransform, 0);
    scene.AddParent(1, Bone, "a");
    scene.AddParent(0, Bone, "b");
    CHECK(scene.HasOnly({.kind = Kind::ParentCycle, .element = 1, .item = 0}));
}

TEST(ControlRigHierarchy_FindsWrongControls) {
    RigAssetScene scene;
    (void)scene.AddControl("hand", RigControlType::Vec2);
    ControlRigControl& control = scene.rig.controls[0];
    const ControlRigProblem limits{.kind = Kind::InvalidLimits, .control = 0};
    const ControlRigProblem value{.kind = Kind::InvalidValue, .control = 0};
    CHECK(control.limits.TryResize(1));
    CHECK(scene.HasOnly(limits));
    CHECK(control.limits.TryResize(2));
    CHECK(scene.Build() == ErrorCode::None);
    control.limits[1].minimum = platform::PlatformMath::Infinity<double>();
    CHECK(scene.HasOnly(limits));
    control.limits.Clear();
    CHECK(control.value.TryResize(3));
    CHECK(scene.HasOnly(value));
    CHECK(control.value.TryResize(2));
    CHECK(scene.Build() == ErrorCode::None);
    control.value[1] = platform::PlatformMath::Infinity<double>();
    CHECK(scene.HasOnly(value));
    control.value.Clear();
    control.shapeTransform.scale.x = platform::PlatformMath::Infinity<double>();
    CHECK(scene.HasOnly({.kind = Kind::InvalidTransform, .control = 0}));
    control.shapeTransform = Transform3d::Identity();
    control.type = static_cast<RigControlType>(9);
    CHECK(scene.HasOnly({.kind = Kind::InvalidKind, .control = 0}));
    control.type = RigControlType::Transform;
    control.rotationOrder = static_cast<RigRotationOrder>(6);
    CHECK(scene.HasOnly({.kind = Kind::InvalidKind, .control = 0}));
    control.rotationOrder = RigRotationOrder::XYZ;
    CHECK(scene.Build() == ErrorCode::None);

    (void)scene.AddElement(Control, "foot");
    CHECK(scene.HasOnly({.kind = Kind::MissingControl, .element = 1}));
    ControlRigControl foot(scene.allocator);
    foot.name = scene.Text("hand");
    CHECK(scene.rig.controls.TryPushBack(Move(foot)));
    scene.rig.elements[1].kind = Pivot;
    CHECK(scene.HasOnly({.kind = Kind::RepeatedName, .control = 1}));
    scene.rig.controls[1].name = Name();
    CHECK(scene.HasOnly({.kind = Kind::EmptyName, .control = 1}));
    scene.rig.controls[1].name = scene.Text("foot");
    CHECK(scene.HasOnly({.kind = Kind::UnusedControl, .control = 1}));
}

TEST(ControlRigHierarchy_FindsWrongMetadata) {
    RigAssetScene scene;
    (void)scene.AddElement(Bone, "root");
    Array<ControlRigMetadata>& list = scene.rig.elements[0].metadata;
    CHECK(list.TryPushBack(ControlRigMetadata(scene.allocator)));
    const auto wrong = [&scene](uint32 item) noexcept {
        return scene.HasOnly({.kind = Kind::InvalidMetadata, .element = 0, .item = item});
    };
    CHECK(wrong(0));
    list[0].name = scene.Text("length");
    CHECK(scene.Build() == ErrorCode::None);
    CHECK(list[0].value.numbers.TryPushBack(1.0));
    CHECK(list[0].value.numbers.TryPushBack(2.0));
    CHECK(wrong(0));
    list[0].isArray = true;
    CHECK(scene.Build() == ErrorCode::None);
    list[0].type = RigValueType::Vec3;
    CHECK(wrong(0));
    list[0].type = static_cast<RigValueType>(RigValueTypeCount);
    CHECK(wrong(0));
    // 자세는 비어 있어도 에셋의 메타데이터가 되지 못한다.
    list[0].type = RigValueType::PoseItem;
    list[0].value.numbers.Clear();
    CHECK(wrong(0));
    CHECK(list[0].value.numbers.TryPushBack(1.0) && list[0].value.numbers.TryPushBack(2.0));
    list[0].type = RigValueType::Float;
    ControlRigMetadata again(scene.allocator);
    again.name = scene.Text("length");
    CHECK(list.TryPushBack(Move(again)));
    CHECK(wrong(1));
}

// 하나씩 고치지 않아도 되도록 잘못을 모두 알린다.
TEST(ControlRigHierarchy_ReportsEveryProblem) {
    RigAssetScene scene;
    (void)scene.AddElement(Bone, "root");
    scene.rig.elements[0].name = Name();
    const uint32 bone = scene.AddElement(Bone, "hand");
    scene.AddParent(bone, Bone, "root");
    (void)scene.AddElement(Control, "reach");
    ControlRigControl extra(scene.allocator);
    extra.name = scene.Text("extra");
    CHECK(scene.rig.controls.TryPushBack(Move(extra)));
    CHECK(scene.Build() == ErrorCode::InvalidArgument);
    const ControlRigProblem expected[] = {
        {.kind = Kind::EmptyName, .element = 0},
        {.kind = Kind::MissingControl, .element = 2},
        {.kind = Kind::UnknownParent, .element = bone, .item = 0},
        {.kind = Kind::UnusedControl, .control = 0},
    };
    REQUIRE(scene.problems.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(scene.problems[index] == expected[index]);
        CHECK(DescribeControlRigProblem(expected[index].kind)[0] != '\0');
    }

    // 목록을 주지 않아도 된다.
    CHECK(BuildRigHierarchy(scene.rig, scene.built).Error() == ErrorCode::InvalidArgument);
}

TEST(ControlRigHierarchy_ReplacesTheOldHierarchy) {
    RigAssetScene scene;
    FillRig(scene);
    REQUIRE(scene.Build() == ErrorCode::None);
    RigAssetScene other;
    (void)other.AddElement(Bone, "only");
    REQUIRE(BuildRigHierarchy(other.rig, scene.built));
    CHECK(scene.built.ElementCount() == 1);
}

TEST(ControlRigHierarchy_FailsCleanly) {
    RigAssetScene scene;
    FillRig(scene);
    NFailAllocator failing(scene.allocator);
    uint64 attempt = 1;
    for (;; ++attempt) {
        failing.FailOnAttempt(attempt);
        RigHierarchy hierarchy(failing);
        const auto built = BuildRigHierarchy(scene.rig, hierarchy);
        if (built) {
            break;
        }

        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(hierarchy.ElementCount() == 0);
    }

    CHECK(attempt > 10);
}

// 부모가 모두 뒤에 있는 큰 rig다. 요소마다 연결을 모두 훑으면 끝나지 않는다.
TEST(ControlRigHierarchy_BuildsLongChainsQuickly) {
    RigAssetScene scene;
    constexpr uint32 Count = 20000;
    CHECK(scene.rig.elements.TryReserve(Count));
    for (uint32 index = 0; index < Count; ++index) {
        ControlRigElement element(scene.allocator);
        element.name = scene.Numbered("b", index);
        element.transform = At(1.0, 0.0, 0.0);
        if (index != 0) {
            ControlRigParent parent;
            parent.name = scene.Numbered("b", (index - 1) / 2);
            CHECK(element.parents.TryPushBack(parent));
        }

        CHECK(scene.rig.elements.TryPushBack(Move(element)));
    }

    REQUIRE(scene.Build() == ErrorCode::None);
    CHECK(scene.built.Transform(6, RigSpace::Global).translation.x == 3.0);
}

TEST(ControlRigValue_ReadsEveryType) {
    RigScene scene;
    RigArray out(RigValueType::Float, scene.allocator);
    for (uint32 index = 0; index < RigValueTypeCount; ++index) {
        const RigValueType type = static_cast<RigValueType>(index);
        const bool hasName = type == RigValueType::Name || type == RigValueType::Element;
        const uint32 width = RigValueLayoutOf(type).numberCount - (hasName ? 1 : 0);
        ControlRigValue value(scene.allocator);
        CHECK(ReadControlRigValue(value, type, false, out));
        CHECK(out.Type() == type && out.Count() == 1);
        CHECK(ReadControlRigValue(value, type, true, out));
        CHECK(out.Type() == type && out.Count() == 0);
        if (type == RigValueType::PoseItem) {
            // 적을 수가 없으므로 비어 있을 때만 읽는다.
            CHECK(value.numbers.TryPushBack(0.0));
            CHECK(ReadControlRigValue(value, type, true, out).Error() ==
                  ErrorCode::InvalidArgument);
            continue;
        }

        const RigPinDefault identity = RigPinDefault::Of(type);
        for (uint32 item = 0; item < 3; ++item) {
            CHECK(value.numbers.TryAppend(Span<const double>(identity.numbers, width)));
            if (hasName) {
                CHECK(value.names.TryPushBack(scene.Numbered("n", item)));
            }
        }

        CHECK(ReadControlRigValue(value, type, true, out) && out.Count() == 3);
        CHECK(ReadControlRigValue(value, type, false, out).Error() == ErrorCode::InvalidArgument);
        if (type == RigValueType::Name) {
            CHECK(out.Values<Name>()[2] == scene.Text("n2"));
        }

        if (type == RigValueType::Element) {
            CHECK(out.Values<RigElementRef>()[2].key.name == scene.Text("n2"));
        }

        if (type != RigValueType::Name) {
            CHECK(value.numbers.TryPushBack(0.0));
            const bool stillFits = width == 1 && !hasName;
            CHECK(ReadControlRigValue(value, type, true, out).IsOk() == stillFits);
        }

        if (!hasName) {
            CHECK(value.names.TryPushBack(Name()));
            CHECK(!ReadControlRigValue(value, type, true, out));
        }
    }
}

} // namespace control_rig_hierarchy_tests_file
