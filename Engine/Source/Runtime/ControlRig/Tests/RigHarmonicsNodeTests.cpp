#include "RigSwayScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigChainReachProperties.generated.h>
#include <ControlRig/RigChainWaveProperties.generated.h>
#include <ControlRig/RigEaseType.h>
#include <ControlRig/RigItemHarmonicsProperties.generated.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/PerlinNoise.h>
#include <Curves/CurveTypes.generated.h>
#include <Curves/TangentCurve.generated.h>

// 여러 요소를 물결치게 하고 목표 쪽으로 기울이는 노드를 시험한다(Docs/Design/ControlRig 14.2절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_harmonics_node_tests_file {

namespace {

constexpr StringView HarmonicsNodes[] = {"Rig.ItemHarmonics", "Rig.ChainWave", "Rig.ChainReach"};
constexpr StringView HarmonicsKey = "Rig.ItemHarmonics";
constexpr StringView WaveKey = "Rig.ChainWave";
constexpr StringView ReachKey = "Rig.ChainReach";

enum WavePin : uint32 {
    WaveItems,
    WaveRatios,
    WaveSpeed,
    WaveAmplitude,
    WaveFrequency,
    WaveOffset,
    WaveNoise,
    WaveEase,
    WaveMinimum,
    WaveMaximum,
    WaveWeight,
    WaveMoveChildren
};

constexpr double Degree = Pi / 180.0;

Quatd About(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(axis, degrees * Degree);
}

// 휘는 것은 0에서 1로 자르고, 휘지 않는 Linear는 자르지 않는다.
double Eased(RigEaseType ease, double value) noexcept {
    const double inside = math::Clamp(value, 0.0, 1.0);
    return ease == RigEaseType::QuadraticIn ? inside * inside : value;
}

// 물결의 핀 값이다. 식을 노드와 따로 적는다.
struct Wave {
    explicit Wave(SpatialRandom& random) noexcept
        : speed(random.Vector(8.0)), amplitude(random.Vector(60.0)), frequency(random.Vector(5.0)),
          offset(random.Vector(3.0)), minimum(random.Between(-0.5, 0.5)),
          maximum(random.Between(0.5, 1.5)),
          ease(random.Index(2) == 0 ? RigEaseType::Linear : RigEaseType::QuadraticIn) {
    }

    void Give(TailScene& scene) const noexcept {
        scene.Input(WaveSpeed).Get<Vec3d>() = speed;
        scene.Input(WaveAmplitude).Get<Vec3d>() = amplitude;
        scene.Input(WaveFrequency).Get<Vec3d>() = frequency;
        scene.Input(WaveOffset).Get<Vec3d>() = offset;
        scene.Input(WaveNoise).Get<Vec3d>() = noise;
        scene.Input(WaveEase).Get<int32>() = static_cast<int32>(ease);
        scene.Input(WaveMinimum).Get<double>() = minimum;
        scene.Input(WaveMaximum).Get<double>() = maximum;
    }

    // 요소의 local 회전 뒤에 곱할 것이다. isChain이면 Chain Wave의 것이다.
    Quatd Turn(const Vec3d& phase, double ratio, bool isChain) const noexcept {
        const auto noiseAt = [](double place) noexcept {
            return 2.0 * static_cast<double>(math::PerlinNoise1D(static_cast<float>(place)));
        };
        const double strength = isChain ? Eased(ease, minimum + (maximum - minimum) * ratio) * ratio
                                        : minimum + (maximum - minimum) * Eased(ease, ratio);
        const Vec3d place = phase + frequency * ratio;
        const double x = math::Sin(place.x + noise.x * noiseAt(place.x + 132.4) + offset.x);
        const double y = math::Sin(place.y + noise.y * noiseAt(place.y + 9.2) + offset.y);
        const double z = math::Sin(place.z + noise.z * noiseAt(place.z + 217.9) + offset.z);
        const Quatd aboutX = About(Vec3d(1.0, 0.0, 0.0), x * amplitude.x * strength);
        const Quatd aboutY = About(Vec3d(0.0, 1.0, 0.0), y * amplitude.y * strength);
        const Quatd aboutZ = About(Vec3d(0.0, 0.0, 1.0), z * amplitude.z * strength);
        // 뒤의 것이 먼저 돈다. Item Harmonics는 YZX, Chain Wave는 ZYX다.
        return isChain ? aboutX * aboutY * aboutZ : aboutX * aboutZ * aboutY;
    }

