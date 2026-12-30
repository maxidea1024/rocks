#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <EnginePlume/EffectTickBehavior.generated.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Platform/PlatformMath.h>
#include <World/TickScheduler.generated.h>

#include "EnginePlumeEffectFixture.h"

// PU5h3c 실효 phase 다시 계산·시간·경계 API 시험이다(Docs/Design/Plume/08-Simulation/
// 08.23-Pu5h3cPhaseSoloTime.ko.md): SetTickBehavior·리플렉션 쓰기·부착·떼기의 phase, phaseOf 없는
// 소유자, 나이 setter·seek, 전진, 시스템·이미터 고정 경계, 시드 offset, subsystem 낡은 handle.
namespace engine_plume_effect_time_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr double BoundsExtent = 50.0;
// 고정 경계 max.x(BoundsExtent)를 넘는 min.x다(min > max — 무효 경계).
constexpr double BeyondBoundsMin = BoundsExtent * 2.0;
constexpr int32 AdvanceTicks = 30;
constexpr float AdvanceDelta = 1.0f / 30.0f;
constexpr float AdvanceSeconds = 0.5f;
constexpr float AdvanceByTimeDelta = 0.1f;
constexpr float AdvanceTolerance = 1.0e-4f;
constexpr float TinyDelta = 1.0e-9f;
constexpr float SeekTarget = 1.0f;
// 1/32은 이진 float로 정확해 32 step이 SeekTarget에 정확히 닿는다.
constexpr float ExactSeekDelta = 1.0f / 32.0f;
constexpr float SeekTolerance = 1.0e-6f;
constexpr float NoAge = 0.0f;
constexpr float ZeroSeekDelta = 0.0f;
constexpr float NormalDilation = 1.0f;
constexpr float NegativeDilation = -1.0f;
constexpr float FixedTickSeconds = 1.0f / 30.0f;
constexpr float HalfStep = 0.5f;
constexpr uint32 RunFrames = 6;
constexpr float NoSeekLimit = 0.0f;
constexpr int32 SeedOffset = 5;
constexpr int32 SpawnPerTick = 3;
constexpr const char* ShortSpawnCountName = "SpawnCount";
constexpr const char* EmitterA = "A";
constexpr const char* LowerEmitterA = "a";
constexpr const char* MissingEmitter = "Missing";
constexpr const char* TickBehaviorPath = "tickBehavior";
constexpr const char* TickPhasePath = "tickSettings.phase";
constexpr const char* BoundsMinXPath = "fixedBounds.min.x";
constexpr const char* BoundsWarning =
    "Effect fixed bounds were not used ({Error}): they are not finite or min > max";
constexpr const char* MissingEmitterWarning =
    "Effect emitter bounds of {Emitter} were not applied: {System} has no such emitter";
const float QuietNaN = platform::PlatformMath::QuietNaN<float>();

Box<double> CenteredBox(double extent) noexcept {
    return Box<double>{Vec3d(-extent, -extent, -extent), Vec3d(extent, extent, extent)};
}

bool SameBounds(const PlumeBounds& bounds, const Box<double>& box) noexcept {
    return bounds.valid && bounds.min == box.min && bounds.max == box.max;
}

// 리플렉션 쓰기의 enum 값이다(값 타입 id가 있어야 한다).
template <class EnumType>
FieldValue EnumValue(Allocator& allocator, EnumType value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Enum;
    field.type = GeneratedType<EnumType>::Id();
    field.signedInteger = static_cast<int64>(value);
    return field;
}

bool SameBounds(const PlumeBounds& bounds, const PlumeBounds& other) noexcept {
    return bounds.valid == other.valid &&
           (!bounds.valid || (bounds.min == other.min && bounds.max == other.max));
}

