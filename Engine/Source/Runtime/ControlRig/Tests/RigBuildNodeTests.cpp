#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigBones.h>
#include <Platform/PlatformMath.h>

// 만들기 이벤트에서 요소를 더하고 빼는 노드를 시험한다(Docs/Design/ControlRig 9.9절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_build_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView BuildNodes[] = {
    "Rig.AddBone",        "Rig.AddPivot",    "Rig.AddControl",   "Rig.AddCurve",
    "Rig.AddParent",      "Rig.SetParent",   "Rig.RemoveParent", "Rig.RemoveItem",
    "Rig.RemoveAllItems", "Rig.ImportBones", "Rig.AddSocket",
};

constexpr RigPoseKind Poses[] = {RigPoseKind::Initial, RigPoseKind::Current};
constexpr int32 GlobalSpace = static_cast<int32>(RigSpace::Global);

struct BuildScene : RigNodeProbe {
    explicit BuildScene(StringView key, const RigNodeSettings& settings = {},
                        RigEvent runEvent = RigEvent::Construction) noexcept
        : RigNodeProbe(key, Type::Float, settings, runEvent) {
    }

    // 출력 Item이 가리키는 요소다. 이름과 번호가 맞지 않으면 NoElement다.
    uint32 Added(uint32 pin = 0) noexcept {
        const RigElementRef& item = Output(pin).Get<RigElementRef>();
        return hierarchy.Find(item.key) == item.lastFound ? item.lastFound : NoElement;
    }

    bool IsPlaced(uint32 element, RigSpace space, const Transform3d& expected) const noexcept {
        for (const RigPoseKind pose : Poses) {
            if (!NearTransform(hierarchy.Transform(element, space, pose), expected)) {
                return false;
            }
        }

        return true;
    }

    uint32 root = Bone("root", NoElement, Turned(0.0, 90.0, 0.0, 10.0));
    uint32 hand = Bone("hand", root, At(5.0, 0.0, 0.0));
};

RigAddControlProperties ControlOf(RigControlType type, bool hasMinimum = false,
                                  bool hasMaximum = false) noexcept {
    RigAddControlProperties properties;
    properties.type = type;
    properties.hasMinimum = hasMinimum;
    properties.hasMaximum = hasMaximum;
    return properties;
}

} // namespace

} // namespace rig_build_node_tests_file

namespace rocks::rig_test {

Span<const StringView> BuildNodeTests() noexcept {
    return rig_build_node_tests_file::BuildNodes;
}

} // namespace rocks::rig_test