    // 꼬리가 이 위상의 물결만큼 돌았는지다.
    bool Fits(SwayScene& scene, const Vec3d& phase, bool isChain,
              double tolerance = 1.0e-9) const noexcept {
        bool isRight = true;
        for (uint32 link = 0; link < scene.count; ++link) {
            const Transform3d now = scene.Local(scene.links[link]);
            const Transform3d& first = scene.locals[link];
            const double ratio = static_cast<double>(link) / (scene.count - 1);
            isRight =
                isRight &&
                GapOf(now.rotation, first.rotation * Turn(phase, ratio, isChain)) < tolerance &&
                GapOf(now.translation, first.translation) < 1.0e-9;
        }

        return isRight;
    }

    Vec3d speed;
    Vec3d amplitude;
    Vec3d frequency;
    Vec3d offset;
    Vec3d noise;
    double minimum;
    double maximum;
    RigEaseType ease;
};

struct ReachSettings {
    RigTargetKind kind = RigTargetKind::Position;
    bool isInSpace = false;

    RigNodeSettings Write() const noexcept {
        return RigNodeSettings::With<RigChainReachProperties>(
            [this](nodegraph::NodePropertyWriter& writer) noexcept {
                CHECK(writer.WriteEnum("targetKind", kind));
                CHECK(writer.WriteBool("isTargetInSpace", isInSpace));
            });
    }
};

// Target 다음의 핀들이다. Target Space가 있으면 하나씩 밀린다.
struct ReachScene : TailScene {
    ReachScene(Span<const Transform3d> locals, const ReachSettings& settings = {}) noexcept
        : TailScene(ReachKey, locals, settings.Write()), next(settings.isInSpace ? 3 : 2) {
    }

    void Give(const Vec3d& target, double minimum, double maximum) noexcept {
        Input(1).Get<Vec3d>() = target;
        Input(next + 1).Get<double>() = minimum;
        Input(next + 2).Get<double>() = maximum;
    }

    uint32 next;
};

// from을 to 쪽으로 각의 strength배만큼 돌리는 회전이다.
Quatd Lean(const Vec3d& from, const Vec3d& to, double strength) noexcept {
    const Vec3d axis = Cross(from, to);
    const double angle = math::Atan2(axis.Length(), Dot(from, to));
    return Quatd::FromUnitAxisAngle(axis / axis.Length(), angle * strength);
}

template <typename Properties>
bool Links(StringView key, StringView field, uint32 value) noexcept {
    RigScene scene;
    RigTestTables tables(scene.allocator);
    const RigNodeSettings settings = RigNodeSettings::With<Properties>(
        [field, value](nodegraph::NodePropertyWriter& writer) noexcept {
            if (field == "targetKind") {
                CHECK(writer.WriteEnum(field, static_cast<RigTargetKind>(value)));
            } else {
                CHECK(writer.WriteEnum(field, static_cast<RigRotationOrder>(value)));
            }
        });
    (void)tables.Node(key, RigValueType::Float, settings.View());
    tables.Event(RigEvent::Forward);
    (void)tables.Emit(RigOpcode::End);
    RigProgram program(scene.allocator);
    return program.Link(tables.View(), EngineRigNodes(), scene.names).IsOk();
}

} // namespace

} // namespace rig_harmonics_node_tests_file

namespace rocks::rig_test {

Span<const StringView> HarmonicsNodeTests() noexcept {
    return rig_harmonics_node_tests_file::HarmonicsNodes;
}

} // namespace rocks::rig_test