// SetTickBehavior는 도는 효과의 phase를 바꾼다: 첫 프레임 전에는 늦어지기가 바로 옮기고, 빨라지기는
// 다음 프레임 처음에 옮긴다. 리플렉션 쓰기도 같은 길이다(PUD190).
TEST(EnginePlume_EffectTickBehaviorMoves) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    const PlumeEffectHandle effect = fixture.EffectOf(component);
    REQUIRE(fixture.plume->PlacedPhase(effect).Value() == PlumePrePhysicsPhase);
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SetTickBehavior(EffectTickBehavior::ForceLast));
        CHECK(value.GetTickBehavior() == EffectTickBehavior::ForceLast);
    }));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePreRenderPhase);
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SetTickBehavior(EffectTickBehavior::ForceFirst));
    }));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePrePhysicsPhase);
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePrePhysicsPhase);
    // Details·undo와 같은 리플렉션 쓰기다. 늦어지기라 다음 프레임 처음에 옮긴다(이미 지난 phase).
    REQUIRE(fixture.WritePath(component, TickBehaviorPath,
                              EnumValue(fixture.allocator, EffectTickBehavior::ForceLast)));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePreRenderPhase);
}

// 부착은 phase를 다시 계산하고, 부모 tick 단계를 바꾸거나 떼면 다음 프레임 처음에 옮긴다(PUD183·
// PUD185).
TEST(EnginePlume_EffectAttachRecalculatesPhase) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<EffectFixtureActor>();
    REQUIRE(actor);
    auto parent = world.AddComponent<EffectFixtureParent>(actor.Value());
    REQUIRE(parent);
    auto added = world.AddComponent<EffectComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle component = added.Value();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept { (void)value.Detach(); }));
    REQUIRE(fixture.Load(component, fixture.data));
    const PlumeEffectHandle effect = fixture.EffectOf(component);
    REQUIRE(fixture.plume->EffectPhase(effect).Value() == PlumePrePhysicsPhase);
    REQUIRE(fixture.Tick());
    REQUIRE(world.SetTickPhase(parent.Value(), TickPhase::PreRender));
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.AttachTo(parent.Value()));
    }));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePreRenderPhase);
    // 부모 단계를 바꾸면 다음 프레임 처음의 다시 계산이 본다.
    REQUIRE(world.SetTickPhase(parent.Value(), TickPhase::PrePhysics));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePostPhysicsPhase);
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePostPhysicsPhase);
    // 떼기는 알림 hook이 없어 다음 프레임 처음에 PrePhysics가 된다.
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept { CHECK(value.Detach()); }));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePostPhysicsPhase);
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePrePhysicsPhase);
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePrePhysicsPhase);
}

// UseComponentTickGroup은 컴포넌트 주 tick 단계 설정을 따른다(Physics면 PostPhysics — 효과
// 컴포넌트는 주 tick을 쓰지 않으므로 설정 값만 바꾼다). 단계 바꾸기는 알림 hook이 없어 다음 프레임
// 처음에 옮긴다(PUD183).
TEST(EnginePlume_EffectUseComponentTickGroup) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    const PlumeEffectHandle effect = fixture.EffectOf(component);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.WritePath(component, TickPhasePath,
                              EnumValue(fixture.allocator, TickPhase::PreRender)));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SetTickBehavior(EffectTickBehavior::UseComponentTickGroup));
    }));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.WritePath(component, TickPhasePath,
                              EnumValue(fixture.allocator, TickPhase::Physics)));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePostPhysicsPhase);
    CHECK(fixture.plume->PlacedPhase(effect).Value() == PlumePostPhysicsPhase);
    // UsePrerequisites로 돌아가면 부모가 없어 PrePhysics다.
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SetTickBehavior(EffectTickBehavior::UsePrerequisites));
    }));
    CHECK(fixture.plume->EffectPhase(effect).Value() == PlumePrePhysicsPhase);
}

// phaseOf 없는 소유자의 효과는 프레임 처음에 다시 계산하지 않는다.
TEST(EnginePlume_EffectPhaseWithoutPhaseOf) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    PlumeEffectOwner owner;
    auto added = fixture.plume->AddEffect(fixture.data, PlumeLateUpdatePhase, owner,
                                          PlumeInstanceSimSettings{});
    REQUIRE(added);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->EffectPhase(added.Value()).Value() == PlumeLateUpdatePhase);
    CHECK(fixture.plume->PlacedPhase(added.Value()).Value() == PlumeLateUpdatePhase);
}

