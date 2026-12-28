#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigFullBodyIkProperties.generated.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/FullBodyIkBone.generated.h>
#include <IkRig/FullBodyIkGoal.generated.h>
#include <IkRig/FullBodyIkLimit.generated.h>
#include <IkRig/FullBodyIkRootPrePull.generated.h>

// 몸 전체를 여러 목표로 끄는 노드를 시험한다(Docs/Design/ControlRig 13.8절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_full_body_node_tests_file {

namespace {

constexpr StringView FullBodyNodes[] = {"Rig.FullBodyIK"};

enum BodyPin : uint32 {
    Root,
    Items,
    Targets,
    PositionWeights,
    RotationWeights,
    Weight,
    MoveChildren
};

struct NodeText {
    StringView name;
    void (*write)(nodegraph::NodePropertyWriter& writer) noexcept;
};

// field의 struct 배열에 items를 적는다. 원소마다 nameField에 이름을 적고 나머지는 write가 적는다.
template <typename T>
void WriteEntries(nodegraph::NodePropertyWriter& writer, StringView field, StringView nameField,
                  Span<const NodeText> items) noexcept {
    static SystemAllocator allocator;
    Array<Array<uint8>> records(allocator);
    for (const NodeText& item : items) {
        nodegraph::NodePropertyWriter entry(allocator, GeneratedType<T>::Schema());
        CHECK(entry.WriteText(nameField, item.name));
        item.write(entry);
        auto bytes = entry.Finish();
        REQUIRE(bytes);
        CHECK(records.TryPushBack(Move(bytes.Value())));
    }

    CHECK(writer.WriteRecordArray(field, GeneratedType<T>::Schema(), records.View()));
}

// 골반에서 팔과 다리가 둘씩 갈라진 몸이다. 너비 우선으로 더해 요소의 차례가 깊이 우선이 아니다.
// 왼팔의 위와 아래 사이에는 비틀림 본이, 손 아래에는 손가락이 있다.
struct BodyScene : RigNodeProbe {
    explicit BodyScene(const RigNodeSettings& settings = {}) noexcept
        : RigNodeProbe("Rig.FullBodyIK", RigValueType::Float, settings) {
        world = Bone("world", NoElement, Turned(0.0, 25.0, 0.0, 7.0));
        pelvis = Bone("pelvis", world, At(0.0, 0.0, 95.0));
        const uint32 rightThigh = Bone("thighR", pelvis, At(0.0, -9.0, -5.0));
        const uint32 spine = Bone("spine", pelvis, At(-2.0, 0.0, 20.0));
        const uint32 leftThigh = Bone("thighL", pelvis, At(0.0, 9.0, -5.0));
        const uint32 rightCalf = Bone("calfR", rightThigh, At(5.0, -1.0, -41.0));
        const uint32 leftCalf = Bone("calfL", leftThigh, At(5.0, 1.0, -41.0));
        const uint32 chest = Bone("chest", spine, At(1.0, 0.0, 30.0));
        rightFoot = Bone("footR", rightCalf, At(-8.0, 0.0, -40.0));
        leftFoot = Bone("footL", leftCalf, At(-8.0, 0.0, -40.0));
        const uint32 rightUpper = Bone("upperR", chest, At(-1.0, -18.0, 2.0));
        upper = Bone("upperL", chest, At(-1.0, 18.0, 2.0));
        const uint32 rightLower = Bone("lowerR", rightUpper, At(-4.0, -12.0, -26.0));
        twist = Bone("twistL", upper, At(-2.0, 6.0, -13.0));
        lower = Bone("lowerL", twist, At(-2.0, 6.0, -13.0));
        rightHand = Bone("handR", rightLower, At(10.0, -8.0, -23.0));
        leftHand = Bone("handL", lower, At(10.0, 8.0, -23.0));
        finger = Bone("fingerL", leftHand, At(4.0, 2.0, -9.0));
        for (uint32 bone = 0; bone < hierarchy.ElementCount(); ++bone) {
            offsets[bone] = Local(bone).translation;
        }

        Aim(Root, pelvis);
    }

