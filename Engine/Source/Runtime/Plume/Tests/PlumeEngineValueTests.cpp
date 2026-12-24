#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeSimSeeds.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <TestSupport/Test.h>

// PU5b1 엔진 값 공급 테이블·Owner 변환·시드 규칙 시험이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.3·8.16.4·8.16.9절).
namespace plume_engine_value_tests_file {

using namespace rocks;

namespace {

constexpr uint32 ValueBoolTrue = 0xFFFFFFFFu;
constexpr uint32 ValueMatrixComponents = 16;
constexpr int32 ValueEmitterCount = 2;
constexpr int32 ValueNoEmitter = -1;
constexpr uint64 ValueHostSeed = 7;
constexpr int32 ValueSeedOffset = 11;
constexpr int32 ValueSystemSeed = 1234;
// 이벤트 생성 수 해시 시험 값이다(8.21.5절).
constexpr int32 ValueEventInstanceSeed = 21;
constexpr int32 ValueEventEmitterSeed = 34;
constexpr uint32 ValueEventTick = 5;
constexpr uint32 ValueEventHandler = 1;
constexpr uint32 ValueEventRows = 256;
constexpr int32 ValueEventMin = 2;
constexpr int32 ValueEventMax = 5;
// run 번호의 위 두 bit 마스크와 처리기 생성·처리기 실행 값이다.
constexpr uint32 ValueRunKindMask = 0xC0000000u;
constexpr uint32 ValueEventSpawnKind = 0x80000000u;
constexpr uint32 ValueEventRunKind = 0xC0000000u;
constexpr uint32 ValueRunHashMask = 0x3FFFFFFFu;
// 생성 수 식의 64bit 곱 축소 이동 bit 수(h × span >> 32)와 바꿔 보는 입력 수다.
constexpr uint32 ValueSpawnScaleShift = 32;
constexpr usize ValueEventInputCount = 4;

uint32 Bits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

uint32 Bits(int32 value) noexcept {
    return static_cast<uint32>(value);
}

PlumeEngineValue Value(StringView name) noexcept {
    auto value = PlumeFindEngineValue(name);
    return value ? value.Value() : PlumeEngineValue::WorldDeltaTime;
}

// 모든 필드가 서로 다른 프레임이다(이미터 둘).
struct ValueFrame {
    ValueFrame() noexcept {
        for (int32 index = 0; index < ValueEmitterCount; ++index) {
            PlumeEngineEmitterFrame& emitter = emitters[index];
            const int32 base = (index + 1) * 100;
            emitter.id = index;
            emitter.numParticles = base + 1;
            emitter.totalSpawnedParticles = base + 2;
            emitter.spawnCountScale = static_cast<float>(base) + 0.5f;
            emitter.randomSeed = base + 3;
            emitter.instanceSeed = base + 4;
            emitter.age = static_cast<float>(base) + 0.25f;
            emitter.spawnGroup = base + 5;
            emitter.executionCount = base + 6;
            emitter.spawnInterval = static_cast<float>(base) + 0.125f;
            emitter.interpStartDt = static_cast<float>(base) + 0.0625f;
            emitter.localSpace = index == 0;
            emitter.determinism = index == 1;
        }

        frame.worldDeltaTime = 0.5f;
        frame.deltaTime = 0.25f;
        frame.inverseDeltaTime = 4.0f;
        frame.time = 10.5f;
        frame.realTime = 11.5f;
        frame.qualityLevel = 2;
        frame.numSystemInstances = 9;
        frame.globalSpawnCountScale = 0.75f;
        frame.globalSystemCountScale = 0.625f;
        frame.ownerVelocity = Vec3(1.0f, 2.0f, 3.0f);
        frame.ownerLwcTile = Vec4(4.0f, 5.0f, 6.0f, PlumeLwcTileSize);
        frame.ownerLodDistance = 12.0f;
        frame.ownerLodDistanceFraction = 0.125f;
        frame.ownerTimeSinceRendered = 3.5f;
        frame.ownerExecutionState = PlumeExecutionState::InactiveClear;
        frame.systemAge = 6.5f;
        frame.systemTickCount = 13;
        frame.systemNumParticles = 14;
        frame.systemNumEmitters = 15;
        frame.systemNumEmittersAlive = 16;
        frame.systemRandomSeed = 17;
        frame.systemSignificanceIndex = 18;
        frame.systemCurrentTimeStep = 19;
        frame.systemNumTimeSteps = 20;
        frame.systemTimeStepFraction = 0.375f;
        const Quatd rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5).Value();
        PlumeSetEngineOwnerTransform(
            frame, Transform(rotation, Vec3d(100.0, -200.0, 300.0), Vec3d(2.0, 3.0, 4.0)));
        frame.emitters = Span<const PlumeEngineEmitterFrame>(emitters, ValueEmitterCount);
    }

