#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/RandomStream.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include "EnginePlumeTestSupport.h"

// PU5h2 자산 → 실행 설정 변환 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.4·8.22.11절, 시험 목록 8.22.10절 변환): 필드마다 값,
// warmup 저장 값, LWC 프로젝트 값, 잘못된 경계·실행 값, 판 없음·이미터 수 다름, User 저장 형식
// 오류, Dynamic 경계 이미터 경고 한 번을 본다. PU6a 렌더러 풀기(경계 서술·Sprite layout —
// 10.12.5절)도 본다.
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
// 손 조립 입자 layout(Age·EmitterAge·Noise 다음)의 Particles.Position float 열이다.
constexpr uint32 SpritePositionColumn = 3;
constexpr const char* DynamicWarning =
    "Plume system {System} has {Count} dynamic bounds emitters whose enabled renderers "
    "give no bounds calculators; their bounds stay invalid";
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

// 켜진 렌더러의 경계 서술이 Dynamic 이미터 설정에 가고(꺼진 렌더러·Emitter 소스 모드는 없음),
// 켜진 Sprite 렌더러는 layout을 갖는다. 켜진 렌더러가 서술을 내지 않는 Dynamic 이미터만 경고다.
TEST(EnginePlume_RuntimeDataSpriteRenderers) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    HandOptions options;
    options.positions = true;
    options.secondEmitter = true;
    RuntimeSource source(options);
    PlumeSpriteRendererProperties sprite(TestAllocator());
    REQUIRE(PlumeSetBindingName(sprite.rendererVisibilityTagBinding, "Particles.Tag",
                                PlumeRendererSourceMode::Particles, "A"));
    PlumeSpriteRendererProperties off(TestAllocator());
    off.enabled = false;
    PlumeSpriteRendererProperties emitterSource(TestAllocator());
    emitterSource.sourceMode = PlumeRendererSourceMode::Emitter;
    const PlumeRendererProperties* rendererA[] = {&sprite, &off, &emitterSource};
    const PlumeRendererProperties* rendererB[] = {&off};
    PlumeSlotRenderers slots[2];
    slots[0].renderers = rendererA;
    slots[1].renderers = rendererB;
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers = slots;
    input.renderDefaults.preciseMotionVectors = false;
    auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.settings.emitters.Size() == 2);
    REQUIRE(data.settings.emitters[0].boundsCalculators.Size() == 1);
    CHECK(data.settings.emitters[0].boundsCalculators[0].kind == PlumeBoundsCalculatorKind::Sprite);
    CHECK(data.settings.emitters[1].boundsCalculators.IsEmpty());
    CHECK(logs.Count(DynamicWarning) == 1);

    REQUIRE(data.spriteRenderers.Size() == 2);
    const PlumeRuntimeSpriteRenderer& first = data.spriteRenderers[0];
    CHECK(first.emitter == 0 && first.renderer == 0 && first.sortOrderHint == 0);
    const PlumeSpriteLayout& layout = first.layout;
    CHECK(layout.Column(PlumeSpriteLayoutSlot::Position).column == SpritePositionColumn);
    CHECK(layout.Column(PlumeSpriteLayoutSlot::CustomSorting).column == 0);
    CHECK(!layout.Column(PlumeSpriteLayoutSlot::Color).Found());
    CHECK(layout.VisibilityTagColumn() == 0);
    CHECK(!layout.PreciseMotionVectors());
    // Emitter 소스 모드의 암시 binding은 입자 열이 아니라 이미터 이름이다(값 읽기는 PU6c).
    const PlumeRuntimeSpriteRenderer& second = data.spriteRenderers[1];
    CHECK(second.emitter == 0 && second.renderer == 2);
    CHECK(!second.layout.Column(PlumeSpriteLayoutSlot::Position).Found());
    REQUIRE(second.layout.ParameterBindings().Size() == PlumeSpriteLayoutDefaultSlotCount);
    CHECK(second.layout.ParameterBindings()[0].name.View() == "A.Position");

    // 이미터 하나에 켜진 Sprite가 있으면 경고가 없다.
    RuntimeSource single;
    const PlumeRendererProperties* only[] = {&sprite};
    PlumeSlotRenderers onlySlot[1];
    onlySlot[0].renderers = only;
    PlumeSystemRuntimeInput singleInput = single.Input();
    singleInput.emitterRenderers = onlySlot;
    REQUIRE(MakePlumeSystemRuntimeData(single.Compiled(), singleInput, TestAllocator()));
    CHECK(logs.Count(DynamicWarning) == 1);
}

// 켜진 Sprite가 있는 Dynamic 이미터는 실행 설정만으로 묶음을 돌려도 경계가 유효하다(입자 점을
// 포함). 렌더러가 없으면 같은 입자에도 경계가 무효로 남는다.
TEST(EnginePlume_RuntimeDataSpriteBoundsValid) {
    constexpr int32 SpawnCount = 3;
    constexpr float FrameSeconds = 0.25f;
    HandOptions options;
    options.spawnInfo = true;
    options.positions = true;
    options.lifetime = 100.0f;
    PlumeSpriteRendererProperties sprite(TestAllocator());
    const PlumeRendererProperties* only[] = {&sprite};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = only;
    for (const bool withSprite : {true, false}) {
        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        RuntimeSource source(options);
        PlumeSystemRuntimeInput input = source.Input();
        if (withSprite) {
            input.emitterRenderers = slots;
        }

        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(made);
        CHECK(logs.Count(DynamicWarning) == (withSprite ? 0 : 1));
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(made.Value()->settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        REQUIRE(static_cast<bool>(instance->Users().SetInt("User.SpawnCount", SpawnCount)));
        float time = 0.0f;
        Tick(*batch, FrameSeconds, time);
        REQUIRE(instance->Emitter(0).NumParticles() == SpawnCount);
        const PlumeBounds& bounds = instance->Emitter(0).Bounds();
        CHECK(bounds.valid == withSprite);
        CHECK(instance->Emitter(0).BoundsDynamic() == withSprite);
        if (withSprite) {
            for (usize axis = 0; axis < HandPositionComponents; ++axis) {
                const double point = static_cast<double>(HandPosition[axis]);
                CHECK(bounds.min[axis] < point);
                CHECK(bounds.max[axis] > point);
            }
        }
    }
}

// 렌더러 목록 수가 slot 수와 다르거나 null이 있으면 InvalidArgument다.
TEST(EnginePlume_RuntimeDataRendererListErrors) {
    HandOptions options;
    options.secondEmitter = true;
    PlumeSpriteRendererProperties sprite(TestAllocator());
    const PlumeRendererProperties* one[] = {&sprite};
    const PlumeRendererProperties* none[] = {nullptr};
    {
        RuntimeSource source(options);
        PlumeSlotRenderers slots[1];
        slots[0].renderers = one;
        PlumeSystemRuntimeInput input = source.Input();
        input.emitterRenderers = slots;
        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }

    {
        RuntimeSource source(options);
        PlumeSlotRenderers slots[2];
        slots[0].renderers = one;
        slots[1].renderers = none;
        PlumeSystemRuntimeInput input = source.Input();
        input.emitterRenderers = slots;
        auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace engine_plume_runtime_data_tests_file