    // 목표를 놓는다. 값은 지금 자리에서 move만큼 옮긴 것이다.
    template <typename... Elements>
    void Pull(const Vec3d& move, Elements... elements) noexcept {
        const uint32 list[] = {elements...};
        AimAll(Items, elements...);
        const RigValueSlot targets = Input(Targets);
        CHECK(targets.Resize(sizeof...(elements)));
        for (uint32 index = 0; index < sizeof...(elements); ++index) {
            Goal(index) = Global(list[index]);
            Goal(index).translation += move;
        }
    }

    Transform3d& Goal(uint32 index) noexcept {
        return Input(Targets).Values<Transform3d>()[index];
    }

    void Weigh(BodyPin pin, double first, double second) noexcept {
        const RigValueSlot weights = Input(pin);
        CHECK(weights.Resize(2));
        weights.Values<double>()[0] = first;
        weights.Values<double>()[1] = second;
    }

    Vec3d Place(uint32 element) noexcept {
        return Global(element).translation;
    }

    // 본마다 부모에서 본 자리가 처음과 얼마나 다른지다. 골반은 옮겨 갈 수 있으므로 뺀다.
    double WidestGap() noexcept {
        double widest = 0.0;
        for (uint32 bone = pelvis + 1; bone < hierarchy.ElementCount(); ++bone) {
            widest = math::Max(widest, GapOf(Local(bone).translation, offsets[bone]));
        }

        return widest;
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    uint32 world = 0;
    uint32 pelvis = 0;
    uint32 upper = 0;
    uint32 twist = 0;
    uint32 lower = 0;
    uint32 leftHand = 0;
    uint32 rightHand = 0;
    uint32 leftFoot = 0;
    uint32 rightFoot = 0;
    uint32 finger = 0;
    Vec3d offsets[18];
};

// 골반이 자유로우면 몸이 통째로 따라가 팔이 거의 굽지 않는다. 굽는지를 볼 때 붙든다.
void PinRoot(nodegraph::NodePropertyWriter& writer) noexcept {
    CHECK(writer.WriteEnum("rootBehavior", FullBodyIkRootBehavior::PinToInput));
}

RigNodeSettings Iterations(int32 count) noexcept {
    return RigNodeSettings::With<RigFullBodyIkProperties>(
        [count](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteInteger("iterations", count));
        });
}

} // namespace

} // namespace rig_full_body_node_tests_file

namespace rocks::rig_test {

Span<const StringView> FullBodyNodeTests() noexcept {
    return rig_full_body_node_tests_file::FullBodyNodes;
}

} // namespace rocks::rig_test

namespace rig_full_body_node_tests_file {

// 발을 바닥에 둔 채 두 손을 뻗으면 골반이 따라가고, 본은 벌어지지 않는다.
TEST(RigFullBodyNodes_ReachWithEveryLimb) {
    BodyScene scene(Iterations(300));
    const Transform3d world = scene.Global(scene.world);
    const Vec3d pelvis = scene.Place(scene.pelvis);
    scene.Pull(Vec3d(), scene.leftHand, scene.rightFoot, scene.leftFoot, scene.rightHand);
    scene.Goal(0).translation += Vec3d(20.0, 5.0, -10.0);
    scene.Goal(0).rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.6) * scene.Goal(0).rotation;
    scene.Goal(3).translation += Vec3d(20.0, 0.0, -15.0);
    scene.MustRun();
    const uint32 ends[] = {scene.leftHand, scene.rightFoot, scene.leftFoot, scene.rightHand};
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(Distance(scene.Place(ends[index]), scene.Goal(index).translation) <= 0.05);
        CHECK(GapOf(scene.Global(ends[index]).rotation, scene.Goal(index).rotation) < 1.0e-6);
    }

    CHECK(Distance(scene.Place(scene.pelvis), pelvis) > 2.0);
    CHECK(GapOf(scene.Global(scene.world), world) < 1.0e-12);
    // 풀지 않은 손가락은 손에 붙어 간다.
    CHECK(GapOf(scene.Local(scene.finger).translation, scene.offsets[scene.finger]) < 1.0e-9);
    CHECK(scene.WidestGap() <= 1.0e-3);
}

// 같은 자세에서 다시 풀면 움직이지 않는다.
TEST(RigFullBodyNodes_StayWhereTheyReached) {
    BodyScene scene;
    scene.Pull(Vec3d(20.0, 0.0, 10.0), scene.leftHand);
    scene.MustRun();
    scene.Goal(0) = scene.Global(scene.leftHand);
    const Vec3d elbow = scene.Place(scene.lower);
    scene.MustRun();
    CHECK(scene.Place(scene.lower) == elbow);
}