    PlumeEngineEmitterFrame emitters[ValueEmitterCount];
    PlumeEngineFrame frame;
};

// 성분 0의 기대 bit다(스칼라 값).
uint32 Scalar(const ValueFrame& value, PlumeEngineValue kind, int32 emitter,
              bool systemStage) noexcept {
    const PlumeEngineValueContext context{&value.frame, emitter, systemStage};
    return PlumeEngineValueBits(kind, context, 0);
}

} // namespace

TEST(Plume_EngineValueTableCoverage) {
    // 엔진 상수 53개 이름 전부가 공급 종류를 갖고, 종류는 서로 다르며 0..52를 모두 덮는다.
    CHECK(PlumeEngineValueCount == PlumeEngineConstantCount);
    bool seen[PlumeEngineValueCount] = {};
    bool allFound = true;
    for (const PlumeEngineConstant& constant : PlumeEngineConstants()) {
        auto value = PlumeFindEngineValue(constant.name);
        allFound = allFound && static_cast<bool>(value);
        if (value) {
            const usize index = static_cast<usize>(value.Value());
            allFound = allFound && index < PlumeEngineValueCount && !seen[index];
            seen[index % PlumeEngineValueCount] = true;
        }
    }

    CHECK(allFound);
    bool covered = true;
    for (const bool hit : seen) {
        covered = covered && hit;
    }

    CHECK(covered);
    auto missing = PlumeFindEngineValue("Engine.NotAValue");
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    // 이름은 정확히 같아야 한다(엔진 상수 테이블 찾기와 같다).
    CHECK(!PlumeFindEngineValue("engine.deltatime"));
}

