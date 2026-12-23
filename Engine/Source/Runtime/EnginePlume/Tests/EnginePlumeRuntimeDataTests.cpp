#include <Core/Diagnostics/LogSystem.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeSystemBatch.h>
#include <TestSupport/Test.h>

#include "EnginePlumeTestSupport.h"

// PU5h2 자산 → 실행 설정 변환 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.4·8.22.11절, 시험 목록 8.22.10절 변환): 필드마다 값,
// warmup 저장 값, LWC 프로젝트 값, 잘못된 경계·실행 값, 판 없음·이미터 수 다름, User 저장 형식
// 오류, Dynamic 경계 이미터 경고 한 번을 본다.
namespace engine_plume_runtime_data_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr int32 FieldSystemSeed = 77;
constexpr int32 FieldWarmupCount = 3;
constexpr float FieldWarmupDelta = 0.125f;
constexpr float FieldFixedTick = 0.0f;
constexpr int32 FieldEmitterSeed = 5;
constexpr int32 FieldPreAllocation = 64;
constexpr double SystemBoundsMin = -1.0;
constexpr double SystemBoundsMax = 2.0;
constexpr double EmitterBoundsExtent = 3.0;
constexpr int32 UserStateValue = 0;
constexpr int32 BadWarmupCount = -1;
constexpr StringView UnknownTypeName = "no_such_plume_type";
constexpr uint8 ShortValue[] = {1, 2};
constexpr usize UserCount = 2;
constexpr const char* DynamicWarning =
    "Plume system {System} has {Count} dynamic bounds emitters without renderer bounds "
    "calculators; their bounds stay invalid";
constexpr const char* SystemBoundsError =
    "Plume system {System} fixed bounds are not finite or min > max";
constexpr const char* EmitterBoundsError =
    "Plume system {System} emitter slot {Slot} fixed bounds are not finite or min > max";
constexpr const char* MissingVersionError =
    "Plume system {System} emitter slot {Slot} version was not found in its emitter";

Box<double> MakeBox(double minValue, double maxValue) noexcept {
    return Box<double>(Vec3d::Splat(minValue), Vec3d::Splat(maxValue));
}

uint32 ErrorCount(BatchLogs& logs, const char* text) noexcept {
    (void)logs.logs.Pump();
    return logs.capture.Count(LogLevel::Error, text);
}