namespace rig_build_node_tests_file {

TEST(RigBuildNodes_OnlyConstructionBuilds) {
    for (const StringView key : BuildNodes) {
        BuildScene scene(key, {}, RigEvent::Forward);
        const uint32 count = scene.hierarchy.ElementCount();
        const RigExecuteResult result = scene.Run();
        CHECK(result.isComplete && result.failureCount == 1 &&
              result.firstFailure.error == RigNodeError::NotAllowed);
        CHECK(scene.hierarchy.ElementCount() == count);
    }
}

TEST(RigBuildNodes_AddPlacedElements) {
    for (const StringView key : {"Rig.AddBone", "Rig.AddPivot", "Rig.AddSocket"}) {
        const RigElementKind kind = key == "Rig.AddBone"    ? RigElementKind::Bone
                                    : key == "Rig.AddPivot" ? RigElementKind::Pivot
                                                            : RigElementKind::Socket;
        BuildScene scene(key);
        scene.Input(1).Get<Name>() = scene.Text("tip");
        scene.Input(2).Get<Transform3d>() = At(1.0, 2.0, 3.0);
        CHECK(scene.Run().failureCount == 0);
        const uint32 free = scene.Added();
        REQUIRE(free != NoElement);
        CHECK(scene.hierarchy.Kind(free) == kind &&
              scene.hierarchy.FirstParent(free) == NoElement &&
              scene.IsPlaced(free, RigSpace::Local, At(1.0, 2.0, 3.0)));

        // 기본은 부모 기준이고, 이름이 겹치면 번호를 붙인다.
        scene.Aim(0, scene.hand);
        CHECK(scene.Run().failureCount == 0);
        const uint32 child = scene.Added();
        REQUIRE(child != NoElement);
        CHECK(scene.hierarchy.Key(child).name == scene.Text("tip_2") &&
              scene.hierarchy.FirstParent(child) == scene.hand &&
              scene.IsPlaced(child, RigSpace::Local, At(1.0, 2.0, 3.0)));

        scene.Input(3).Get<int32>() = GlobalSpace;
        CHECK(scene.Run().failureCount == 0);
        const uint32 placed = scene.Added();
        REQUIRE(placed != NoElement);
        CHECK(scene.hierarchy.Key(placed).name == scene.Text("tip_3") &&
              scene.hierarchy.FirstParent(placed) == scene.hand &&
              scene.IsPlaced(placed, RigSpace::Global, At(1.0, 2.0, 3.0)));

        // 만들지 못하면 아무것도 더하지 않는다.
        const uint32 count = scene.hierarchy.ElementCount();
        scene.Input(2).Get<Transform3d>().translation.x = NotNumber;
        CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, {kind, scene.Text("tip")}));
        scene.Input(2).Get<Transform3d>() = Transform3d();
        scene.Input(1).Get<Name>() = Name();
        CHECK(scene.Run().firstFailure.error == RigNodeError::InvalidValue);
        scene.Input(1).Get<Name>() = scene.Text("next");
        scene.Input(0).Get<RigElementRef>() = {{RigElementKind::Bone, scene.Text("missing")}};
        CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement,
                        {RigElementKind::Bone, scene.Text("missing")}));
        CHECK(scene.hierarchy.ElementCount() == count &&
              scene.Output(0).Get<RigElementRef>().key.name.IsNone());
    }
}

// 색과 설명은 메타데이터이고, 만들지 못하면 소켓도 없다.
TEST(RigBuildNodes_SocketsKeepColorAndDescription) {
    BuildScene scene("Rig.AddSocket");
    scene.Aim(0, scene.hand);
    scene.Input(1).Get<Name>() = scene.Text("grip");
    CHECK(scene.Run().failureCount == 0);
    const uint32 plain = scene.Added();
    REQUIRE(plain != NoElement);
    RigValueView found;
    CHECK(scene.hierarchy.FindMetadata(plain, scene.Text("Color"), found) &&
          found.Type() == Type::Color && found.Get<LinearColor>() == LinearColor::White());
    // 적지 않은 설명은 달지 않는다.
    CHECK(!scene.hierarchy.HasMetadata(plain, scene.Text("Description")));

    scene.Input(4).Get<LinearColor>() = LinearColor(0.25f, 0.5f, 2.0f, 1.0f);
    scene.Input(5).Get<Name>() = scene.Text("weapon in the right hand");
    CHECK(scene.Run().failureCount == 0);
    const uint32 noted = scene.Added();
    REQUIRE(noted != NoElement);
    CHECK(scene.hierarchy.Key(noted).name == scene.Text("grip_2") &&
          scene.hierarchy.FirstParent(noted) == scene.hand);
    CHECK(scene.hierarchy.FindMetadata(noted, scene.Text("Color"), found) &&
          found.Get<LinearColor>() == LinearColor(0.25f, 0.5f, 2.0f, 1.0f));
    CHECK(scene.hierarchy.FindMetadata(noted, scene.Text("Description"), found) &&
          found.Type() == Type::Name &&
          found.Get<Name>() == scene.Text("weapon in the right hand"));

    const uint32 count = scene.hierarchy.ElementCount();
    scene.Input(4).Get<LinearColor>().g = static_cast<float>(NotNumber);
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite,
                    {RigElementKind::Socket, scene.Text("grip")}));
    CHECK(scene.hierarchy.ElementCount() == count &&
          scene.Output(0).Get<RigElementRef>().key.name.IsNone());
}