TEST(Plume_EngineValueGlobalAndSystem) {
    const ValueFrame value;
    const PlumeEngineFrame& frame = value.frame;
    struct Expect {
        StringView name;
        uint32 bits;
    };

    const Expect expects[] = {
        {"Engine.WorldDeltaTime", Bits(frame.worldDeltaTime)},
        {"Engine.DeltaTime", Bits(frame.deltaTime)},
        {"Engine.InverseDeltaTime", Bits(frame.inverseDeltaTime)},
        {"Engine.Time", Bits(frame.time)},
        {"Engine.RealTime", Bits(frame.realTime)},
        {"Engine.QualityLevel", Bits(frame.qualityLevel)},
        {"Engine.Owner.LODDistance", Bits(frame.ownerLodDistance)},
        {"Engine.Owner.LODDistanceFraction", Bits(frame.ownerLodDistanceFraction)},
        {"Engine.Owner.TimeSinceRendered", Bits(frame.ownerTimeSinceRendered)},
        {"Engine.Owner.ExecutionState",
         Bits(static_cast<int32>(PlumeExecutionState::InactiveClear))},
        {"Engine.System.NumEmittersAlive", Bits(frame.systemNumEmittersAlive)},
        {"Engine.System.SignificanceIndex", Bits(frame.systemSignificanceIndex)},
        {"Engine.System.RandomSeed", Bits(frame.systemRandomSeed)},
        {"Engine.System.CurrentTimeStep", Bits(frame.systemCurrentTimeStep)},
        {"Engine.System.NumTimeSteps", Bits(frame.systemNumTimeSteps)},
        {"Engine.System.TimeStepFraction", Bits(frame.systemTimeStepFraction)},
        {"Engine.System.NumParticles", Bits(frame.systemNumParticles)},
        {"Engine.System.NumEmitters", Bits(frame.systemNumEmitters)},
        {"Engine.GlobalSpawnCountScale", Bits(frame.globalSpawnCountScale)},
        {"Engine.GlobalSystemCountScale", Bits(frame.globalSystemCountScale)},
        {"Engine.System.Age", Bits(frame.systemAge)},
        {"Engine.System.TickCount", Bits(frame.systemTickCount)},
        {"Engine.ExecIndex", 0u},
    };

    for (const Expect& expect : expects) {
        // 전역·시스템 값은 단계·이미터와 상관없이 같다.
        const PlumeEngineValue kind = Value(expect.name);
        CHECK(Scalar(value, kind, ValueNoEmitter, true) == expect.bits);
        CHECK(Scalar(value, kind, 1, false) == expect.bits);
        // 스칼라의 성분 1은 0이다.
        const PlumeEngineValueContext context{&frame, ValueNoEmitter, true};
        CHECK(PlumeEngineValueBits(kind, context, 1) == 0u);
    }

    // Engine.NumSystemInstances는 시스템 단계만이다.
    const PlumeEngineValue instances = Value("Engine.NumSystemInstances");
    CHECK(Scalar(value, instances, ValueNoEmitter, true) == Bits(frame.numSystemInstances));
    CHECK(Scalar(value, instances, 0, false) == 0u);

    // 프레임이 없으면 0이다.
    const PlumeEngineValueContext empty{nullptr, ValueNoEmitter, true};
    CHECK(PlumeEngineValueBits(PlumeEngineValue::DeltaTime, empty, 0) == 0u);

    // 기본 프레임 값(8.16.3절): 품질 3, 시간 단계 0·1·1, 규모 1, LWC tile w = tile 크기.
    const PlumeEngineFrame defaults;
    const PlumeEngineValueContext context{&defaults, ValueNoEmitter, true};
    CHECK(PlumeEngineValueBits(PlumeEngineValue::QualityLevel, context, 0) == Bits(3));
    CHECK(PlumeEngineValueBits(PlumeEngineValue::SystemCurrentTimeStep, context, 0) == 0u);
    CHECK(PlumeEngineValueBits(PlumeEngineValue::SystemNumTimeSteps, context, 0) == Bits(1));
    CHECK(PlumeEngineValueBits(PlumeEngineValue::SystemTimeStepFraction, context, 0) == Bits(1.0f));
    CHECK(PlumeEngineValueBits(PlumeEngineValue::GlobalSpawnCountScale, context, 0) == Bits(1.0f));
    CHECK(PlumeEngineValueBits(PlumeEngineValue::OwnerLwcTile, context, 3) ==
          Bits(PlumeLwcTileSize));
    CHECK(PlumeEngineValueBits(PlumeEngineValue::OwnerExecutionState, context, 0) ==
          Bits(static_cast<int32>(PlumeExecutionState::Active)));
}

