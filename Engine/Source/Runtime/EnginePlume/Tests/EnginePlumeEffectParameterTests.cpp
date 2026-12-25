#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <Platform/PlatformMath.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldTypes.h>

#include "EnginePlumeTestSupport.h"

// PU5h3b1 EffectComponent 매개변수·소유자 속도 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b1): 준비 전·인스턴스 없음·인스턴스 있음의
// Set*·Get*, 이름 규칙(`User.` 접두·대소문자), 오류와 경고, 활성·재설정·재초기화 때 override 적용,
// 타입 열 가지 왕복, SetSystem의 override 유지·비우기, warmup 전 적용, 첫 tick 소유 Actor 속도
// (활성 때·phase 항목에서 다시 읽기·못 읽음·시스템이 끔)를 본다.
namespace engine_plume_effect_parameter_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr AssetId SystemAsset{Guid{0x504c554d45534632ull, 1}};
constexpr AssetId OtherSystemAsset{Guid{0x504c554d45534632ull, 2}};
constexpr AssetId ThirdSystemAsset{Guid{0x504c554d45534632ull, 3}};
constexpr const char* RateName = "User.Rate";
constexpr const char* TargetName = "User.Target";
constexpr const char* FlagName = "User.Flag";
constexpr const char* SpawnCountName = "User.SpawnCount";
constexpr const char* LowerRateName = "rate";
constexpr const char* ShortRateName = "Rate";
constexpr const char* UpperRateName = "RATE";
constexpr const char* LowerPrefixRateName = "user.rate";
constexpr const char* LowerPrefixFlagName = "user.flag";
constexpr const char* ShortTargetName = "Target";
constexpr const char* ShortFlagName = "Flag";
constexpr const char* LowerFlagName = "flag";
constexpr const char* MissingName = "Missing";
constexpr const char* OtherMissingName = "Other";
constexpr const char* NopeName = "Nope";
constexpr const char* ShortSpawnCountName = "SpawnCount";
constexpr float DefaultRate = 4.0f;
constexpr float FirstRate = 30.0f;
constexpr float SecondRate = 12.0f;
constexpr int32 WrongTypeValue = 1;
constexpr Vec3d TargetPosition = Vec3d(1.0e6, -250.0, 75.5);
constexpr int32 MatrixElementCount = 16;
constexpr float MatrixStep = 0.5f;
constexpr Vec3d OwnerVelocity = Vec3d(120.0, -30.0, 15.0);
constexpr Vec3d LaterOwnerVelocity = Vec3d(-40.0, 60.0, 5.0);
constexpr float HalfSqrt2 = 0.70710678f;
constexpr int32 SpawnPerTick = 3;
constexpr int32 WarmupTicks = 4;
constexpr int32 SingleWarmupTick = 1;
constexpr float WarmupDelta = 1.0f / 30.0f;
constexpr const char* CountName = "Count";
constexpr const char* OnName = "On";
constexpr const char* Vec2Name = "V2";
constexpr const char* Vec3Name = "V3";
constexpr const char* Vec4Name = "V4";
constexpr const char* QuatName = "Q";
constexpr const char* ColorName = "C";
constexpr const char* MatrixName = "M";
constexpr const char* PositionName = "P";
constexpr const char* FloatName = "F";
// 타입 왕복 시험 값이다(쿼터니언은 z축 90도).
const Vec2 SampleVec2(1.5f, -2.0f);
const Vec3 SampleVec3(3.0f, 4.0f, -5.0f);
const Vec4 SampleVec4(6.0f, 7.0f, 8.0f, -9.0f);
const Quat SampleQuat(0.0f, 0.0f, HalfSqrt2, HalfSqrt2);
const LinearColor SampleColor(0.25f, 0.5f, 0.75f, 1.0f);
const Vec3d UnusableVelocity(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0);
constexpr const char* ActivationVelocityWarning =
    "Effect owner velocity is zero: the owner actor velocity is not usable ({Error})";
constexpr const char* PhaseVelocityWarning =
    "Plume effect of {System} keeps its previous owner velocity: the owner actor velocity is not "
    "usable ({Error})";