namespace rig_harmonics_node_tests_file {

// 물결은 적은 식 그대로이고 위상은 지난 시간만큼 나아간다. 첫 실행의 시간은 쓰지 않는다.
TEST(RigWaveNodes_FollowTheFormula) {
    for (uint32 seed = 0; seed < 40; ++seed) {
        SpatialRandom random(seed);
        const RandomTail tail(random);
        Wave wave(random);
        if (seed % 4 == 3) {
            wave.noise = random.Vector(2.0);
            // 소음의 주기 안에 머물게 한다.
            wave.speed = random.Vector(0.5);
        }

        const bool isChain = seed % 2 == 0;
        SwayScene scene(isChain ? WaveKey : HarmonicsKey, tail.locals);
        wave.Give(scene);
        scene.Rest(5.0);
        CHECK(wave.Fits(scene, Vec3d(), isChain, 1.0e-6));
        double seconds = 0.0;
        for (const double each : {0.1, 0.0, 0.025, 1.3}) {
            seconds += each;
            scene.Rest(each);
            CHECK(wave.Fits(scene, wave.speed * seconds, isChain, 1.0e-6));
        }
    }
}

// 속도를 바꿔도 물결이 뛰지 않는다. 가중이 0인 동안에도 위상은 나아간다.
TEST(RigWaveNodes_KeepThePhase) {
    for (const bool isChain : {false, true}) {
        SpatialRandom random(5);
        const RandomTail tail(random);
        const Wave wave(random);
        SwayScene scene(isChain ? WaveKey : HarmonicsKey, tail.locals);
        wave.Give(scene);
        scene.Rest(0.0);
        scene.Rest(0.5);
        scene.Input(WaveSpeed).Get<Vec3d>() = wave.speed * -3.0;
        scene.Rest(0.0);
        CHECK(wave.Fits(scene, wave.speed * 0.5, isChain, 1.0e-6));
        scene.Input(WaveWeight).Get<double>() = 0.0;
        scene.Rest(0.25);
        CHECK(scene.IsUnchanged());
        scene.Input(WaveWeight).Get<double>() = 1.0;
        scene.Rest(0.0);
        CHECK(wave.Fits(scene, wave.speed * -0.25, isChain, 1.0e-6));
    }
}

// 틀린 입력으로 끝난 실행은 위상을 바꾸지 않고, 첫 실행이면 다음 실행이 시작한다.
TEST(RigWaveNodes_BadRunsKeepThePhase) {
    for (const bool isChain : {false, true}) {
        for (const uint32 pin : {WaveSpeed, WaveAmplitude}) {
            SpatialRandom random(7);
            const RandomTail tail(random);
            const Wave wave(random);
            SwayScene scene(isChain ? WaveKey : HarmonicsKey, tail.locals);
            wave.Give(scene);
            const Vec3d given = scene.Input(pin).Get<Vec3d>();
            scene.Input(pin).Get<Vec3d>() = Vec3d(0.0, NotNumber, 0.0);
            CHECK(scene.Frame(0.5, scene.home).firstFailure.error == NotFinite);
            scene.Input(pin).Get<Vec3d>() = given;
            scene.Rest(0.5);
            CHECK(wave.Fits(scene, Vec3d(), isChain, 1.0e-6));
            scene.Rest(0.25);
            CHECK(wave.Fits(scene, wave.speed * 0.25, isChain, 1.0e-6));
            scene.Input(pin).Get<Vec3d>() = Vec3d(0.0, NotNumber, 0.0);
            CHECK(scene.Frame(0.5, scene.home).firstFailure.error == NotFinite);
            scene.Input(pin).Get<Vec3d>() = given;
            scene.Rest(0.0);
            CHECK(wave.Fits(scene, wave.speed * 0.25, isChain, 1.0e-6));
        }
    }
}

// 기본값에서 Y축 둘레의 오른손 방향으로 돈다. 비율 0의 첫 위상은 1라디안이다.
TEST(RigItemHarmonics_TurnsRightHanded) {
    const Transform3d locals[] = {At(0.0, 0.0, 0.0), At(10.0, 0.0, 0.0)};
    SwayScene scene(HarmonicsKey, locals);
    scene.Rest(0.0);
    const Quatd expected = About(Vec3d(0.0, 1.0, 0.0), 70.0 * 0.5 * math::Sin(1.0));
    CHECK(GapOf(scene.Local(scene.links[0]).rotation, expected) < 1.0e-9);
    // 오른손으로 Y축을 돌면 +X가 아래로 간다.
    const Vec3d ahead =
        scene.home.rotation.Conjugate().RotateVector(scene.Place(1) - scene.Place(0));
    CHECK(ahead.z < -1.0);
}

// 적은 비율이 번호의 비율을 대신한다.
TEST(RigWaveNodes_TakeTheRatios) {
    for (const StringView key : {HarmonicsKey, WaveKey}) {
        SpatialRandom random(9);
        const RandomTail tail(random);
        const Wave wave(random);
        SwayScene scene(key, tail.locals);
        wave.Give(scene);
        const RigValueSlot ratios = scene.Input(WaveRatios);
        CHECK(ratios.Resize(RandomTail::Count));
        // Chain Wave의 기본 곡선은 0에서 1까지에서만 비율 그대로다.
        const auto ratioOf = [key](uint32 link) noexcept {
            return key == WaveKey ? 0.9 - 0.8 * link / RandomTail::Count : link * 0.7 - 1.0;
        };
        for (uint32 link = 0; link < RandomTail::Count; ++link) {
            ratios.Values<double>()[link] = ratioOf(link);
        }

        scene.Rest(0.0);
        for (uint32 link = 0; link < RandomTail::Count; ++link) {
            const Quatd turn = wave.Turn(Vec3d(), ratioOf(link), key == WaveKey);
            CHECK(GapOf(scene.Local(scene.links[link]).rotation,
                        tail.locals[link].rotation * turn) < 1.0e-6);
        }

        ratios.Values<double>()[2] = NotNumber;
        CHECK(IsFailure(scene.Frame(0.1, scene.home), NotFinite,
                        scene.hierarchy.Key(scene.links[2])));
        CHECK(ratios.Resize(RandomTail::Count - 1));
        CHECK(scene.Frame(0.1, scene.home).firstFailure.error == Invalid);
        CHECK(scene.IsUnchanged());
        scene.AimLinks(0);
        CHECK(ratios.Resize(0));
        scene.Rest(0.1);
        CHECK(scene.IsUnchanged());
    }
}

// 곡선은 물결의 크기에 곱해진다. 키가 하나인 곡선은 상수다.
TEST(RigChainWave_ScalesByTheCurve) {
    SystemAllocator allocator;
    nodegraph::NodePropertyWriter key(allocator, GeneratedType<TangentCurveKey>::Schema());
    CHECK(key.WriteFloat("value", 0.5));
    auto keyBytes = key.Finish();
    REQUIRE(keyBytes);
    Array<Array<uint8>> keys(allocator);
    REQUIRE(keys.TryPushBack(Move(keyBytes.Value())));
    nodegraph::NodePropertyWriter curve(allocator, GeneratedType<TangentCurve>::Schema());
    CHECK(curve.WriteRecordArray("keys_", GeneratedType<TangentCurveKey>::Schema(), keys.View()));
    const auto bytes = curve.Finish();
    REQUIRE(bytes);
    const RigNodeSettings settings = RigNodeSettings::With<RigChainWaveProperties>(
        [&bytes](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteRecord("curve", GeneratedType<TangentCurve>::Schema(),
                                     bytes.Value().View()));
        });
    const Transform3d locals[] = {At(0.0, 0.0, 0.0), At(10.0, 0.0, 0.0), At(10.0, 0.0, 0.0)};
    SwayScene scene(WaveKey, locals, settings);
    scene.Input(WaveMinimum).Get<double>() = 1.0;
    scene.Rest(0.0);
    for (uint32 link = 0; link < 3; ++link) {
        const double angle = 57.3 * 0.5 * math::Sin(0.6 * link / 2.0 + 1.0);
        CHECK(GapOf(scene.Local(scene.links[link]).rotation, About(Vec3d(0.0, 1.0, 0.0), angle)) <
              1.0e-6);
    }
}