// 나이 setter는 값을 먼저 검사한다(오류면 필드 그대로). SetDesiredAge는 seek가 아니다.
TEST(EnginePlume_EffectAgeSetterValidation) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SetDesiredAge(QuietNaN).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SeekToDesiredAge(QuietNaN).Error() == ErrorCode::InvalidArgument);
        CHECK(value.desiredAge == NoAge);
        CHECK(!value.IsSeeking());
        CHECK(value.SetSeekDelta(ZeroSeekDelta).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetSeekDelta(-AdvanceDelta).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetSeekDelta(QuietNaN).Error() == ErrorCode::InvalidArgument);
        CHECK(value.seekDelta == PlumeDefaultSeekDelta);
        CHECK(value.SetMaxSimTime(QuietNaN).Error() == ErrorCode::InvalidArgument);
        CHECK(value.maxSimTime == PlumeDefaultMaxSimTime);
        CHECK(value.SetCustomTimeDilation(NegativeDilation).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetCustomTimeDilation(QuietNaN).Error() == ErrorCode::InvalidArgument);
        CHECK(value.GetCustomTimeDilation() == NormalDilation);
        CHECK(value.SeekToDesiredAge(SeekTarget));
        CHECK(value.IsSeeking());
        CHECK(value.SetDesiredAge(SeekTarget));
        CHECK(!value.IsSeeking());
        CHECK(value.SetSeekDelta(AdvanceDelta));
        CHECK(value.seekDelta == AdvanceDelta);
        CHECK(value.SetMaxSimTime(NoSeekLimit));
        value.SetLockDesiredAgeToSeekDelta(false);
        CHECK(!value.lockDesiredAgeToSeekDelta);
        value.SetCanRenderWhileSeeking(false);
        CHECK(!value.canRenderWhileSeeking);
        value.SetAgeUpdateMode(PlumeAgeUpdateMode::DesiredAgeNoSeek);
        CHECK(value.ageUpdateMode == PlumeAgeUpdateMode::DesiredAgeNoSeek);
    }));
}

// DesiredAge 방식 solo 효과는 SeekToDesiredAge의 나이로 가고, seek가 끝나면 IsSeeking이 거짓이다.
TEST(EnginePlume_EffectSeekToDesiredAge) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SetForceSolo(true));
        value.SetAgeUpdateMode(PlumeAgeUpdateMode::DesiredAge);
        CHECK(value.SetMaxSimTime(NoSeekLimit));
        CHECK(value.SetSeekDelta(ExactSeekDelta));
    }));
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SeekToDesiredAge(SeekTarget));
        CHECK(value.IsSeeking());
    }));
    REQUIRE(fixture.Tick());
    CHECK(math::IsNearlyEqual(fixture.AgeOf(component), SeekTarget, SeekTolerance));
    REQUIRE(
        fixture.On(component, [](EffectComponent& value) noexcept { CHECK(!value.IsSeeking()); }));
}

// AdvanceSimulation·AdvanceSimulationByTime은 나이를 ticks × dt만큼 옮긴다. 인스턴스가 없거나 dt가
// 작으면 성공·무동작이고, 비유한 값은 인스턴스가 없어도 InvalidArgument다(PUD186).
TEST(EnginePlume_EffectAdvanceSimulation) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.AdvanceSimulation(AdvanceTicks, AdvanceDelta));
        CHECK(value.AdvanceSimulation(AdvanceTicks, QuietNaN).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.AdvanceSimulationByTime(QuietNaN, AdvanceDelta).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.AdvanceSimulationByTime(AdvanceSeconds, QuietNaN).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.AdvanceSimulationByTime(AdvanceSeconds, TinyDelta));
    }));
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.AdvanceSimulation(AdvanceTicks, TinyDelta));
        CHECK(value.AdvanceSimulationByTime(AdvanceSeconds, TinyDelta));
        CHECK(value.Instance()->Age() == NoAge);
        CHECK(value.AdvanceSimulation(AdvanceTicks, AdvanceDelta));
        CHECK(math::IsNearlyEqual(value.Instance()->Age(), AdvanceTicks * AdvanceDelta,
                                  AdvanceTolerance));
        const float before = value.Instance()->Age();
        CHECK(value.AdvanceSimulationByTime(AdvanceSeconds, AdvanceByTimeDelta));
        CHECK(math::IsNearlyEqual(value.Instance()->Age(), before + AdvanceSeconds,
                                  AdvanceTolerance));
        // 묶음 인스턴스로 돌아온다(전진은 잠시 solo 묶음에서 돈다).
        CHECK(!value.Instance()->IsSolo());
    }));
}