constexpr const char* NotSetWarning = "Effect parameter {Name} was not set ({Error})";
constexpr const char* NotAppliedWarning =
    "Effect parameter override {Name} was not applied ({Error})";

// 매개변수 컴포넌트를 담는 Actor다.
class ParameterTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(ParameterTestActor, Actor, 0x5f0c3a91e7d24b86ull, 0x8b2e64d1a0c97f35ull)

public:
    explicit ParameterTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

const WorldSubsystemType PlumeWorldTypes[] = {
    PlumeWorldSubsystem::Type(),
};

// EnginePlumeEffectComponentTests.cpp의 Fixture와 같은 수명 순서다. 시스템에 User.Rate(float,
// 기본 4)·User.Target(position)·User.Flag(bool)를 더한다.
struct Fixture {
    explicit Fixture(const HandOptions& options = HandOptions()) noexcept
        : types(allocator), modules(types, allocator), names(allocator), source(options) {
        // override 이름은 World 객체 registry의 name pool에 둔다(엔진 World는 Engine::Names()).
        registered = names.Initialize().IsOk();
        registered = registered && RegisterWorldTypes(modules).IsOk() &&
                     RegisterEnginePlumeTypes(modules).IsOk();
        auto actor = RegisterNativeClass<ParameterTestActor>(types);
        registered = registered && actor.IsOk();
        if (registered) {
            actorToken = actor.Value();
        }

        WorldDesc desc;
        desc.name = "PlumeParameterTest";
        desc.context = {0x504c554d45ull, 7};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(PlumeWorldTypes);
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        started = registered && world && world->Initialize().IsOk() && world->BeginPlay().IsOk();
        if (started) {
            plume = world->GetSubsystem<PlumeWorldSubsystem>();
            const float rate = DefaultRate;
            source.AddUser(RateName, PlumeTypeRegistry::Name(PlumeTypes::Float),
                           Span<const uint8>(reinterpret_cast<const uint8*>(&rate), sizeof(rate)));
            const Vec3d origin = Vec3d::Zero();
            source.AddUser(
                TargetName, PlumeTypeRegistry::Name(PlumeTypes::Position),
                Span<const uint8>(reinterpret_cast<const uint8*>(&origin), sizeof(origin)));
            const int32 off = 0;
            source.AddUser(FlagName, PlumeTypeRegistry::Name(PlumeTypes::Bool),
                           Span<const uint8>(reinterpret_cast<const uint8*>(&off), sizeof(off)));
            data = source.Make();
        }
    }

    ~Fixture() {
        data = SharedPtr<const PlumeSystemRuntimeData>();
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // Actor와 그 뿌리 효과 컴포넌트를 만든다(autoActivate 거짓, 시스템 참조만 — 준비 전).
    ObjectHandle Spawn() noexcept {
        auto actor = world->SpawnActor<ParameterTestActor>();
        Need(static_cast<bool>(actor), "parameter actor was not spawned");
        actorHandle = actor.Value();
        auto component = world->AddComponent<EffectComponent>(actor.Value());
        Need(static_cast<bool>(component), "effect component was not added");
        Need(world
                 ->With<Actor>(actor.Value(),
                               [&](Actor& owner) noexcept {
                                   return owner.SetRootComponent(component.Value());
                               })
                 .IsOk(),
             "effect component is not the root");
        Need(On(component.Value(),
                [&](EffectComponent& effect) noexcept {
                    effect.autoActivate = false;
                    SoftObjectRef<PlumeSystem> reference(allocator);
                    Need(reference.TryAssign(SystemAsset, StringView()).IsOk(),
                         "system reference was not assigned");
                    Need(effect.SetSystem(reference).IsOk(), "system was not set");
                }),
             "effect component was not reached");
        return component.Value();
    }

    template <class Function>
    bool On(ObjectHandle component, Function&& function) noexcept {
        return world->With<EffectComponent>(component, Forward<Function>(function)).IsOk();
    }

    bool Tick() noexcept {
        return world->Tick(FrameSeconds).IsOk();
    }

    // 다른 자산 참조로 바꾼다(resetOverrides는 SetSystem 인자).
    void ChangeSystem(EffectComponent& effect, AssetId asset, bool resetOverrides) noexcept {
        SoftObjectRef<PlumeSystem> reference(allocator);
        Need(reference.TryAssign(asset, StringView()).IsOk(), "system reference was not assigned");
        Need(effect.SetSystem(reference, resetOverrides).IsOk(), "system was not changed");
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    // World보다 먼저 만들고 나중에 없앤다.
    NamePool names;
    TypeRegistrationToken actorToken;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    PlumeWorldSubsystem* plume = nullptr;
    ObjectHandle actorHandle;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
};

// 준비 전 Set*는 검사 없이 override에 남고(Get*도 override를 읽는다) 활성 때 들어간다. 시스템에
// 없는 항목은 활성마다 경고하고 건너뛴다.
TEST(EnginePlume_EffectParameterBeforeReady) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetFloat(LowerRateName, FirstRate));
        REQUIRE(effect.SetFloat(MissingName, FirstRate));
        CHECK(effect.ParameterOverrides().Size() == 2);
        CHECK(effect.GetFloat(RateName).Value() == FirstRate);
        CHECK(effect.GetInt(ShortRateName).Error() == ErrorCode::TypeMismatch);
        CHECK(effect.GetFloat(OtherMissingName).Error() == ErrorCode::NotFound);
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.Instance()->Users().GetFloat(RateName).Value() == FirstRate);
        effect.Activate(true);
    }));
    CHECK(logs.Count(NotAppliedWarning) == 2);
}