TEST(Plume_EngineValueEmitter) {
    // 이미터 값은 문맥 이미터의 값이고, 시스템 스크립트(−1)·범위 밖 이미터는 0이다.
    const ValueFrame value;
    for (int32 index = 0; index < ValueEmitterCount; ++index) {
        const PlumeEngineEmitterFrame& emitter = value.emitters[index];
        struct Expect {
            StringView name;
            uint32 bits;
        };

        const Expect expects[] = {
            {"Engine.Emitter.ID", Bits(emitter.id)},
            {"Engine.Emitter.NumParticles", Bits(emitter.numParticles)},
            {"Engine.Emitter.TotalSpawnedParticles", Bits(emitter.totalSpawnedParticles)},
            {"Engine.Emitter.SpawnCountScale", Bits(emitter.spawnCountScale)},
            {"Emitter.Age", Bits(emitter.age)},
            {"Emitter.LocalSpace", emitter.localSpace ? ValueBoolTrue : 0u},
            {"Emitter.Determinism", emitter.determinism ? ValueBoolTrue : 0u},
            {"Emitter.OverrideGlobalSpawnCountScale", 0u},
            {"Emitter.RandomSeed", Bits(emitter.randomSeed)},
            {"Engine.Emitter.InstanceSeed", Bits(emitter.instanceSeed)},
            {"Emitter.SpawnGroup", Bits(emitter.spawnGroup)},
            {"Engine.ExecutionCount", Bits(emitter.executionCount)},
            {"Emitter.SpawnInterval", Bits(emitter.spawnInterval)},
            {"Emitter.InterpSpawnStartDt", Bits(emitter.interpStartDt)},
        };

        for (const Expect& expect : expects) {
            const PlumeEngineValue kind = Value(expect.name);
            CHECK(Scalar(value, kind, index, false) == expect.bits);
            CHECK(Scalar(value, kind, ValueNoEmitter, false) == 0u);
            CHECK(Scalar(value, kind, ValueEmitterCount, false) == 0u);
        }
    }

    // Engine.ExecutionCount는 시스템 단계에서 0이다.
    CHECK(Scalar(value, PlumeEngineValue::ExecutionCount, 0, true) == 0u);
    // 시뮬레이션 위치는 Owner 위치와 같다.
    for (uint32 component = 0; component < 3; ++component) {
        const PlumeEngineValueContext context{&value.frame, 0, false};
        CHECK(
            PlumeEngineValueBits(Value("Engine.Emitter.SimulationPosition"), context, component) ==
            PlumeEngineValueBits(Value("Engine.Owner.Position"), context, component));
    }
}

