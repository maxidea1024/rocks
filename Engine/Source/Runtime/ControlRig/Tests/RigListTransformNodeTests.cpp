#include "RigTailScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigEaseType.h>
#include <ControlRig/RigModifyTransformsProperties.generated.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

// 여러 요소를 한꺼번에 돌리고 고치는 노드를 시험한다(Docs/Design/ControlRig 14.1절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_list_transform_node_tests_file {

namespace {

constexpr StringView ListNodes[] = {"Rig.DistributeRotation", "Rig.ModifyTransforms"};
constexpr StringView DistributeKey = "Rig.DistributeRotation";
constexpr StringView ModifyKey = "Rig.ModifyTransforms";

enum DistributePin : uint32 {
    DistributeItems,
    Rotations,
    Ratios,
    Ease,
    Weight,
    MoveChildren
};
enum ModifyPin : uint32 {
    ModifyItems,
    Values,
    ModifyWeight,
    ModifyMoveChildren
};

constexpr double Degree = Pi / 180.0;

Quatd Yaw(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::Up(), degrees * Degree);
}

// 다섯 본의 local 회전에 처음부터 무엇이 들어 있어도 뒤에 곱한 만큼만 견준다.
struct CurlScene : TailScene {
    CurlScene() noexcept : TailScene(DistributeKey, Locals()) {
    }

    static Span<const Transform3d> Locals() noexcept {
        static const Transform3d locals[] = {
            Turned(5.0, 10.0, 15.0, 3.0), Turned(20.0, 0.0, 30.0, 10.0),
            Turned(-15.0, 25.0, 0.0, 10.0), Turned(0.0, -40.0, 5.0, 10.0),
            Turned(30.0, 0.0, 0.0, 10.0)};
        return locals;
    }

    // 회전마다 yaw 각이다.
    void Turn(Span<const double> degrees, Span<const double> ratios = {}) noexcept {
        const RigValueSlot rotations = Input(Rotations);
        const RigValueSlot places = Input(Ratios);
        CHECK(rotations.Resize(static_cast<uint32>(degrees.Size())));
        CHECK(places.Resize(static_cast<uint32>(ratios.Size())));
        for (usize index = 0; index < degrees.Size(); ++index) {
            rotations.Values<Quatd>()[index] = Yaw(degrees[index]);
        }

        for (usize index = 0; index < ratios.Size(); ++index) {
            places.Values<double>()[index] = ratios[index];
        }
    }

    // 본마다 local 회전이 처음에서 이만큼 돌았고 자리와 크기는 그대로인지다.
    bool HasTurned(Span<const double> degrees) noexcept {
        bool isRight = degrees.Size() == count;
        for (uint32 link = 0; link < count; ++link) {
            const Transform3d now = Local(links[link]);
            const Transform3d& first = Locals()[link];
            isRight = isRight &&
                      GapOf(now.rotation, first.rotation * Yaw(degrees[link])) < 1.0e-9 &&
                      GapOf(now.translation, first.translation) < 1.0e-9 &&
                      GapOf(now.scale, first.scale) < 1.0e-9;
        }

        return isRight;
    }
};

RigNodeSettings ModeSettings(RigModifyMode mode) noexcept {
    return RigNodeSettings::With<RigModifyTransformsProperties>(
        [mode](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteEnum("mode", mode));
        });
}

constexpr RigModifyMode Modes[] = {RigModifyMode::OverrideLocal, RigModifyMode::OverrideGlobal,
                                   RigModifyMode::AdditiveLocal, RigModifyMode::AdditiveGlobal};

} // namespace

} // namespace rig_list_transform_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ListTransformNodeTests() noexcept {
    return rig_list_transform_node_tests_file::ListNodes;
}

} // namespace rocks::rig_test