// 시스템 고정 경계는 도는 인스턴스 경계에 들어가고(다음 tick) 지우면 빠진다. 무효 경계는
// InvalidArgument이고 필드·인스턴스가 그대로다.
TEST(EnginePlume_EffectSystemFixedBounds) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    const Box<double> box = CenteredBox(BoundsExtent);
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.SetSystemFixedBounds(box));
        const Box<double> inverted{box.max, box.min};
        CHECK(value.SetSystemFixedBounds(inverted).Error() == ErrorCode::InvalidArgument);
        REQUIRE(value.GetSystemFixedBounds().HasValue());
        CHECK(value.GetSystemFixedBounds().Value().min == box.min);
    }));
    REQUIRE(fixture.Tick());
    CHECK(SameBounds(fixture.InstanceOf(component)->LocalBounds(), box));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.ClearSystemFixedBounds();
        CHECK(!value.GetSystemFixedBounds().HasValue());
    }));
    REQUIRE(fixture.Tick());
    CHECK(!SameBounds(fixture.InstanceOf(component)->LocalBounds(), box));
}

// 리플렉션 쓰기가 무효 경계를 남기면 활성 때 한 번 경고하고 덮지 않는다(PUD176·PUD190).
TEST(EnginePlume_EffectInvalidBoundsFromPathWrite) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    const Box<double> box = CenteredBox(BoundsExtent);
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.SetSystemFixedBounds(box));
    }));
    FieldValue beyond(fixture.allocator);
    beyond.kind = ValueKind::Float64;
    beyond.float64 = BeyondBoundsMin;
    REQUIRE(fixture.WritePath(component, BoundsMinXPath, beyond));
    // 고정 경계 없는 기준 효과와 같은 경계여야 한다(무효 경계를 덮지 않았다).
    const ObjectHandle reference = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.Load(reference, fixture.data));
    CHECK(logs.Count(BoundsWarning) == 1);
    REQUIRE(fixture.Tick());
    CHECK(SameBounds(fixture.InstanceOf(component)->LocalBounds(),
                     fixture.InstanceOf(reference)->LocalBounds()));
    CHECK(logs.Count(BoundsWarning) == 1);
}

// 시스템 고정 틱 solo 효과는 고정 틱 단위로 나이가 간다.
TEST(EnginePlume_EffectFixedTickAge) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    fixture.source.system.fixedTick = FixedTickSeconds;
    const SharedPtr<const PlumeSystemRuntimeData> fixed = fixture.source.Make();
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixed));
    for (uint32 frame = 0; frame < RunFrames; ++frame) {
        REQUIRE(fixture.Tick());
    }

    const float age = fixture.AgeOf(component);
    CHECK(age > NoAge);
    const int32 steps = static_cast<int32>(age / FixedTickSeconds + HalfStep);
    CHECK(math::IsNearlyEqual(age, static_cast<float>(steps) * FixedTickSeconds, AdvanceTolerance));
}