TEST(RigFullBodyNodes_ExcludedBonesFollowTheirParent) {
    BodyScene scene(RigNodeSettings::With<RigFullBodyIkProperties>(
        [](nodegraph::NodePropertyWriter& writer) noexcept {
            constexpr StringView Names[] = {"twistL"};
            CHECK(writer.WriteTextArray("excludedBones", Names));
            PinRoot(writer);
        }));
    const Quatd before = scene.Local(scene.twist).rotation;
    const Quatd elbow = scene.Local(scene.lower).rotation;
    scene.Pull(Vec3d(25.0, -10.0, 15.0), scene.leftHand);
    scene.MustRun();
    CHECK(GapOf(scene.Local(scene.twist).rotation, before) < 1.0e-9);
    CHECK(GapOf(scene.Local(scene.twist).translation, scene.offsets[scene.twist]) < 1.0e-9);
    CHECK(AngularDistance(scene.Local(scene.lower).rotation, elbow) > 0.05);
    CHECK(Distance(scene.Place(scene.leftHand), scene.Goal(0).translation) <= 2.0);

    // 빼지 않으면 스스로 굽는다.
    BodyScene plain(RigNodeSettings::With<RigFullBodyIkProperties>(&PinRoot));
    plain.Pull(Vec3d(25.0, -10.0, 15.0), plain.leftHand);
    plain.MustRun();
    CHECK(AngularDistance(plain.Local(plain.twist).rotation, before) > 0.01);
}

// 본의 사이에 본이 아닌 요소가 있으면 앞 본에 붙어 간다.
TEST(RigFullBodyNodes_PassOverPivots) {
    BodyScene scene;
    const uint32 pivot = scene.Pivot("socket", scene.lower, At(5.0, 0.0, -10.0));
    const uint32 tool = scene.Bone("tool", pivot, At(0.0, 3.0, -15.0));
    const Transform3d before = scene.Local(pivot);
    scene.Pull(Vec3d(15.0, 0.0, 12.0), tool);
    scene.MustRun();
    CHECK(GapOf(scene.Local(pivot), before) < 1.0e-9);
    CHECK(Distance(scene.Place(tool), scene.Goal(0).translation) <= 2.0);
}

// 정도가 0인 목표는 지금 자리와 회전을 지키게 한다.
TEST(RigFullBodyNodes_WeighEachTarget) {
    BodyScene scene(Iterations(60));
    const Transform3d foot = scene.Global(scene.leftFoot);
    scene.Pull(Vec3d(15.0, 0.0, 10.0), scene.leftFoot, scene.leftHand);
    for (uint32 index = 0; index < 2; ++index) {
        scene.Goal(index).rotation =
            Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.8) * scene.Goal(index).rotation;
    }

    const Quatd hand = scene.Global(scene.leftHand).rotation;
    scene.Weigh(PositionWeights, 0.0, 1.0);
    scene.Weigh(RotationWeights, 1.0, 0.5);
    scene.MustRun();
    CHECK(Distance(scene.Place(scene.leftFoot), foot.translation) <= 1.0);
    CHECK(GapOf(scene.Global(scene.leftFoot).rotation, scene.Goal(0).rotation) < 1.0e-6);
    CHECK(Distance(scene.Place(scene.leftHand), scene.Goal(1).translation) <= 1.0);
    CHECK(math::Abs(AngularDistance(scene.Global(scene.leftHand).rotation, hand) - 0.4) < 1.0e-6);
}