// 위상이 아주 커도 소음이 매끄럽다.
TEST(RigItemHarmonics_StaysSmoothAfterALongTime) {
    SpatialRandom random(3);
    const RandomTail tail(random);
    SwayScene scene(HarmonicsKey, tail.locals);
    scene.Input(WaveNoise).Get<Vec3d>() = Vec3d(1.0, 1.0, 1.0);
    scene.Input(WaveSpeed).Get<Vec3d>() = Vec3d(1.0e7, 1.0e7, 1.0e7);
    scene.Rest(0.0);
    scene.Rest(1.0);
    scene.Input(WaveSpeed).Get<Vec3d>() = Vec3d(1.0, 1.0, 1.0);
    double widest = 0.0;
    double travelled = 0.0;
    Quatd last = scene.Local(scene.links[0]).rotation;
    for (uint32 frame = 0; frame < 100; ++frame) {
        scene.Rest(0.01);
        const Quatd now = scene.Local(scene.links[0]).rotation;
        widest = math::Max(widest, GapOf(now, last));
        travelled += GapOf(now, last);
        last = now;
    }

    CHECK(widest < 0.03);
    CHECK(travelled > 0.05);
}

TEST(RigWaveNodes_RefuseNumbersThatAreNotFinite) {
    for (const StringView key : {HarmonicsKey, WaveKey}) {
        SpatialRandom random(2);
        const RandomTail tail(random);
        for (const uint32 pin : {WaveSpeed, WaveAmplitude, WaveFrequency, WaveOffset, WaveNoise}) {
            SwayScene scene(key, tail.locals);
            scene.Input(pin).Get<Vec3d>().y = NotNumber;
            CHECK(scene.Refuses(NotFinite));
        }

        for (const uint32 pin : {WaveMinimum, WaveMaximum, WaveWeight}) {
            SwayScene scene(key, tail.locals);
            scene.Input(pin).Get<double>() = NotNumber;
            CHECK(scene.Refuses(NotFinite));
        }

        // 틀린 속도는 위상을 망치지 않는다.
        SwayScene scene(key, tail.locals);
        SwayScene plain(key, tail.locals);
        scene.Rest(0.0);
        plain.Rest(0.0);
        const Vec3d speed = scene.Input(WaveSpeed).Get<Vec3d>();
        scene.Input(WaveSpeed).Get<Vec3d>() = Vec3d(Huge * 10.0, 0.0, 0.0);
        CHECK(scene.Frame(0.5, scene.home).firstFailure.error == NotFinite);
        scene.Input(WaveSpeed).Get<Vec3d>() = speed;
        scene.Rest(0.25);
        plain.Rest(0.25);
        CHECK(scene.GapTo(plain) == 0.0);
    }
}