namespace rig_list_transform_node_tests_file {

// 비율을 적지 않으면 회전을 고르게 놓고 사이를 섞는다. 회전은 요소의 local 뒤에 곱한다.
TEST(RigDistributeRotation_SpreadsEvenly) {
    struct Spread {
        Span<const double> given;
        double expected[5];
    };
    constexpr double Two[] = {0.0, 80.0};
    constexpr double Three[] = {-20.0, 40.0, 0.0};
    constexpr double One[] = {35.0};
    const Spread cases[] = {
        {Two, {0.0, 20.0, 40.0, 60.0, 80.0}},
        {Three, {-20.0, 10.0, 40.0, 20.0, 0.0}},
        {One, {35.0, 35.0, 35.0, 35.0, 35.0}},
        {{}, {0.0, 0.0, 0.0, 0.0, 0.0}},
    };
    for (const Spread& each : cases) {
        CurlScene scene;
        scene.Turn(each.given);
        scene.MustRun();
        CHECK(scene.HasTurned(each.expected));
    }
}

// 비율은 섞여 있어도 되고, 0에서 1로 자르며, 같으면 뒤의 것을 쓴다. 양끝의 밖은 끝의 것이다.
TEST(RigDistributeRotation_FollowsTheRatios) {
    CurlScene scene;
    constexpr double Turns[] = {50.0, 99.0, 10.0};
    constexpr double Places[] = {0.75, 0.25, 0.25};
    scene.Turn(Turns, Places);
    scene.MustRun();
    CHECK(scene.HasTurned(Span<const double>({10.0, 10.0, 30.0, 50.0, 50.0})));

    CurlScene outside;
    constexpr double Far[] = {40.0, 70.0, 0.0};
    constexpr double FarPlaces[] = {3.0, 1.0, -2.0};
    outside.Turn(Far, FarPlaces);
    outside.MustRun();
    CHECK(outside.HasTurned(Span<const double>({0.0, 17.5, 35.0, 52.5, 70.0})));
}

TEST(RigDistributeRotation_EasesAndBlends) {
    constexpr double Turns[] = {0.0, 80.0};
    CurlScene eased;
    eased.Turn(Turns);
    eased.Input(Ease).Get<int32>() = static_cast<int32>(RigEaseType::QuadraticIn);
    eased.MustRun();
    CHECK(eased.HasTurned(Span<const double>({0.0, 5.0, 20.0, 45.0, 80.0})));

    CurlScene half;
    half.Turn(Turns);
    half.Input(Weight).Get<double>() = 0.5;
    half.MustRun();
    CHECK(half.HasTurned(Span<const double>({0.0, 10.0, 20.0, 30.0, 40.0})));
}

// 없는 요소는 그것만 빼고 나머지의 비율은 그대로다. 같은 요소가 둘이면 뒤의 것이다. 목록의 차례가
// 거꾸로여도, 자식을 두고 가도 local은 같다.
TEST(RigDistributeRotation_HandlesAnyList) {
    constexpr double Turns[] = {0.0, 80.0};
    CurlScene missing;
    missing.Turn(Turns);
    missing.Input(DistributeItems).Values<RigElementRef>()[2] = RigElementRef();
    const RigExecuteResult result = missing.Run();
    CHECK(result.failureCount == 1);
    CHECK(result.firstFailure.error == RigNodeError::MissingElement);
    CHECK(missing.HasTurned(Span<const double>({0.0, 20.0, 0.0, 60.0, 80.0})));

    CurlScene twice;
    twice.Turn(Turns);
    twice.Input(DistributeItems).Values<RigElementRef>()[4] = twice.RefTo(twice.links[1]);
    twice.MustRun();
    CHECK(twice.HasTurned(Span<const double>({0.0, 80.0, 40.0, 60.0, 0.0})));

    CurlScene backward;
    backward.Turn(Turns);
    backward.AimAll(DistributeItems, backward.links[4], backward.links[3], backward.links[2],
                    backward.links[1], backward.links[0]);
    backward.Input(MoveChildren).Get<bool>() = false;
    backward.MustRun();
    for (uint32 link = 0; link < 5; ++link) {
        CHECK(GapOf(backward.Local(backward.links[link]).rotation,
                    CurlScene::Locals()[link].rotation * Yaw(80.0 - 20.0 * link)) < 1.0e-9);
    }
}

TEST(RigDistributeRotation_RejectsBadInput) {
    struct BadSpread {
        void (*spoil)(CurlScene&) noexcept;
        RigNodeError error;
    };
    const BadSpread cases[] = {
        {[](CurlScene& scene) noexcept { CHECK(scene.Input(Ratios).Resize(1)); }, Invalid},
        {[](CurlScene& scene) noexcept {
             CHECK(scene.Input(Ratios).Resize(1));
             CHECK(scene.Input(Rotations).Resize(0));
         },
         Invalid},
        {[](CurlScene& scene) noexcept {
             CHECK(scene.Input(Ratios).Resize(2));
             scene.Input(Ratios).Values<double>()[1] = NotNumber;
         },
         NotFinite},
        {[](CurlScene& scene) noexcept {
             scene.Input(Rotations).Values<Quatd>()[1] = Quatd(0.0, 0.0, 0.0, 0.0);
         },
         Invalid},
        {[](CurlScene& scene) noexcept { scene.Input(Rotations).Values<Quatd>()[0].x = NotNumber; },
         NotFinite},
        {[](CurlScene& scene) noexcept { scene.Input(Ease).Get<int32>() = 31; }, Invalid},
        {[](CurlScene& scene) noexcept { scene.Input(Weight).Get<double>() = NotNumber; },
         NotFinite},
    };
    constexpr double Turns[] = {10.0, 80.0};
    for (const BadSpread& bad : cases) {
        CurlScene scene;
        scene.Turn(Turns);
        bad.spoil(scene);
        CHECK(scene.Refuses(bad.error));
    }
}

// 방식 넷이다. 더하는 것은 요소의 안이나 rig의 원점을 기준으로 한다.
TEST(RigModifyTransforms_FollowTheMode) {
    for (const RigModifyMode mode : Modes) {
        const bool isLocal =
            mode == RigModifyMode::OverrideLocal || mode == RigModifyMode::AdditiveLocal;
        for (uint32 seed = 1; seed <= 100; ++seed) {
            SpatialRandom random(seed);
            TailScene scene(ModifyKey, RandomTail(random).locals, ModeSettings(mode));
            const uint32 link = scene.links[2];
            const Transform3d value = random.Uniform();
            const Transform3d first = isLocal ? scene.Local(link) : scene.Global(link);
            scene.AimAll(ModifyItems, link);
            CHECK(scene.Input(Values).Resize(1));
            scene.Input(Values).Values<Transform3d>()[0] = value;
            const Transform3d expected =
                mode == RigModifyMode::AdditiveLocal    ? PlaceRigTransform(value, first)
                : mode == RigModifyMode::AdditiveGlobal ? PlaceRigTransform(first, value)
                                                        : value;
            scene.MustRun();
            CHECK(GapOf(isLocal ? scene.Local(link) : scene.Global(link), expected) < 1.0e-8);
        }
    }
}

// 부모와 자식이 함께 있어도 목록의 차례는 상관없다. 부모가 먼저 움직인 것을 자식이 다시 더하지
// 않는다.
TEST(RigModifyTransforms_OrderDoesNotMatter) {
    for (const RigModifyMode mode : Modes) {
        for (const bool follows : {true, false}) {
            SpatialRandom random(7);
            const RandomTail tail(random);
            const Transform3d values[] = {random.Uniform(), random.Uniform(), random.Uniform()};
            constexpr uint32 Orders[2][3] = {{0, 1, 2}, {2, 0, 1}};
            Transform3d found[2][RandomTail::Count];
            for (uint32 order = 0; order < 2; ++order) {
                TailScene scene(ModifyKey, tail.locals, ModeSettings(mode));
                scene.Input(ModifyMoveChildren).Get<bool>() = follows;
                CHECK(scene.Input(ModifyItems).Resize(3));
                CHECK(scene.Input(Values).Resize(3));
                for (uint32 slot = 0; slot < 3; ++slot) {
                    const uint32 item = Orders[order][slot];
                    scene.Input(ModifyItems).Values<RigElementRef>()[slot] =
                        scene.RefTo(scene.links[item + 1]);
                    scene.Input(Values).Values<Transform3d>()[slot] = values[item];
                }

                scene.MustRun();
                for (uint32 link = 0; link < scene.count; ++link) {
                    found[order][link] = scene.Link(link);
                }

                if (mode == RigModifyMode::AdditiveGlobal) {
                    CHECK(GapOf(scene.Link(2), PlaceRigTransform(scene.before[2], values[1])) <
                          1.0e-8);
                }
            }

            for (uint32 link = 0; link < RandomTail::Count; ++link) {
                CHECK(GapOf(found[0][link], found[1][link]) < 1.0e-9);
            }
        }
    }
}

// 덮는 것은 지금과 값의 사이이고, 더하는 것은 값을 줄여 더한다.
TEST(RigModifyTransforms_BlendByWeight) {
    for (const RigModifyMode mode : Modes) {
        TailScene scene(ModifyKey, CurlScene::Locals(), ModeSettings(mode));
        const uint32 link = scene.links[1];
        scene.AimAll(ModifyItems, link);
        CHECK(scene.Input(Values).Resize(1));
        scene.Input(ModifyWeight).Get<double>() = 0.5;
        const Vec3d move(8.0, -4.0, 6.0);
        scene.Input(Values).Values<Transform3d>()[0] =
            Transform3d(Yaw(60.0), move, Vec3d(3.0, 3.0, 3.0));
        const Transform3d half(Yaw(30.0), move * 0.5, Vec3d(2.0, 2.0, 2.0));
        const Transform3d local = scene.Local(link);
        const Transform3d global = scene.Global(link);
        scene.MustRun();
        switch (mode) {
        case RigModifyMode::OverrideLocal:
            CHECK(GapOf(scene.Local(link).translation, (local.translation + move) * 0.5) < 1.0e-9);
            CHECK(GapOf(scene.Local(link).scale, Vec3d(2.0, 2.0, 2.0)) < 1.0e-9);
            break;
        case RigModifyMode::OverrideGlobal:
            CHECK(GapOf(scene.Global(link).translation, (global.translation + move) * 0.5) <
                  1.0e-9);
            CHECK(math::Abs(AngularDistance(scene.Global(link).rotation, Yaw(60.0)) -
                            AngularDistance(scene.Global(link).rotation, global.rotation)) <
                  1.0e-7);
            break;
        case RigModifyMode::AdditiveLocal:
            CHECK(GapOf(scene.Local(link), PlaceRigTransform(half, local)) < 1.0e-9);
            break;
        case RigModifyMode::AdditiveGlobal:
            CHECK(GapOf(scene.Global(link), PlaceRigTransform(global, half)) < 1.0e-9);
            break;
        }
    }
}

// 틀린 항목은 그것만 뺀다. 수가 다르면 아무것도 하지 않는다.
TEST(RigModifyTransforms_SkipBadItems) {
    const auto prepare = [](TailScene& scene) noexcept {
        scene.AimLinks(3);
        CHECK(scene.Input(Values).Resize(3));
        for (Transform3d& value : scene.Input(Values).Values<Transform3d>()) {
            value.translation = Vec3d(0.0, 1.0, 0.0);
        }
    };
    for (uint32 kind = 0; kind < 3; ++kind) {
        TailScene scene(ModifyKey, CurlScene::Locals());
        prepare(scene);
        const RigValueSlot values = scene.Input(Values);
        RigNodeError error = NotFinite;
        if (kind == 0) {
            scene.Input(ModifyItems).Values<RigElementRef>()[1] = RigElementRef();
            error = RigNodeError::MissingElement;
        } else if (kind == 1) {
            values.Values<Transform3d>()[1].translation.z = NotNumber;
        } else {
            values.Values<Transform3d>()[1].rotation = Quatd(0.0, 0.0, 0.0, 0.0);
        }

        const Transform3d skipped = scene.Local(scene.links[1]);
        const Transform3d last = scene.Local(scene.links[2]);
        const RigExecuteResult result = scene.Run();
        CHECK(result.isComplete && result.failureCount == 1 && result.firstFailure.error == error);
        CHECK(GapOf(scene.Local(scene.links[1]), skipped) < 1.0e-12);
        CHECK(GapOf(scene.Local(scene.links[2]).translation,
                    last.translation + last.rotation.RotateVector(Vec3d(0.0, 1.0, 0.0))) < 1.0e-9);
    }

    TailScene scene(ModifyKey, CurlScene::Locals());
    prepare(scene);
    CHECK(scene.Input(Values).Resize(2));
    CHECK(scene.Refuses(Invalid));
    CHECK(scene.Input(Values).Resize(0));
    CHECK(scene.Refuses(Invalid));
    scene.AimLinks(0);
    scene.MustRun();
    CHECK(scene.IsUnchanged());
    prepare(scene);
    scene.Input(ModifyWeight).Get<double>() = NotNumber;
    CHECK(scene.Refuses(NotFinite));
}

TEST(RigModifyTransforms_RefuseAnUnknownMode) {
    const auto link = [](uint32 value) noexcept {
        RigScene scene;
        RigTestTables tables(scene.allocator);
        const RigNodeSettings settings = ModeSettings(static_cast<RigModifyMode>(value));
        (void)tables.Node(ModifyKey, RigValueType::Float, settings.View());
        tables.Event(RigEvent::Forward);
        (void)tables.Emit(RigOpcode::End);
        RigProgram program(scene.allocator);
        return program.Link(tables.View(), EngineRigNodes(), scene.names).IsOk();
    };
    CHECK(link(3));
    CHECK(!link(4));
}

} // namespace rig_list_transform_node_tests_file