// 목표와 본의 설정은 이름이 같은 본에 걸린다.
TEST(RigFullBodyNodes_ReadTheSettings) {
    const auto fill = [](nodegraph::NodePropertyWriter& writer) noexcept {
        const NodeText goals[] = {{"handR", [](nodegraph::NodePropertyWriter& goal) noexcept {
                                       CHECK(goal.WriteFloat("strengthAlpha", 0.0f));
                                       CHECK(goal.WriteFloat("pinRotation", 0.0f));
                                   }}};
        WriteEntries<FullBodyIkGoal>(writer, "goals", "goal", goals);
        const NodeText bones[] = {
            {"lowerL", [](nodegraph::NodePropertyWriter& bone) noexcept {
                 static SystemAllocator allocator;
                 nodegraph::NodePropertyWriter limit(allocator,
                                                     GeneratedType<FullBodyIkLimit>::Schema());
                 CHECK(limit.WriteEnum("mode", FullBodyIkLimitMode::Locked));
                 const auto bytes = limit.Finish();
                 for (const StringView axis :
                      {StringView("limitX"), StringView("limitY"), StringView("limitZ")}) {
                     CHECK(bone.WriteRecord(axis, GeneratedType<FullBodyIkLimit>::Schema(),
                                            bytes.Value().View()));
                 }
             }}};
        WriteEntries<FullBodyIkBone>(writer, "bones", "bone", bones);
        PinRoot(writer);
    };
    BodyScene scene(RigNodeSettings::With<RigFullBodyIkProperties>(fill));
    const Quatd elbow = scene.Local(scene.lower).rotation;
    const Vec3d right = scene.Place(scene.rightHand);
    const Transform3d pelvis = scene.Global(scene.pelvis);
    scene.Pull(Vec3d(15.0, 0.0, 10.0), scene.leftHand, scene.rightHand);
    scene.MustRun();
    // 잠근 팔꿈치는 돌지 않고, 힘이 없는 오른손은 목표로 가지 않고, 붙든 골반은 그대로다.
    CHECK(AngularDistance(scene.Local(scene.lower).rotation, elbow) < 0.02);
    CHECK(Distance(scene.Place(scene.rightHand), scene.Goal(1).translation) > 9.0);
    CHECK(Distance(scene.Place(scene.rightHand), right) < 15.0);
    CHECK(GapOf(scene.Global(scene.pelvis), pelvis) < 1.0e-9);

    BodyScene plain(RigNodeSettings::With<RigFullBodyIkProperties>(&PinRoot));
    plain.Pull(Vec3d(15.0, 0.0, 10.0), plain.leftHand, plain.rightHand);
    plain.MustRun();
    CHECK(AngularDistance(plain.Local(plain.lower).rotation, elbow) > 0.05);
    CHECK(Distance(plain.Place(plain.rightHand), plain.Goal(1).translation) < 3.0);
}

// 이 계층에 없는 이름은 그 칸만 빼고 나머지는 푼다. 뿌리는 뺄 수 없다.
TEST(RigFullBodyNodes_SkipSettingsOfMissingBones) {
    using Writer = nodegraph::NodePropertyWriter;
    struct BadSetting {
        void (*write)(Writer& writer) noexcept;
        RigNodeError error;
    };
    static constexpr auto Nothing = [](Writer&) noexcept {};
    const BadSetting cases[] = {
        {[](Writer& writer) noexcept {
             const NodeText entries[] = {{"tail", Nothing}};
             WriteEntries<FullBodyIkGoal>(writer, "goals", "goal", entries);
         },
         RigNodeError::MissingElement},
        {[](Writer& writer) noexcept {
             const NodeText entries[] = {{"tail", Nothing}};
             WriteEntries<FullBodyIkBone>(writer, "bones", "bone", entries);
         },
         RigNodeError::MissingElement},
        {[](Writer& writer) noexcept {
             constexpr StringView Names[] = {"tail"};
             CHECK(writer.WriteTextArray("excludedBones", Names));
         },
         RigNodeError::MissingElement},
        {[](Writer& writer) noexcept {
             constexpr StringView Names[] = {"pelvis"};
             CHECK(writer.WriteTextArray("excludedBones", Names));
         },
         Invalid},
    };
    for (const BadSetting& bad : cases) {
        BodyScene scene(RigNodeSettings::With<RigFullBodyIkProperties>(bad.write));
        scene.Pull(Vec3d(20.0, 0.0, 10.0), scene.leftHand);
        const RigExecuteResult result = scene.Run();
        CHECK(result.isComplete && result.failureCount == 1);
        CHECK(result.firstFailure.error == bad.error);
        CHECK(Distance(scene.Place(scene.leftHand), scene.Goal(0).translation) <= 2.0);
    }
}