TEST(Plume_EngineValueOwnerTransform) {
    // Owner 값은 UE TickInstanceParameters_Concurrent와 같은 식이다: 행렬 여섯은 double 행렬을
    // float로 줄인 값(Rocks 수학 기대값과 bit), 축은 float 회전의 축, Transposed는 전치다.
    const ValueFrame value;
    const PlumeEngineFrame& frame = value.frame;
    const Quatd rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5).Value();
    const Transform transform(rotation, Vec3d(100.0, -200.0, 300.0), Vec3d(2.0, 3.0, 4.0));
    const Mat4d localToWorld = transform.ToMatrix();
    const Mat4d noScale = Transform(rotation, transform.translation, Vec3d::One()).ToMatrix();
    const Mat4d worldToLocal = localToWorld.TryInverse().Value();
    const Mat4d worldToLocalNoScale = noScale.TryInverse().Value();
    const PlumeEngineValueContext context{&frame, ValueNoEmitter, true};
    bool same = true;
    for (uint32 component = 0; component < ValueMatrixComponents; ++component) {
        const auto narrow = [&](const Mat4d& matrix) {
            return Bits(static_cast<float>(matrix.m[component]));
        };
        same = same && PlumeEngineValueBits(Value("Engine.Owner.SystemLocalToWorld"), context,
                                            component) == narrow(localToWorld);
        same = same && PlumeEngineValueBits(Value("Engine.Owner.SystemWorldToLocal"), context,
                                            component) == narrow(worldToLocal);
        same = same && PlumeEngineValueBits(Value("Engine.Owner.SystemLocalToWorldNoScale"),
                                            context, component) == narrow(noScale);
        same = same && PlumeEngineValueBits(Value("Engine.Owner.SystemWorldToLocalNoScale"),
                                            context, component) == narrow(worldToLocalNoScale);
        same = same && PlumeEngineValueBits(Value("Engine.Owner.SystemLocalToWorldTransposed"),
                                            context, component) ==
                           Bits(frame.ownerLocalToWorld.Transposed().m[component]);
        same = same && PlumeEngineValueBits(Value("Engine.Owner.SystemWorldToLocalTransposed"),
                                            context, component) ==
                           Bits(frame.ownerWorldToLocal.Transposed().m[component]);
    }

    CHECK(same);
    CHECK(PlumeEngineValueBits(Value("Engine.Owner.SystemLocalToWorld"), context,
                               ValueMatrixComponents) == 0u);
    const Quat rotationFloat(static_cast<float>(rotation.x), static_cast<float>(rotation.y),
                             static_cast<float>(rotation.z), static_cast<float>(rotation.w));
    const Vec3 axes[] = {rotationFloat.GetAxisX(), rotationFloat.GetAxisY(),
                         rotationFloat.GetAxisZ()};
    const PlumeEngineValue axisValues[] = {Value("Engine.Owner.SystemXAxis"),
                                           Value("Engine.Owner.SystemYAxis"),
                                           Value("Engine.Owner.SystemZAxis")};
    for (usize axis = 0; axis < 3; ++axis) {
        CHECK(PlumeEngineValueBits(axisValues[axis], context, 0) == Bits(axes[axis].x));
        CHECK(PlumeEngineValueBits(axisValues[axis], context, 1) == Bits(axes[axis].y));
        CHECK(PlumeEngineValueBits(axisValues[axis], context, 2) == Bits(axes[axis].z));
        CHECK(PlumeEngineValueBits(axisValues[axis], context, 3) == 0u);
    }

    CHECK(PlumeEngineValueBits(Value("Engine.Owner.Position"), context, 0) == Bits(100.0f));
    CHECK(PlumeEngineValueBits(Value("Engine.Owner.Position"), context, 1) == Bits(-200.0f));
    CHECK(PlumeEngineValueBits(Value("Engine.Owner.Scale"), context, 2) == Bits(4.0f));
    CHECK(PlumeEngineValueBits(Value("Engine.Owner.Rotation"), context, 3) ==
          Bits(rotationFloat.w));
    CHECK(PlumeEngineValueBits(Value("Engine.Owner.Velocity"), context, 1) == Bits(2.0f));
    CHECK(PlumeEngineValueBits(Value("Engine.Owner.LWCTile"), context, 2) == Bits(6.0f));

    // 세 축이 모두 거의 0이면 역행렬은 항등이다(UE FMatrix::Inverse — 행렬식이 0이 아니어도).
    PlumeEngineFrame tiny;
    PlumeSetEngineOwnerTransform(
        tiny, Transform(rotation, Vec3d(1.0, 2.0, 3.0), Vec3d(1.0e-9, 1.0e-9, 1.0e-9)));
    bool tinyIdentity = true;
    for (uint32 component = 0; component < ValueMatrixComponents; ++component) {
        tinyIdentity = tinyIdentity && Bits(tiny.ownerWorldToLocal.m[component]) ==
                                           Bits(Mat4::Identity().m[component]);
    }

    CHECK(tinyIdentity);
    CHECK(static_cast<bool>(Transform(rotation, Vec3d(1.0, 2.0, 3.0), Vec3d(1.0e-9, 1.0e-9, 1.0e-9))
                                .ToMatrix()
                                .TryInverse()));

    // 세 축 scale이 0이면 역행렬은 항등이다(UE FMatrix::Inverse).
    PlumeEngineFrame zero;
    PlumeSetEngineOwnerTransform(zero, Transform(rotation, Vec3d(1.0, 2.0, 3.0), Vec3d()));
    const Mat4 identity = Mat4::Identity();
    bool identityInverse = true;
    for (uint32 component = 0; component < ValueMatrixComponents; ++component) {
        identityInverse = identityInverse &&
                          Bits(zero.ownerWorldToLocal.m[component]) == Bits(identity.m[component]);
    }

    CHECK(identityInverse);
}