// 부모부터 기울이고, 세기는 도는 각에 비례한다. 가중은 거기에 곱한 것과 같다.
TEST(RigChainReach_LeansByTheAngle) {
    for (uint32 seed = 0; seed < 60; ++seed) {
        SpatialRandom random(seed);
        const RandomTail tail(random);
        const ReachSettings settings{
            seed % 2 == 0 ? RigTargetKind::Position : RigTargetKind::Direction, seed % 3 == 0};
        ReachScene scene(tail.locals, settings);
        const Vec3d given = random.Vector(100.0);
        const double minimum = random.Between(0.0, 0.5);
        const double maximum = random.Between(0.5, 1.0);
        const double weight = seed % 5 == 0 ? 0.4 : 1.0;
        const bool isBent = seed % 4 == 0;
        scene.Give(given, minimum, maximum);
        scene.Input(scene.next + 3).Get<int32>() =
            static_cast<int32>(isBent ? RigEaseType::QuadraticIn : RigEaseType::Linear);
        scene.Input(scene.next + 4).Get<double>() = weight;
        Vec3d axis = random.Vector();
        axis = axis / axis.Length();
        scene.Input(scene.next).Get<Vec3d>() = axis * 3.0;
        Vec3d target = given;
        Transform3d parent = scene.Global(scene.body);
        if (settings.isInSpace) {
            scene.Aim(2, scene.body);
            target = parent.rotation.RotateVector(given);
            if (settings.kind == RigTargetKind::Position) {
                target += parent.translation;
            }
        }

        scene.MustRun();
        for (uint32 link = 0; link < scene.count; ++link) {
            Transform3d expected = PlaceRigTransform(tail.locals[link], parent);
            const double ratio = static_cast<double>(link) / (scene.count - 1);
            const double mixed = minimum + (maximum - minimum) * ratio;
            const Vec3d way =
                settings.kind == RigTargetKind::Position ? target - expected.translation : target;
            expected.rotation = Lean(parent.rotation.RotateVector(axis), way,
                                     (isBent ? mixed * mixed : mixed) * weight) *
                                expected.rotation;
            CHECK(GapOf(scene.Link(link), expected) < 1.0e-6);
            parent = expected;
        }
    }
}