// 이미 붙은 번호는 떼고 2부터 빈 번호를 찾는다. 종류가 다르면 겹치지 않는다.
TEST(RigBuildNodes_NamesTakeTheFirstFreeNumber) {
    BuildScene scene("Rig.AddBone");
    const auto add = [&scene](StringView name) noexcept {
        scene.Input(1).Get<Name>() = scene.Text(name);
        CHECK(scene.Run().failureCount == 0);
        return scene.Output(0).Get<RigElementRef>().key.name;
    };
    CHECK(add("finger_5") == scene.Text("finger_5"));
    CHECK(add("finger_5") == scene.Text("finger_2"));
    CHECK(add("finger_5") == scene.Text("finger_3"));
    CHECK(add("finger") == scene.Text("finger"));
    CHECK(add("FINGER") == scene.Text("finger_4"));
    CHECK(add("finger") == scene.Text("finger_6"));
    (void)scene.Pivot("thumb", NoElement, At(0.0, 0.0, 0.0));
    CHECK(add("thumb") == scene.Text("thumb"));
}

TEST(RigBuildNodes_CurvesAndRemoval) {
    BuildScene add("Rig.AddCurve");
    add.Input(0).Get<Name>() = add.Text("smile");
    CHECK(add.Run().failureCount == 0 && add.Added() != NoElement);
    CHECK(add.hierarchy.Kind(add.Added()) == RigElementKind::Curve &&
          !add.hierarchy.HasCurveValue(add.Added()));
    CHECK(add.Run().failureCount == 0 &&
          add.Output(0).Get<RigElementRef>().key.name == add.Text("smile_2"));

    BuildScene remove("Rig.RemoveItem");
    const Transform3d placed = remove.Global(remove.hand);
    remove.Aim(0, remove.root);
    CHECK(remove.Run().failureCount == 0 && remove.Output(0).Get<bool>());
    CHECK(remove.hierarchy.ElementCount() == 1);
    // 자식은 제자리에 남는다.
    const uint32 hand = remove.hierarchy.Find({RigElementKind::Bone, remove.Text("hand")});
    CHECK(hand == 0 && remove.hierarchy.FirstParent(hand) == NoElement &&
          NearTransform(remove.Global(hand), placed));
    CHECK(IsFailure(remove.Run(), RigNodeError::MissingElement,
                    {RigElementKind::Bone, remove.Text("root")}));
    CHECK(!remove.Output(0).Get<bool>());

    BuildScene clear("Rig.RemoveAllItems");
    CHECK(clear.Run().failureCount == 0 && clear.hierarchy.ElementCount() == 0);
    CHECK(clear.Run().failureCount == 0);
}