// 시스템·이미터 필드가 설정 칸으로 간다(이름·initialOwnerVelocityFromActor 거짓·fixedTick 0 포함).
TEST(EnginePlume_RuntimeDataFields) {
    RuntimeSource source;
    source.system.randomSeed = FieldSystemSeed;
    source.system.fixedBounds = MakeBox(SystemBoundsMin, SystemBoundsMax);
    source.system.fixedTick = FieldFixedTick;
    source.system.warmup.tickCount = FieldWarmupCount;
    source.system.warmup.tickDelta = FieldWarmupDelta;
    source.system.initialOwnerVelocityFromActor = false;
    source.system.lwcTileUpdateMode = PlumeLwcTileUpdateMode::ResetSimulation;
    source.system.requireCurrentFrameData = false;
    source.versionA.localSpace = true;
    source.versionA.determinism = true;
    source.versionA.randomSeed = FieldEmitterSeed;
    source.versionA.allocation = ParticleAllocationMode::FixedCount;
    source.versionA.preAllocationCount = FieldPreAllocation;
    source.versionA.boundsMode = PlumeBoundsMode::Fixed;
    source.versionA.fixedBounds = MakeBox(-EmitterBoundsExtent, EmitterBoundsExtent);
    PlumeSystemRuntimeInput input = source.Input();
    input.projectSupportLargeWorld = false;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    const PlumeSystemSimSettings& settings = data.settings;
    CHECK(data.name.View() == "Hand");
    CHECK(settings.name == "Hand");
    CHECK(settings.compiled == &data.compiled);
    CHECK(data.compiled.emitters.Size() == 1);
    CHECK(settings.determinism);
    CHECK(settings.randomSeed == FieldSystemSeed);
    CHECK(settings.fixedBounds.valid);
    CHECK(settings.fixedBounds.min == Vec3d::Splat(SystemBoundsMin));
    CHECK(settings.fixedBounds.max == Vec3d::Splat(SystemBoundsMax));
    REQUIRE(settings.fixedTick.HasValue());
    CHECK(settings.fixedTick.Value() == FieldFixedTick);
    CHECK(settings.warmupTickCount == FieldWarmupCount);
    CHECK(settings.warmupTickDelta == FieldWarmupDelta);
    CHECK(!settings.initialOwnerVelocityFromActor);
    CHECK(!settings.supportLargeWorld);
    CHECK(settings.lwcTileUpdateMode == PlumeLwcTileUpdateMode::ResetSimulation);
    CHECK(!data.requireCurrentFrameData);
    CHECK(settings.tickGroup == 0);
    REQUIRE(settings.emitters.Size() == 1);
    const PlumeEmitterSimSettings& emitter = settings.emitters[0];
    CHECK(emitter.simTarget == PlumeSimTarget::Cpu);
    CHECK(emitter.localSpace);
    CHECK(emitter.determinism);
    CHECK(emitter.randomSeed == FieldEmitterSeed);
    CHECK(emitter.interpolatedSpawn == PlumeInterpolatedSpawnMode::NoInterpolation);
    CHECK(emitter.allocation == ParticleAllocationMode::FixedCount);
    CHECK(emitter.preAllocationCount == FieldPreAllocation);
    CHECK(emitter.estimate == nullptr);
    CHECK(emitter.boundsMode == PlumeBoundsMode::Fixed);
    CHECK(emitter.fixedBounds.valid);
    CHECK(emitter.fixedBounds.min == Vec3d::Splat(-EmitterBoundsExtent));
    CHECK(emitter.fixedBounds.max == Vec3d::Splat(EmitterBoundsExtent));
    CHECK(emitter.boundsCalculators.IsEmpty());
    REQUIRE(settings.userParameters.Size() == UserCount);
    CHECK(settings.userParameters[0].name == "User.State");
    CHECK(settings.userParameters[0].type == PlumeTypes::Int);
    CHECK(BytesAre(settings.userParameters[0].value, UserStateValue));
    CHECK(settings.userParameters[1].name == "User.EmitterState");
    CHECK(BytesAre(settings.userParameters[1].value, UserStateValue));
    // 바꾼 설정으로 묶음을 만들 수 있다(estimate 없이 — 추정 0).
    CHECK(PlumeSystemBatch::Create(settings));
}

// 기본값이 아닌 실행 대상·보간 생성 모드도 판 값 그대로 간다(묶음 생성 검사는 Plume 몫이라 만들지
// 않는다 — 보간 모드는 컴파일 결과 역할과 맞아야 한다).
TEST(EnginePlume_RuntimeDataTargetAndSpawnMode) {
    RuntimeSource source;
    source.versionA.simTarget = PlumeSimTarget::Gpu;
    source.versionA.interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
    auto made = source.TryMake();
    REQUIRE(made);
    REQUIRE(made.Value()->settings.emitters.Size() == 1);
    const PlumeEmitterSimSettings& emitter = made.Value()->settings.emitters[0];
    CHECK(emitter.simTarget == PlumeSimTarget::Gpu);
    CHECK(emitter.interpolatedSpawn == PlumeInterpolatedSpawnMode::Interpolation);
}

// 자산 override가 없으면 프로젝트 tile 모드이고, 큰 World는 자산 ∧ 프로젝트다.
TEST(EnginePlume_RuntimeDataLwcProjectValues) {
    RuntimeSource source;
    PlumeSystemRuntimeInput input = source.Input();
    input.projectLwcTileUpdateMode = PlumeLwcTileUpdateMode::RebaseOrResetSimulation;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    CHECK(made.Value()->settings.supportLargeWorld);
    CHECK(made.Value()->settings.lwcTileUpdateMode ==
          PlumeLwcTileUpdateMode::RebaseOrResetSimulation);
    CHECK(made.Value()->requireCurrentFrameData);
    CHECK(!made.Value()->settings.fixedTick.HasValue());
    CHECK(!made.Value()->settings.fixedBounds.valid);

    source.system.supportLargeWorld = false;
    auto off = source.TryMake();
    REQUIRE(off);
    CHECK(!off.Value()->settings.supportLargeWorld);
}