// 이미터 고정 경계: 이름은 대소문자를 무시하고, 공유 값에 없는 이름은 NotFound, 지우면 빠진다.
TEST(EnginePlume_EffectEmitterFixedBounds) {
    HandOptions options;
    options.spawnInfo = true;
    EffectFixture fixture(options);
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    const Box<double> box = CenteredBox(BoundsExtent);
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        REQUIRE(value.SetInt(ShortSpawnCountName, SpawnPerTick));
        CHECK(value.SetEmitterFixedBounds(LowerEmitterA, box));
        CHECK(value.SetEmitterFixedBounds(MissingEmitter, box).Error() == ErrorCode::NotFound);
        CHECK(value.SetEmitterFixedBounds(EmitterA, Box<double>{box.max, box.min}).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!value.GetEmitterFixedBounds(MissingEmitter).HasValue());
        REQUIRE(value.GetEmitterFixedBounds(EmitterA).HasValue());
        CHECK(value.GetEmitterFixedBounds(EmitterA).Value().max == box.max);
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    const PlumeEmitterInstance& emitter = fixture.InstanceOf(component)->Emitter(0);
    CHECK(SameBounds(emitter.Bounds(), box));
    CHECK(!emitter.BoundsDynamic());
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.ClearEmitterFixedBounds(LowerEmitterA);
        value.ClearEmitterFixedBounds(MissingEmitter);
        CHECK(!value.GetEmitterFixedBounds(EmitterA).HasValue());
    }));
    REQUIRE(fixture.Tick());
    // 손 시스템은 경계 계산기가 없어 동적 경계가 무효로 남는다(고정 경계는 빠졌다).
    CHECK(!SameBounds(fixture.InstanceOf(component)->Emitter(0).Bounds(), box));
}

// 준비 전 이미터 경계는 이름을 검사하지 않고 남기고, 새 인스턴스를 만들 때 없는 이름을 경고한다.
TEST(EnginePlume_EffectEmitterBoundsBeforeReady) {
    HandOptions options;
    options.spawnInfo = true;
    EffectFixture fixture(options);
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    const Box<double> box = CenteredBox(BoundsExtent);
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.SetEmitterFixedBounds(MissingEmitter, box));
        CHECK(value.SetEmitterFixedBounds(EmitterA, box));
        CHECK(value.SetInt(ShortSpawnCountName, SpawnPerTick));
    }));
    REQUIRE(fixture.Load(component, fixture.data));
    CHECK(logs.Count(MissingEmitterWarning) == 1);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(SameBounds(fixture.InstanceOf(component)->Emitter(0).Bounds(), box));
    // 재설정은 인스턴스 값을 그대로 쓴다(표를 다시 넣지 않아 경고가 늘지 않는다).
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept { value.ResetSystem(); }));
    CHECK(logs.Count(MissingEmitterWarning) == 1);
}

// SetRandomSeedOffset은 필드와 도는 인스턴스 offset을 바꾼다.
TEST(EnginePlume_EffectSetRandomSeedOffset) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.SetRandomSeedOffset(SeedOffset);
        CHECK(value.randomSeedOffset == SeedOffset);
        CHECK(value.Instance()->RandomSeedOffset() == SeedOffset);
    }));
}

// subsystem solo·전진 API는 낡은 handle에 StaleHandle이다.
TEST(EnginePlume_SubsystemSoloStaleHandle) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    PlumeEffectOwner owner;
    auto added = fixture.plume->AddEffect(fixture.data, PlumePrePhysicsPhase, owner,
                                          PlumeInstanceSimSettings{});
    REQUIRE(added);
    const PlumeEffectHandle effect = added.Value();
    REQUIRE(fixture.plume->RemoveEffect(effect));
    PlumeAgeDriver driver;
    CHECK(fixture.plume->SetEffectSolo(effect, true).Error() == ErrorCode::StaleHandle);
    CHECK(fixture.plume->TickSoloEffect(effect, driver, AdvanceDelta).Error() ==
          ErrorCode::StaleHandle);
    CHECK(fixture.plume->AdvanceEffect(effect, AdvanceTicks, AdvanceDelta).Error() ==
          ErrorCode::StaleHandle);
    CHECK(fixture.plume->AdvanceEffectByTime(effect, AdvanceSeconds, AdvanceDelta).Error() ==
          ErrorCode::StaleHandle);
    CHECK(!fixture.plume->IsEffectSolo(effect));
}

} // namespace engine_plume_effect_time_tests_file