TEST(RigBuildNodes_ParentsChangeBothPoses) {
    BuildScene add("Rig.AddParent");
    const uint32 sword = add.Pivot("sword", add.root, At(1.0, 0.0, 0.0));
    const Transform3d placed = add.Global(sword);
    add.Aim(0, sword);
    add.Aim(1, add.hand);
    const auto isWeight = [&](double weight) noexcept {
        return add.hierarchy.ParentCount(sword) == 2 &&
               add.hierarchy.ParentWeight(sword, 1, RigPoseKind::Initial).translation == weight &&
               add.hierarchy.ParentWeight(sword, 1, RigPoseKind::Current).translation == weight;
    };
    CHECK(add.Run().failureCount == 0 && isWeight(0.0));
    // 이미 있는 부모면 그대로 둔다. 따르던 부모를 다시 더해도 따르기를 멈추지 않는다.
    add.Input(2).Get<double>() = 1.0;
    CHECK(add.Run().failureCount == 0 && isWeight(0.0));
    for (const RigPoseKind pose : Poses) {
        CHECK(add.hierarchy.SetParentWeight(sword, add.hand, RigParentWeight(1.0),
                                            RigParentChange::KeepGlobal, pose));
    }

    add.Input(2).Get<double>() = 0.0;
    CHECK(add.Run().failureCount == 0 && isWeight(1.0));
    CHECK(add.IsPlaced(sword, RigSpace::Global, placed));
    // 자신은 가중이 0이어도 부모가 되지 못한다.
    add.Aim(1, sword);
    CHECK(IsFailure(add.Run(), RigNodeError::ParentCycle, add.hierarchy.Key(sword)));
    CHECK(isWeight(1.0));
    add.Aim(1, add.hand);
    add.Input(2).Get<double>() = NotNumber;
    CHECK(IsFailure(add.Run(), RigNodeError::NotFinite, add.hierarchy.Key(sword)));
    CHECK(isWeight(1.0));
    // 본은 부모가 하나다.
    add.Aim(0, add.hand);
    CHECK(IsFailure(add.Run(), RigNodeError::WrongElementKind, add.hierarchy.Key(add.hand)));

    for (const bool keepsGlobal : {true, false}) {
        BuildScene set("Rig.SetParent");
        const uint32 free = set.Bone("free", NoElement, At(3.0, 0.0, 0.0));
        set.Aim(0, free);
        set.Aim(1, set.root);
        set.Input(2).Get<bool>() = keepsGlobal;
        CHECK(set.Run().failureCount == 0 && set.hierarchy.FirstParent(free) == set.root &&
              set.hierarchy.FirstParent(free, RigPoseKind::Initial) == set.root);
        CHECK(set.IsPlaced(free, keepsGlobal ? RigSpace::Global : RigSpace::Local,
                           At(3.0, 0.0, 0.0)));

        // 자식을 부모로 하면 순환이다.
        set.Aim(0, set.root);
        set.Aim(1, free);
        CHECK(IsFailure(set.Run(), RigNodeError::ParentCycle, set.hierarchy.Key(set.root)));

        // 빈 이름이면 부모를 모두 뺀다.
        set.Aim(0, free);
        set.Aim(1, NoElement);
        CHECK(set.Run().failureCount == 0 && set.hierarchy.ParentCount(free) == 0);
        set.Input(1).Get<RigElementRef>() = {{RigElementKind::Bone, set.Text("missing")}};
        CHECK(set.Run().firstFailure.error == RigNodeError::MissingElement);
    }

    BuildScene remove("Rig.RemoveParent");
    remove.Aim(0, remove.hand);
    remove.Aim(1, remove.root);
    const Transform3d kept = remove.Global(remove.hand);
    CHECK(remove.Run().failureCount == 0 && remove.hierarchy.ParentCount(remove.hand) == 0 &&
          remove.IsPlaced(remove.hand, RigSpace::Global, kept));
    CHECK(IsFailure(remove.Run(), RigNodeError::InvalidValue, remove.hierarchy.Key(remove.hand)));
}