// 인스턴스가 있으면 인스턴스 값과 override를 함께 바꾸고, 재설정·재초기화도 같은 값을 넣는다.
// 없는 이름·다른 타입은 경고와 함께 실패하고 아무것도 바꾸지 않는다.
TEST(EnginePlume_EffectParameterWithInstance) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.GetFloat(ShortRateName).Value() == DefaultRate);
        REQUIRE(effect.SetFloat(ShortRateName, SecondRate));
        CHECK(effect.Instance()->Users().GetFloat(RateName).Value() == SecondRate);
        CHECK(effect.GetFloat(UpperRateName).Value() == SecondRate);
        CHECK(effect.ParameterOverrides().Size() == 1);
        CHECK(effect.SetInt(ShortRateName, WrongTypeValue).Error() == ErrorCode::TypeMismatch);
        CHECK(effect.SetFloat(NopeName, FirstRate).Error() == ErrorCode::NotFound);
        CHECK(effect.ParameterOverrides().Size() == 1);
        CHECK(effect.Instance()->Users().GetFloat(RateName).Value() == SecondRate);
        effect.Activate(true);
        CHECK(effect.Instance()->Users().GetFloat(RateName).Value() == SecondRate);
        effect.ReinitializeSystem();
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.Instance()->Users().GetFloat(RateName).Value() == SecondRate);
    }));
    CHECK(logs.Count(NotSetWarning) == 2);
}

// 인스턴스가 없고 공유 값이 있으면 선언으로 검사하고, Get*는 override → 기본값 차례다.
TEST(EnginePlume_EffectParameterWithoutInstance) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        CHECK(effect.Instance() == nullptr);
        CHECK(effect.GetFloat(ShortRateName).Value() == DefaultRate);
        CHECK(!effect.GetBool(FlagName).Value());
        REQUIRE(effect.SetPosition(ShortTargetName, TargetPosition));
        REQUIRE(effect.SetBool(ShortFlagName, true));
        CHECK(effect.GetPosition(TargetName).Value() == TargetPosition);
        CHECK(effect.GetBool(LowerFlagName).Value());
        CHECK(effect.GetFloat(ShortTargetName).Error() == ErrorCode::TypeMismatch);
        CHECK(effect.GetFloat(NopeName).Error() == ErrorCode::NotFound);
        CHECK(effect.SetFloat(NopeName, FirstRate).Error() == ErrorCode::NotFound);
        effect.Activate(false);
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.Instance()->Users().GetPosition(TargetName).Value() == TargetPosition);
        CHECK(effect.Instance()->Users().GetBool(FlagName).Value());
        CHECK(effect.GetPosition(ShortTargetName).Value() == TargetPosition);
    }));
}