TEST(Plume_SimSeeds) {
    // 섞기·VM seed 식(PUD135).
    CHECK(PlumeSeedMix(3, 5) == PlumeVmHash(3u ^ PlumeVmHash(5u)));
    CHECK(PlumeSystemRunSeed(4, PlumeSystemRunUpdate) == PlumeSeedMix(4, PlumeSystemRunUpdate));
    const uint32 systemSeeds[] = {PlumeSystemRunSeed(4, PlumeSystemRunSpawn),
                                  PlumeSystemRunSeed(4, PlumeSystemRunUpdate),
                                  PlumeSystemRunSeed(4, PlumeSystemRunShortUpdate),
                                  PlumeSystemRunSeed(5, PlumeSystemRunUpdate)};
    for (usize a = 0; a < 4; ++a) {
        for (usize b = a + 1; b < 4; ++b) {
            CHECK(systemSeeds[a] != systemSeeds[b]);
        }
    }

    CHECK(PlumeParticleSpawnRun(0) == 1u);
    CHECK(PlumeParticleRunSeed(7, 8, 1, PlumeParticleRunUpdate) ==
          PlumeSeedMix(7u, PlumeSeedMix(8u, PlumeSeedMix(1u, PlumeParticleRunUpdate))));
    const uint32 particleSeeds[] = {PlumeParticleRunSeed(7, 8, 1, PlumeParticleRunUpdate),
                                    PlumeParticleRunSeed(7, 8, 1, PlumeParticleSpawnRun(0)),
                                    PlumeParticleRunSeed(7, 8, 1, PlumeParticleSpawnRun(1)),
                                    PlumeParticleRunSeed(7, 8, 2, PlumeParticleRunUpdate),
                                    PlumeParticleRunSeed(9, 8, 1, PlumeParticleRunUpdate),
                                    PlumeParticleRunSeed(7, 6, 1, PlumeParticleRunUpdate)};
    for (usize a = 0; a < 6; ++a) {
        for (usize b = a + 1; b < 6; ++b) {
            CHECK(particleSeeds[a] != particleSeeds[b]);
        }
    }

    // offset은 int32 wrap이다.
    CHECK(PlumeSeedWithOffset(5, ValueSeedOffset) == 16);
    CHECK(PlumeSeedWithOffset(0x7FFFFFFF, 1) == static_cast<int32>(0x80000000u));

    // 호스트 난수: RandomStream(seed, 0)의 NextUInt32() & 0x7FFFFFFF, 같은 seed면 같은 값.
    RandomStream reference(ValueHostSeed, PlumeHostRandomStream);
    RandomStream host(ValueHostSeed, PlumeHostRandomStream);
    bool nonNegative = true;
    for (int32 index = 0; index < 64; ++index) {
        const int32 expected = static_cast<int32>(reference.NextUInt32() & 0x7FFFFFFFu);
        const int32 drawn = PlumeHostRandom(host);
        nonNegative = nonNegative && drawn >= 0 && drawn == expected;
    }

    CHECK(nonNegative);

    // 뽑는 차례: 이미터 slot 차례로 InstanceSeed → 인스턴스 시드(비결정일 때).
    const PlumeEmitterSimSettings emitters[] = {PlumeEmitterSimSettings{},
                                                PlumeEmitterSimSettings{}};
    PlumeSystemSimSettings settings;
    settings.emitters = emitters;
    settings.randomSeed = ValueSystemSeed;
    RandomStream expectedStream(ValueHostSeed, PlumeHostRandomStream);
    const int32 first = PlumeHostRandom(expectedStream);
    const int32 second = PlumeHostRandom(expectedStream);
    const int32 instanceDraw = PlumeHostRandom(expectedStream);
    const int32 afterDraw = PlumeHostRandom(expectedStream);

    int32 seeds[2] = {};
    RandomStream stream(ValueHostSeed, PlumeHostRandomStream);
    CHECK(PlumeDrawInstanceSeeds(settings, stream, Span<int32>(seeds, 2), true) == instanceDraw);
    CHECK(seeds[0] == first);
    CHECK(seeds[1] == second);

    // 결정성이면 인스턴스 시드는 randomSeed이고 stream은 이미터 수만큼만 소비한다.
    settings.determinism = true;
    RandomStream deterministic(ValueHostSeed, PlumeHostRandomStream);
    CHECK(PlumeDrawInstanceSeeds(settings, deterministic, Span<int32>(seeds, 2), true) ==
          ValueSystemSeed);
    CHECK(seeds[0] == first);
    CHECK(PlumeHostRandom(deterministic) == instanceDraw);
    CHECK(afterDraw != instanceDraw);

    // 활성 이미터가 없으면(UE: 곧바로 Complete) 인스턴스 시드를 뽑지 않는다.
    settings.determinism = false;
    RandomStream inactive(ValueHostSeed, PlumeHostRandomStream);
    CHECK(PlumeDrawInstanceSeeds(settings, inactive, Span<int32>(seeds, 2), false) ==
          ValueSystemSeed);
    CHECK(PlumeHostRandom(inactive) == instanceDraw);
}