// 종류마다 값과 제한의 핀이 맞는 수에 들어간다.
TEST(RigBuildNodes_ControlsOfEveryType) {
    for (uint32 number = 0; number <= static_cast<uint32>(RigControlType::Transform); ++number) {
        const auto type = static_cast<RigControlType>(number);
        const bool hasLimits = type != RigControlType::Bool;
        const bool isTransform = type == RigControlType::Transform;
        const uint32 parts = isTransform ? 3 : 1;
        BuildScene scene("Rig.AddControl", ControlOf(type, true, true));
        CHECK(scene.inputs.Size() == 4 + parts * (hasLimits ? 3 : 1) + 4);
        scene.Aim(0, scene.hand);
        scene.Input(1).Get<Name>() = scene.Text("control");

        // 기본값으로 만든 컨트롤은 값이 처음 값이고, 제한이 그 값을 바꾸지 않는다.
        CHECK(scene.Run().failureCount == 0);
        uint32 control = scene.Added();
        REQUIRE(control != NoElement);
        const RigControlSettings* settings = &scene.hierarchy.ControlSettings(control);
        CHECK(settings->type == type && settings->shape.isVisible &&
              settings->shape.color == Color::Red());
        CHECK(NearTransform(scene.Local(control), Transform3d()));
        for (uint32 index = 0; index < RigControlNumberCount(type); ++index) {
            const RigControlLimit& limit = settings->limits[index];
            CHECK(limit.hasMinimum == hasLimits && limit.hasMaximum == hasLimits);
            CHECK(!hasLimits || limit.minimum < limit.maximum);
        }

        // 수마다 다른 값을 넣는다. 값은 1, 2, 3…이고 최소는 −20부터, 최대는 50부터다.
        const auto give = [&](uint32 firstPin, double base) noexcept {
            double next = base;
            for (uint32 part = 0; part < parts; ++part) {
                const RigValueSlot slot = scene.Input(firstPin + part);
                double numbers[10];
                for (double& each : numbers) {
                    each = next;
                    next += 1.0;
                }

                const uint32 used = scene.WriteValue(slot.Type(), numbers, slot.Data());
                next = numbers[0] + used;
            }
        };
        give(4, 1.0);
        if (hasLimits) {
            give(4 + parts, -20.0);
            give(4 + parts * 2, 50.0);
        }

        CHECK(scene.Run().failureCount == 0);
        control = scene.Added();
        REQUIRE(control != NoElement);
        settings = &scene.hierarchy.ControlSettings(control);
        for (const RigPoseKind pose : Poses) {
            const RigControlValue value = scene.hierarchy.ControlValue(control, pose);
            for (uint32 index = 0; index < RigControlNumberCount(type); ++index) {
                CHECK(value.numbers[index] == 1.0 + index);
                CHECK(!hasLimits || (settings->limits[index].minimum == -20.0 + index &&
                                     settings->limits[index].maximum == 50.0 + index));
            }
        }
    }
}

TEST(RigBuildNodes_ControlOffsetShapeAndFailures) {
    RigAddControlProperties properties = ControlOf(RigControlType::Float, false, true);
    properties.role = RigControlRole::Proxy;
    properties.primaryAxis = RigControlAxis::Z;
    BuildScene scene("Rig.AddControl", properties);
    enum Pin : uint32 {
        Parent,
        NamePin,
        Offset,
        OffsetSpace,
        Value,
        Maximum,
        Shape,
        ColorPin,
        ShapeTransform,
        Visible
    };
    scene.Aim(Parent, scene.hand);
    scene.Input(NamePin).Get<Name>() = scene.Text("lid");
    scene.Input(Offset).Get<Transform3d>() = At(0.0, 0.0, 4.0);
    scene.Input(OffsetSpace).Get<int32>() = GlobalSpace;
    scene.Input(Value).Get<double>() = 30.0;
    scene.Input(Maximum).Get<double>() = 20.0;
    scene.Input(Shape).Get<Name>() = scene.Text("Circle");
    scene.Input(ColorPin).Get<LinearColor>() = LinearColor(0.0f, 1.0f, 0.0f, 1.0f);
    scene.Input(ShapeTransform).Get<Transform3d>() = At(1.0, 0.0, 0.0);
    scene.Input(Visible).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0);
    const uint32 lid = scene.Added();
    REQUIRE(lid != NoElement);
    const RigHierarchy& rig = scene.hierarchy;
    for (const RigPoseKind pose : Poses) {
        CHECK(NearTransform(rig.ControlOffset(lid, RigSpace::Global, pose), At(0.0, 0.0, 4.0)));
        CHECK(rig.ControlValue(lid, pose).AsFloat() == 20.0);
        // 값은 기준 축인 Z로 간다.
        CHECK(NearTransform(rig.Transform(lid, RigSpace::Global, pose), At(0.0, 0.0, 24.0)));
    }

    const RigControlSettings& settings = rig.ControlSettings(lid);
    CHECK(settings.role == RigControlRole::Proxy && !settings.limits[0].hasMinimum &&
          settings.shape.name == scene.Text("Circle") && !settings.shape.isVisible &&
          settings.shape.color == LinearColor(0.0f, 1.0f, 0.0f, 1.0f).ToSRGB() &&
          NearTransform(settings.shape.transform, At(1.0, 0.0, 0.0)));

    // 하나라도 유한하지 않으면 만들지 않는다.
    const uint32 count = rig.ElementCount();
    const RigElementKey wanted{RigElementKind::Control, scene.Text("lid")};
    const auto failsWith = [&](uint32 pin, auto value) noexcept {
        auto& slot = scene.Input(pin).Get<decltype(value)>();
        const auto before = slot;
        slot = value;
        CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, wanted));
        CHECK(rig.ElementCount() == count);
        slot = before;
    };
    Transform3d broken;
    broken.scale.y = NotNumber;
    failsWith(Offset, broken);
    failsWith(Value, NotNumber);
    failsWith(Maximum, NotNumber);
    failsWith(ColorPin, LinearColor(0.0f, platform::PlatformMath::QuietNaN<float>(), 0.0f, 1.0f));
    failsWith(ShapeTransform, broken);

    // 채널은 부모가 될 수 없다.
    RigControlSettings channel;
    channel.type = RigControlType::Float;
    channel.role = RigControlRole::Channel;
    CHECK(scene.builder.AddControl(scene.Text("channel"), scene.hand, channel));
    scene.Aim(Parent, rig.ElementCount() - 1);
    CHECK(IsFailure(scene.Run(), RigNodeError::WrongElementKind, rig.Key(rig.ElementCount() - 1)));
}