// 타입 열 가지가 저장 형식으로 왕복한다(준비 전 override).
TEST(EnginePlume_EffectParameterTypes) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    const Vec2 vec2 = SampleVec2;
    const Vec3 vec3 = SampleVec3;
    const Vec4 vec4 = SampleVec4;
    const Quat quat = SampleQuat;
    const LinearColor color = SampleColor;
    Mat4 matrix;
    for (int32 index = 0; index < MatrixElementCount; ++index) {
        matrix.m[index] = static_cast<float>(index) * MatrixStep;
    }

    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetInt(CountName, WrongTypeValue));
        REQUIRE(effect.SetBool(OnName, true));
        REQUIRE(effect.SetVec2(Vec2Name, vec2));
        REQUIRE(effect.SetVec3(Vec3Name, vec3));
        REQUIRE(effect.SetVec4(Vec4Name, vec4));
        REQUIRE(effect.SetQuat(QuatName, quat));
        REQUIRE(effect.SetColor(ColorName, color));
        REQUIRE(effect.SetMatrix(MatrixName, matrix));
        REQUIRE(effect.SetPosition(PositionName, TargetPosition));
        REQUIRE(effect.SetFloat(FloatName, FirstRate));
        CHECK(effect.GetInt(CountName).Value() == WrongTypeValue);
        CHECK(effect.GetBool(OnName).Value());
        CHECK(effect.GetVec2(Vec2Name).Value() == vec2);
        CHECK(effect.GetVec3(Vec3Name).Value() == vec3);
        CHECK(effect.GetVec4(Vec4Name).Value() == vec4);
        CHECK(effect.GetQuat(QuatName).Value() == quat);
        CHECK(effect.GetColor(ColorName).Value() == color);
        const Mat4 read = effect.GetMatrix(MatrixName).Value();
        for (int32 index = 0; index < MatrixElementCount; ++index) {
            CHECK(read.m[index] == matrix.m[index]);
        }

        CHECK(effect.GetPosition(PositionName).Value() == TargetPosition);
        CHECK(effect.GetFloat(FloatName).Value() == FirstRate);
        CHECK(effect.ParameterOverrides().Size() == 10);
    }));
}

// 준비 전 짧은 이름 override는 준비 뒤 같은 이름 Set*가 선언 이름(User.Rate) 항목 하나로 바꾼다.
TEST(EnginePlume_EffectParameterCanonicalName) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetFloat(LowerRateName, FirstRate));
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        REQUIRE(effect.SetFloat(LowerPrefixRateName, SecondRate));
        REQUIRE(effect.ParameterOverrides().Size() == 1);
        auto lease = fixture.names.Acquire(effect.ParameterOverrides()[0].name);
        REQUIRE(lease);
        CHECK(lease.Value().View() == StringView(RateName));
        CHECK(effect.GetFloat(ShortRateName).Value() == SecondRate);
    }));
}

// 인스턴스가 있을 때 float 아닌 값(bool·position)도 인스턴스와 override로 왕복한다.
TEST(EnginePlume_EffectParameterInstanceRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
        REQUIRE(effect.Instance() != nullptr);
        REQUIRE(effect.SetBool(LowerPrefixFlagName, true));
        REQUIRE(effect.SetPosition(TargetName, TargetPosition));
        CHECK(effect.Instance()->Users().GetBool(FlagName).Value());
        CHECK(effect.Instance()->Users().GetPosition(TargetName).Value() == TargetPosition);
        CHECK(effect.GetBool(ShortFlagName).Value());
        CHECK(effect.GetPosition(ShortTargetName).Value() == TargetPosition);
        CHECK(effect.ParameterOverrides().Size() == 2);
    }));
}

// World 밖 컴포넌트의 Set*는 WrongContext다.
TEST(EnginePlume_EffectParameterWrongContext) {
    SystemAllocator allocator;
    EffectComponent standalone(allocator);
    CHECK(standalone.SetFloat(RateName, FirstRate).Error() == ErrorCode::WrongContext);
    CHECK(standalone.ParameterOverrides().IsEmpty());
}