// 같은 본이 둘이면 뒤의 목표를 쓴다. Root도 목표가 된다.
TEST(RigFullBodyNodes_UseTheLastOfTwoTargets) {
    BodyScene scene;
    scene.Pull(Vec3d(), scene.leftHand, scene.pelvis, scene.leftHand);
    scene.Goal(0).translation += Vec3d(-50.0, 0.0, 0.0);
    scene.Goal(1).translation += Vec3d(0.0, 0.0, -10.0);
    scene.Goal(2).translation += Vec3d(10.0, 0.0, 5.0);
    scene.MustRun();
    CHECK(Distance(scene.Place(scene.leftHand), scene.Goal(2).translation) <= 2.0);
    CHECK(Distance(scene.Place(scene.pelvis), scene.Goal(1).translation) <= 2.0);
}

// 가중이 1보다 작아도 본의 길이를 지킨다.
TEST(RigFullBodyNodes_BlendKeepsTheLengths) {
    for (const double weight : {1.0e-6, 0.5}) {
        BodyScene scene(Iterations(100));
        const Vec3d hand = scene.Place(scene.leftHand);
        scene.Pull(Vec3d(30.0, 0.0, 30.0), scene.leftHand);
        scene.Input(Weight).Get<double>() = weight;
        scene.MustRun();
        const double moved = Distance(scene.Place(scene.leftHand), hand);
        CHECK(weight < 0.1 ? moved < 1.0e-3 : moved > 10.0 && moved < 35.0);
        CHECK(scene.WidestGap() <= 1.0e-3);
    }
}

// Move Children을 끄면 풀지 않은 본은 제자리에 남는다.
TEST(RigFullBodyNodes_CanLeaveTheChildrenBehind) {
    BodyScene scene;
    const Transform3d finger = scene.Global(scene.finger);
    scene.Pull(Vec3d(20.0, 0.0, 10.0), scene.leftHand);
    scene.Input(MoveChildren).Get<bool>() = false;
    scene.MustRun();
    CHECK(GapOf(scene.Global(scene.finger), finger) < 1.0e-9);
    CHECK(Distance(scene.Place(scene.leftHand), scene.Goal(0).translation) <= 2.0);
}

// 틀린 목표는 알리고 그것만 뺀다.
TEST(RigFullBodyNodes_SkipBadTargets) {
    struct BadTarget {
        uint32 (*element)(BodyScene&) noexcept;
        void (*spoil)(BodyScene&) noexcept;
        RigNodeError error;
    };
    const auto keep = [](BodyScene&) noexcept {};
    const auto foot = [](BodyScene& scene) noexcept { return scene.leftFoot; };
    const BadTarget cases[] = {
        {[](BodyScene&) noexcept { return uint32{NoElement}; }, keep, RigNodeError::MissingElement},
        {[](BodyScene& scene) noexcept { return scene.world; }, keep, Invalid},
        {[](BodyScene& scene) noexcept {
             return scene.Pivot("marker", scene.pelvis, At(1.0, 0.0, 0.0));
         },
         keep, RigNodeError::WrongElementKind},
        {foot, [](BodyScene& scene) noexcept { scene.Goal(0).translation.x = NotNumber; },
         NotFinite},
        {foot,
         [](BodyScene& scene) noexcept { scene.Goal(0).rotation = Quatd(0.0, 0.0, 0.0, 0.0); },
         NotFinite},
        {foot, [](BodyScene& scene) noexcept { scene.Weigh(PositionWeights, NotNumber, 1.0); },
         NotFinite},
        {foot, [](BodyScene& scene) noexcept { scene.Weigh(RotationWeights, NotNumber, 1.0); },
         NotFinite},
    };
    for (const BadTarget& bad : cases) {
        BodyScene scene;
        const uint32 element = bad.element(scene);
        scene.Pull(Vec3d(15.0, 0.0, 10.0), scene.rightFoot, scene.leftHand);
        scene.Input(Items).Values<RigElementRef>()[0] = scene.RefTo(element);
        bad.spoil(scene);
        const RigExecuteResult result = scene.Run();
        CHECK(result.isComplete && result.failureCount == 1);
        CHECK(result.firstFailure.error == bad.error);
        CHECK(Distance(scene.Place(scene.leftHand), scene.Goal(1).translation) <= 2.0);
    }
}