// 만들다가 메모리가 모자라면 요소가 반만 생기지 않는다.
TEST(RigBuildNodes_FailedAllocationsAddNothing) {
    for (const StringView key :
         {"Rig.AddBone", "Rig.AddSocket", "Rig.AddControl", "Rig.AddCurve"}) {
        SystemAllocator system;
        test::NFailAllocator failing(system);
        BuildScene scene(key);
        // 계층만 실패하는 할당자로 바꾼다.
        RigHierarchy rig(failing);
        RigHierarchyBuilder builder(rig);
        CHECK(builder.AddBone(scene.Text("root"), NoElement, Transform3d()));
        RigProgramRunner runner(scene.allocator);
        REQUIRE(runner.Create(scene.program, rig));
        runner.Variable(scene.inputs[key == "Rig.AddCurve" ? 0 : 1]).Get<Name>() =
            scene.Text("root");
        if (key == "Rig.AddSocket") {
            runner.Variable(scene.inputs[5]).Get<Name>() = scene.Text("hold here");
        }

        const uint32 event = scene.program.FindEvent(RigEvent::Construction);
        bool isComplete = false;
        for (uint64 attempt = 1; attempt < 40 && !isComplete; ++attempt) {
            const uint32 count = rig.ElementCount();
            failing.FailOnAttempt(attempt);
            const RigExecuteResult result = runner.Execute(event, scene.input);
            const bool hasFailed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            isComplete = !hasFailed;
            CHECK(hasFailed ? result.failureCount == 1 &&
                                  result.firstFailure.error == RigNodeError::OutOfMemory &&
                                  rig.ElementCount() == count
                            : result.failureCount == 0 && rig.ElementCount() == count + 1);
        }

        CHECK(isComplete);
    }
}

namespace {

// 본 셋과 소켓 하나, 커브 둘인 메시를 쓰는 Import Bones다.
struct ImportScene : BuildScene {
    ImportScene() noexcept : BuildScene("Rig.ImportBones") {
        const ControlRigBone list[] = {
            {Text("base"), -1, At(1.0, 0.0, 0.0), false},
            {Text("arm"), 0, At(2.0, 0.0, 0.0), false},
            {Text("palm"), 1, At(3.0, 0.0, 0.0), false},
            {Text("grip"), 2, At(4.0, 0.0, 0.0), true},
        };
        const Name curves[] = {Text("blink"), Text("smile")};
        auto made = ControlRigBones::Create(list, curves, allocator);
        REQUIRE(made);
        bones = made.Value();
        input.bones = bones.Get();
    }