// 세기 1이면 축이 목표를 본다. 반대쪽의 목표에 반만 기울이면 90°다.
TEST(RigChainReach_FacesTheTarget) {
    const Transform3d locals[] = {At(0.0, 0.0, 0.0), At(10.0, 0.0, 0.0), At(10.0, 0.0, 0.0)};
    ReachScene scene(locals);
    const Vec3d target(-40.0, 60.0, 25.0);
    scene.Give(target, 1.0, 1.0);
    scene.MustRun();
    for (uint32 link = 0; link < 3; ++link) {
        const Vec3d way = target - scene.Place(link);
        CHECK(GapOf(scene.Link(link).rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                    way / way.Length()) < 1.0e-7);
    }

    ReachScene behind(locals, ReachSettings{RigTargetKind::Direction, false});
    behind.Give(-behind.before[0].rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)), 0.5, 0.5);
    behind.MustRun();
    CHECK(math::Abs(AngularDistance(behind.Link(0).rotation, behind.before[0].rotation) -
                    Pi / 2.0) < 1.0e-6);
}

TEST(RigChainReach_LeavesThePoseWithoutAStrength) {
    SpatialRandom random(4);
    const RandomTail tail(random);
    // 기본 세기는 0이다.
    ReachScene scene(tail.locals);
    scene.Input(1).Get<Vec3d>() = Vec3d(100.0, 0.0, 0.0);
    scene.MustRun();
    for (uint32 link = 0; link < scene.count; ++link) {
        CHECK(GapOf(scene.Link(link), scene.before[link]) < 1.0e-9);
    }

    ReachScene empty(tail.locals);
    empty.Give(Vec3d(100.0, 0.0, 0.0), 1.0, 1.0);
    empty.AimLinks(0);
    empty.MustRun();
    CHECK(empty.IsUnchanged());
    empty.AimLinks(empty.count);
    empty.Input(empty.next + 4).Get<double>() = 0.0;
    empty.MustRun();
    CHECK(empty.IsUnchanged());
}

TEST(RigChainReach_RefusesWrongInput) {
    SpatialRandom random(4);
    const RandomTail tail(random);
    ReachScene scene(tail.locals);
    scene.Give(Vec3d(100.0, 0.0, NotNumber), 1.0, 1.0);
    CHECK(scene.Refuses(NotFinite));
    scene.Give(Vec3d(100.0, 0.0, 0.0), NotNumber, 1.0);
    CHECK(scene.Refuses(NotFinite));
    scene.Give(Vec3d(100.0, 0.0, 0.0), 1.0, NotNumber);
    CHECK(scene.Refuses(NotFinite));
    scene.Give(Vec3d(100.0, 0.0, 0.0), 1.0, 1.0);
    scene.Input(2).Get<Vec3d>() = Vec3d(0.0, 0.0, 0.0);
    CHECK(scene.Refuses(Invalid));
}

TEST(RigHarmonicsNodes_RefuseUnknownSettings) {
    CHECK(Links<RigItemHarmonicsProperties>(HarmonicsKey, "rotationOrder", 5));
    CHECK(!Links<RigItemHarmonicsProperties>(HarmonicsKey, "rotationOrder", 6));
    CHECK(Links<RigChainWaveProperties>(WaveKey, "rotationOrder", 5));
    CHECK(!Links<RigChainWaveProperties>(WaveKey, "rotationOrder", 6));
    CHECK(Links<RigChainReachProperties>(ReachKey, "targetKind", 1));
    CHECK(!Links<RigChainReachProperties>(ReachKey, "targetKind", 2));
}

// 물결은 갈래에서 빠져도 이어지고, 진자와 스프링은 처음부터 한다.
TEST(RigChainMotionNodes_ChooseHowTheStateLasts) {
    struct Use {
        StringView key;
        bool hasState;
        RigStateUse use;
    };
    constexpr Use Uses[] = {
        {HarmonicsKey, true, RigStateUse::Kept},
        {WaveKey, true, RigStateUse::Kept},
        {ReachKey, false, RigStateUse::Continuous},
        {"Rig.ChainPendulum", true, RigStateUse::Continuous},
        {"Rig.SpringIK", false, RigStateUse::Continuous},
        {"Rig.SpringIKOverTime", true, RigStateUse::Continuous},
    };
    for (const Use& each : Uses) {
        const RegisteredRigNode* const node = EngineRigNodes().Find(each.key);
        REQUIRE(node != nullptr);
        CHECK((node->type.stateSize != 0) == each.hasState && node->type.stateUse == each.use);
    }
}

} // namespace rig_harmonics_node_tests_file