TEST(Plume_SimSeedsEvents) {
    // 이벤트 run 번호(8.21.5절): 위 두 bit가 처리기 생성 10·처리기 실행 11이고 아래는 Mix(handler,
    // row) & 0x3FFFFFFF다(갱신·일반 생성 run은 bit31 0).
    for (uint32 row = 0; row < ValueEventRows; ++row) {
        const uint32 spawn = PlumeParticleEventSpawnRun(ValueEventHandler, row);
        const uint32 run = PlumeParticleEventRun(ValueEventHandler, row);
        CHECK((spawn & ValueRunKindMask) == ValueEventSpawnKind);
        CHECK((run & ValueRunKindMask) == ValueEventRunKind);
        CHECK((spawn & ValueRunHashMask) ==
              (PlumeSeedMix(ValueEventHandler, row) & ValueRunHashMask));
        CHECK((run & ValueRunHashMask) == (spawn & ValueRunHashMask));
    }

    // 생성 수(PUD158): 식 그대로, [min, max] 안, 같은 입력은 같은 값, 범위의 모든 값이 나온다,
    // min == max면 그 값이다.
    const uint32 h =
        PlumeSeedMix(static_cast<uint32>(ValueEventInstanceSeed),
                     PlumeSeedMix(static_cast<uint32>(ValueEventEmitterSeed),
                                  PlumeSeedMix(ValueEventTick,
                                               PlumeSeedMix(PlumeEventSpawnNumberTag,
                                                            PlumeSeedMix(ValueEventHandler, 0)))));
    const int32 span = ValueEventMax - ValueEventMin + 1;
    const int32 expected =
        ValueEventMin + static_cast<int32>((static_cast<uint64>(h) * static_cast<uint64>(span)) >>
                                           ValueSpawnScaleShift);
    CHECK(PlumeEventSpawnNumber(ValueEventInstanceSeed, ValueEventEmitterSeed, ValueEventTick,
                                ValueEventHandler, 0, ValueEventMin, ValueEventMax) == expected);
    bool seen[ValueEventMax + 1] = {};
    for (uint32 row = 0; row < ValueEventRows; ++row) {
        const int32 count =
            PlumeEventSpawnNumber(ValueEventInstanceSeed, ValueEventEmitterSeed, ValueEventTick,
                                  ValueEventHandler, row, ValueEventMin, ValueEventMax);
        REQUIRE(count >= ValueEventMin);
        REQUIRE(count <= ValueEventMax);
        seen[count] = true;
        CHECK(count == PlumeEventSpawnNumber(ValueEventInstanceSeed, ValueEventEmitterSeed,
                                             ValueEventTick, ValueEventHandler, row, ValueEventMin,
                                             ValueEventMax));
        CHECK(PlumeEventSpawnNumber(ValueEventInstanceSeed, ValueEventEmitterSeed, ValueEventTick,
                                    ValueEventHandler, row, ValueEventMax,
                                    ValueEventMax) == ValueEventMax);
    }

    for (int32 count = ValueEventMin; count <= ValueEventMax; ++count) {
        CHECK(seen[count]);
    }

    // 입력 하나만 달라도(인스턴스 시드·이미터 시드·tick·처리기) 행 열 전체가 같지는 않다.
    const int32 base[] = {ValueEventInstanceSeed, ValueEventEmitterSeed,
                          static_cast<int32>(ValueEventTick),
                          static_cast<int32>(ValueEventHandler)};
    for (usize changed = 0; changed < ValueEventInputCount; ++changed) {
        int32 inputs[ValueEventInputCount] = {base[0], base[1], base[2], base[3]};
        ++inputs[changed];
        bool differs = false;
        for (uint32 row = 0; row < ValueEventRows && !differs; ++row) {
            differs = PlumeEventSpawnNumber(inputs[0], inputs[1], static_cast<uint32>(inputs[2]),
                                            static_cast<uint32>(inputs[3]), row, ValueEventMin,
                                            ValueEventMax) !=
                      PlumeEventSpawnNumber(base[0], base[1], static_cast<uint32>(base[2]),
                                            static_cast<uint32>(base[3]), row, ValueEventMin,
                                            ValueEventMax);
        }

        CHECK(differs);
    }
}

} // namespace plume_engine_value_tests_file