    uint32 Find(RigElementKind kind, StringView name) noexcept {
        return hierarchy.Find(RigElementKey{kind, Text(name)});
    }

    SharedPtr<const ControlRigBones> bones;
};

} // namespace

// 없는 것만 메시의 기준 자세로 더한다. 이미 있는 본은 rig의 부모와 자세를 지킨다.
TEST(RigBuildNodes_ImportAddsOnlyWhatIsMissing) {
    ImportScene scene;
    const uint32 pivot = scene.Pivot("arm", NoElement, At(9.0, 0.0, 0.0));
    const uint32 arm = scene.Bone("arm", pivot, At(100.0, 0.0, 0.0));
    CHECK(scene.Run().failureCount == 0);
    const uint32 base = scene.Find(RigElementKind::Bone, "base");
    const uint32 palm = scene.Find(RigElementKind::Bone, "palm");
    const uint32 grip = scene.Find(RigElementKind::Bone, "grip");
    const uint32 blink = scene.Find(RigElementKind::Curve, "blink");
    const uint32 smile = scene.Find(RigElementKind::Curve, "smile");
    CHECK(scene.Gives(0, base, palm, grip, blink, smile));
    CHECK(scene.hierarchy.FirstParent(base) == NoElement);
    CHECK(scene.hierarchy.FirstParent(arm) == pivot && scene.hierarchy.FirstParent(palm) == arm);
    CHECK(scene.hierarchy.FirstParent(grip) == palm);
    CHECK(scene.IsPlaced(arm, RigSpace::Local, At(100.0, 0.0, 0.0)));
    CHECK(scene.IsPlaced(base, RigSpace::Local, At(1.0, 0.0, 0.0)));
    CHECK(scene.IsPlaced(grip, RigSpace::Global, At(116.0, 0.0, 0.0)));
    CHECK(!scene.hierarchy.HasCurveValue(blink));
    // 두 번째는 더할 것이 없다.
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0));
    CHECK(scene.hierarchy.ElementCount() == 9);
}

TEST(RigBuildNodes_ImportWithoutCurvesOrAMesh) {
    ImportScene scene;
    scene.Input(0).Get<bool>() = false;
    scene.input.bones = nullptr;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0) && scene.hierarchy.ElementCount() == 2);
    scene.input.bones = scene.bones.Get();
    CHECK(scene.Run().failureCount == 0 && scene.hierarchy.ElementCount() == 6);
    CHECK(scene.Find(RigElementKind::Curve, "blink") == NoElement);
    // 메시 없이 돌면 앞의 출력을 남기지 않는다.
    scene.input.bones = nullptr;
    CHECK(scene.Run().failureCount == 0 && scene.Gives(0));
}

// 어디서 실패하든 오류가 하나 나고, 더한 본은 부모가 맞다. 다시 부르면 나머지를 더한다.
TEST(RigBuildNodes_ImportSurvivesFailedAllocations) {
    ImportScene scene;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        RigHierarchy rig(failing);
        RigProgramRunner runner(failing);
        REQUIRE(runner.Create(scene.program, rig));
        runner.Variable(scene.inputs[0]).Get<bool>() = true;
        const uint32 event = scene.program.FindEvent(RigEvent::Construction);
        failing.FailOnAttempt(attempt);
        const RigExecuteResult result = runner.Execute(event, scene.input);
        const bool hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hasFailed) {
            CHECK(result.failureCount == 0 && rig.ElementCount() == 6);
            break;
        }

        ++failures;
        CHECK(result.failureCount == 1 && result.firstFailure.error == RigNodeError::OutOfMemory);
        CHECK(runner.Execute(event, scene.input).failureCount == 0 && rig.ElementCount() == 6);
        const uint32 grip = rig.Find(RigElementKey{RigElementKind::Bone, scene.Text("grip")});
        CHECK(NearTransform(rig.Transform(grip, RigSpace::Global), At(10.0, 0.0, 0.0)));
    }

    CHECK(failures > 4);
}

} // namespace rig_build_node_tests_file