// 시스템·이미터 고정 경계가 min > max·비유한이면 InvalidArgument와 Error 로그 하나다.
TEST(EnginePlume_RuntimeDataBadBounds) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeSource source;
    source.system.fixedBounds = MakeBox(SystemBoundsMax, SystemBoundsMin);
    auto system = source.TryMake();
    REQUIRE(!system);
    CHECK(system.Error() == ErrorCode::InvalidArgument);
    CHECK(ErrorCount(logs, SystemBoundsError) == 1);

    source.system.fixedBounds.Reset();
    source.versionA.fixedBounds =
        MakeBox(platform::PlatformMath::QuietNaN<double>(), EmitterBoundsExtent);
    auto emitter = source.TryMake();
    REQUIRE(!emitter);
    CHECK(emitter.Error() == ErrorCode::InvalidArgument);
    CHECK(ErrorCount(logs, EmitterBoundsError) == 1);
}

// 실행 값 오류(warmup 수 음수·fixedTick 비유한)와 입력 없음은 InvalidArgument다.
TEST(EnginePlume_RuntimeDataTimingErrors) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeSource source;
    source.system.warmup.tickCount = BadWarmupCount;
    auto warmup = source.TryMake();
    REQUIRE(!warmup);
    CHECK(warmup.Error() == ErrorCode::InvalidArgument);

    source.system.warmup.tickCount = 0;
    source.system.fixedTick = platform::PlatformMath::QuietNaN<float>();
    auto tick = source.TryMake();
    REQUIRE(!tick);
    CHECK(tick.Error() == ErrorCode::InvalidArgument);

    source.system.fixedTick.Reset();
    PlumeSystemRuntimeInput input = source.Input();
    input.system = nullptr;
    auto missing = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::InvalidArgument);
    input = source.Input();
    input.names = nullptr;
    auto noNames = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(!noNames);
    CHECK(noNames.Error() == ErrorCode::InvalidArgument);
}

// 판을 못 찾음(nullptr)·판 수와 컴파일 결과 이미터 수가 다름은 CorruptData다.
TEST(EnginePlume_RuntimeDataVersionErrors) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeSource source;
    PlumeSystemRuntimeInput input = source.Input();
    const PlumeEmitterVersion* missing[] = {nullptr};
    input.emitterVersions = Span<const PlumeEmitterVersion* const>(missing);
    auto notFound = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(!notFound);
    CHECK(notFound.Error() == ErrorCode::CorruptData);
    CHECK(ErrorCount(logs, MissingVersionError) == 1);

    const PlumeEmitterVersion* two[] = {&source.versionA, &source.versionB};
    input.emitterVersions = Span<const PlumeEmitterVersion* const>(two);
    auto counts = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(!counts);
    CHECK(counts.Error() == ErrorCode::CorruptData);
}

// User 저장 형식 오류는 LoadPlumeParameters와 같은 코드다(모르는 타입 NotFound, 크기 CorruptData,
// 중복 AlreadyExists).
TEST(EnginePlume_RuntimeDataUserErrors) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    {
        RuntimeSource source;
        source.AddUser("User.Odd", UnknownTypeName, Span<const uint8>(ShortValue));
        auto made = source.TryMake();
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::NotFound);
    }

    {
        RuntimeSource source;
        source.AddUser("User.Short", PlumeTypeRegistry::Name(PlumeTypes::Int),
                       Span<const uint8>(ShortValue));
        auto made = source.TryMake();
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::CorruptData);
    }

    {
        RuntimeSource source;
        source.AddUserInt("User.State", UserStateValue);
        auto made = source.TryMake();
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::AlreadyExists);
    }
}

// 렌더러 경계 계산 없는 Dynamic 경계 이미터는 공유 값을 만들 때 경고 한 번이다(PU6 전).
TEST(EnginePlume_RuntimeDataDynamicBoundsWarning) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    RuntimeSource source;
    source.versionA.boundsMode = PlumeBoundsMode::Fixed;
    REQUIRE(source.TryMake());
    CHECK(logs.Count(DynamicWarning) == 0);

    source.versionA.boundsMode = PlumeBoundsMode::Dynamic;
    REQUIRE(source.TryMake());
    CHECK(logs.Count(DynamicWarning) == 1);
}

} // namespace engine_plume_runtime_data_tests_file