TEST(RigFullBodyNodes_RejectBadInput) {
    struct BadBody {
        void (*spoil)(BodyScene&) noexcept;
        RigNodeError error;
    };
    const BadBody cases[] = {
        {[](BodyScene& scene) noexcept { CHECK(scene.Input(Targets).Resize(0)); }, Invalid},
        {[](BodyScene& scene) noexcept { CHECK(scene.Input(PositionWeights).Resize(2)); }, Invalid},
        {[](BodyScene& scene) noexcept { CHECK(scene.Input(RotationWeights).Resize(3)); }, Invalid},
        {[](BodyScene& scene) noexcept { scene.Aim(Root, NoElement); },
         RigNodeError::MissingElement},
        {[](BodyScene& scene) noexcept {
             scene.Aim(Root, scene.Pivot("marker", scene.world, At(1.0, 0.0, 0.0)));
         },
         RigNodeError::WrongElementKind},
        {[](BodyScene& scene) noexcept { scene.Input(Weight).Get<double>() = NotNumber; },
         NotFinite},
    };
    for (const BadBody& bad : cases) {
        BodyScene scene;
        scene.Pull(Vec3d(20.0, 0.0, 10.0), scene.leftHand);
        bad.spoil(scene);
        const Vec3d before = scene.Place(scene.leftHand);
        const RigExecuteResult result = scene.Run();
        CHECK(result.isComplete && result.failureCount == 1);
        CHECK(result.firstFailure.error == bad.error);
        CHECK(scene.Place(scene.leftHand) == before);
    }

    // 목표가 하나도 없으면 할 일이 없다.
    BodyScene scene;
    scene.MustRun();
}

// 숫자가 아니거나 모르는 값이 든 설정은 rig를 연결할 때 거절한다.
TEST(RigFullBodyNodes_RefuseBadSettings) {
    SystemAllocator allocator;
    const auto link = [](const RigNodeSettings& settings) noexcept {
        RigScene scene;
        RigTestTables tables(scene.allocator);
        (void)tables.Node("Rig.FullBodyIK", RigValueType::Float, settings.View());
        tables.Event(RigEvent::Forward);
        (void)tables.Emit(RigOpcode::End);
        RigProgram program(scene.allocator);
        return program.Link(tables.View(), EngineRigNodes(), scene.names).Error();
    };
    const auto refusesNotFinite = [&](const RigNodeSettings& settings) noexcept {
        return link(ReplaceMarker(settings, 0.5f, allocator)) == ErrorCode::None &&
               link(ReplaceMarker(settings, static_cast<float>(NotNumber), allocator)) !=
                   ErrorCode::None;
    };
    for (const StringView field : {StringView("massMultiplier"), StringView("pullChainAlpha"),
                                   StringView("maxAngle"), StringView("overRelaxation")}) {
        CHECK(refusesNotFinite(RigNodeSettings::With<RigFullBodyIkProperties>(
            [field](nodegraph::NodePropertyWriter& writer) noexcept {
                CHECK(writer.WriteFloat(field, Marker));
            })));
    }

    // struct와 배열의 안쪽도 본다.
    CHECK(refusesNotFinite(RigNodeSettings::With<RigFullBodyIkProperties>(
        [&allocator](nodegraph::NodePropertyWriter& writer) noexcept {
            nodegraph::NodePropertyWriter pull(allocator,
                                               GeneratedType<FullBodyIkRootPrePull>::Schema());
            CHECK(pull.WriteFloat("rotationAlpha", Marker));
            const auto bytes = pull.Finish();
            CHECK(writer.WriteRecord("rootPrePull", GeneratedType<FullBodyIkRootPrePull>::Schema(),
                                     bytes.Value().View()));
        })));
    CHECK(refusesNotFinite(RigNodeSettings::With<RigFullBodyIkProperties>(
        [](nodegraph::NodePropertyWriter& writer) noexcept {
            const NodeText goals[] = {{"hand", [](nodegraph::NodePropertyWriter& goal) noexcept {
                                           CHECK(goal.WriteFloat("strengthAlpha", Marker));
                                       }}};
            WriteEntries<FullBodyIkGoal>(writer, "goals", "goal", goals);
        })));

    const auto behavior = [&](uint32 value) noexcept {
        return link(RigNodeSettings::With<RigFullBodyIkProperties>(
            [value](nodegraph::NodePropertyWriter& writer) noexcept {
                CHECK(writer.WriteEnum("rootBehavior", static_cast<FullBodyIkRootBehavior>(value)));
            }));
    };
    CHECK(behavior(2) == ErrorCode::None);
    CHECK(behavior(3) != ErrorCode::None);
}

} // namespace rig_full_body_node_tests_file