// SetSystem(…, false)는 override를 남겨 새 시스템 활성에 넣고, SetSystem(…, true)는 비운다.
TEST(EnginePlume_EffectParameterSetSystemOverrides) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        REQUIRE(effect.SetFloat(ShortRateName, SecondRate));
        fixture.ChangeSystem(effect, OtherSystemAsset, false);
        CHECK(effect.ParameterOverrides().Size() == 1);
        REQUIRE(effect.ApplyLoadedSystem(OtherSystemAsset, fixture.data));
        effect.Activate(false);
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.Instance()->Users().GetFloat(RateName).Value() == SecondRate);
        fixture.ChangeSystem(effect, ThirdSystemAsset, true);
        CHECK(effect.ParameterOverrides().IsEmpty());
    }));
}

// 새 인스턴스의 warmup이 override 값으로 돈다(override가 warmup 뒤에 들어가면 입자가 없다).
TEST(EnginePlume_EffectWarmupUsesOverrides) {
    HandOptions options;
    options.spawnInfo = true;
    Fixture fixture(options);
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetInt(ShortSpawnCountName, SpawnPerTick));
        effect.warmupOverride = EffectWarmupOverride{WarmupTicks, WarmupDelta};
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.Instance()->Users().GetInt(SpawnCountName).Value() == SpawnPerTick);
        const ParticleBuffer* particles = effect.Instance()->Emitter(0).Particles().CurrentData();
        REQUIRE(particles != nullptr);
        CHECK(particles->InstanceCount() > 0);
    }));
}

// warmup이 없으면 첫 phase 항목이 소유 Actor 속도를 다시 읽어 첫 프레임 Engine.Owner.Velocity가
// 된다(활성 뒤 바뀐 속도 — UE 첫 tick의 GetVelocity).
TEST(EnginePlume_EffectOwnerVelocity) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        effect.SetComponentVelocity(OwnerVelocity);
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
        effect.SetComponentVelocity(LaterOwnerVelocity);
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.Instance()->Frame().ownerVelocity == Vec3(LaterOwnerVelocity));
    }));
}

// warmup 첫 tick은 활성 때 속도를 쓰고, 그 뒤 tick은 위치 차를 쓴다(phase 항목이 다시 읽지 않는다).
TEST(EnginePlume_EffectWarmupOwnerVelocity) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        effect.SetComponentVelocity(OwnerVelocity);
        effect.warmupOverride = EffectWarmupOverride{SingleWarmupTick, WarmupDelta};
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
        REQUIRE(effect.Instance() != nullptr);
        CHECK(effect.Instance()->HasPreviousLocation());
        CHECK(effect.Instance()->Frame().ownerVelocity == Vec3(OwnerVelocity));
        effect.SetComponentVelocity(LaterOwnerVelocity);
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.Instance()->Frame().ownerVelocity == Vec3::Zero());
    }));
}

// 유한하지 않은 Actor 속도는 활성 때 경고 뒤 0, phase 항목에서 한 번 경고하고 지난 값을 둔다.
TEST(EnginePlume_EffectOwnerVelocityUnusable) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        effect.SetComponentVelocity(UnusableVelocity);
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.Instance()->Frame().ownerVelocity == Vec3::Zero());
    }));
    CHECK(logs.Count(ActivationVelocityWarning) == 1);
    CHECK(logs.Count(PhaseVelocityWarning) == 1);
}

// 시스템이 initialOwnerVelocityFromActor를 끄면 첫 프레임 소유자 속도는 0이다.
TEST(EnginePlume_EffectOwnerVelocityDisabled) {
    Fixture fixture;
    REQUIRE(fixture.started);
    fixture.source.system.initialOwnerVelocityFromActor = false;
    fixture.data = fixture.source.Make();
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        effect.SetComponentVelocity(OwnerVelocity);
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        effect.Activate(false);
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.Instance()->Frame().ownerVelocity == Vec3::Zero());
    }));
}

} // namespace engine_plume_effect_parameter_tests_file
