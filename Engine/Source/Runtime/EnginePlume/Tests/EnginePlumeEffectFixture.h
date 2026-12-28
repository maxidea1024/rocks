#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/AssetId.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/WorldTypes.h>

#include "EnginePlumeEffectFixtureActor.h"
#include "EnginePlumeEffectFixtureLineBatch.h"
#include "EnginePlumeEffectFixtureParent.h"
#include "EnginePlumeEffectSoloToggler.h"
#include "EnginePlumeTestSupport.h"

// PU5h3c·PU5h4 시험(EnginePlumeEffectTimeTests.cpp·EnginePlumeEffectSoloTests.cpp·
// EnginePlumeEffectSpawnTests.cpp)이 같이 쓰는 World
// 틀이다(Docs/Design/Plume/08-Simulation/08.23-Pu5h3cPhaseSoloTime.ko.md). PlumeWorldSubsystem과
// 이름 pool을 가진 World, 효과 Actor·부착 부모·프레임 중간 solo 전환 컴포넌트를 둔다.
namespace rocks::engine_plume_test {

inline constexpr double EffectFixtureFrameSeconds = 1.0 / 60.0;
inline constexpr AssetId EffectFixtureAsset{Guid{0x504c554d45534633ull, 1}};
// World 문맥 id와 시간 단계 설정(최대 dt 0.25초, 최대 step 8 — 다른 EnginePlume 시험과 같다)이다.
inline constexpr uint64 EffectFixtureContextHigh = 0x504c554d45ull;
inline constexpr uint64 EffectFixtureContextLow = 8;
inline constexpr double EffectFixtureMaxDeltaSeconds = 0.25;
inline constexpr uint32 EffectFixtureMaxSteps = 8;

// EnginePlumeEffectComponentTests.cpp의 Fixture와 같은 수명 순서다. beginPlay가 거짓이면 World를
// 초기화만 한다(시작 전 활성 시험 — 시험이 BeginPlay를 부른다). withPlume이 거짓이면
// PlumeWorldSubsystem 없는 World다(전용 서버처럼 그릴 수 없는 환경 — plume은 null). lineBatch는
// LineBatchSubsystem 자리다(DebugDraw World 시험 — lines는 null이 아닐 때 그 subsystem).
struct EffectFixture {
    explicit EffectFixture(const HandOptions& options = HandOptions(), bool beginPlay = true,
                           bool withPlume = true,
                           EffectFixtureLineBatch lineBatch = EffectFixtureLineBatch::None) noexcept
        : types(allocator), modules(types, allocator), names(allocator), source(options) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterEnginePlumeTypes(modules).IsOk();
        auto actor = RegisterNativeClass<EffectFixtureActor>(types);
        auto parent = RegisterNativeClass<EffectFixtureParent>(types);
        auto toggler = RegisterNativeClass<EffectSoloToggler>(types);
        registered = registered && actor.IsOk() && parent.IsOk() && toggler.IsOk();
        if (registered) {
            actorToken = actor.Value();
            parentToken = parent.Value();
            togglerToken = toggler.Value();
        }

        WorldDesc desc;
        desc.name = "PlumeEffectTimeTest";
        desc.context = {EffectFixtureContextHigh, EffectFixtureContextLow};
        desc.timeStep = {EffectFixtureFrameSeconds, EffectFixtureMaxDeltaSeconds,
                         EffectFixtureMaxSteps};
        usize subsystemCount = 0;
        if (lineBatch == EffectFixtureLineBatch::First) {
            subsystemTypes[subsystemCount++] = LineBatchSubsystem::Type();
        }

        if (withPlume) {
            subsystemTypes[subsystemCount++] = PlumeWorldSubsystem::Type();
        }

        if (lineBatch == EffectFixtureLineBatch::Last) {
            subsystemTypes[subsystemCount++] = LineBatchSubsystem::Type();
        }

        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, subsystemCount);
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        started = registered && world && world->Initialize().IsOk() &&
                  (!beginPlay || world->BeginPlay().IsOk());
        if (started) {
            plume = world->GetSubsystem<PlumeWorldSubsystem>();
            lines = world->GetSubsystem<LineBatchSubsystem>();
            data = source.Make();
        }
    }

    ~EffectFixture() {
        data = SharedPtr<const PlumeSystemRuntimeData>();
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(togglerToken).IsOk());
            CHECK(types.Unregister(parentToken).IsOk());
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // Actor 하나와 그 효과 컴포넌트를 만든다(시스템 없음).
    ObjectHandle Spawn() noexcept {
        auto actor = world->SpawnActor<EffectFixtureActor>();
        Need(static_cast<bool>(actor), "effect actor was not spawned");
        auto component = world->AddComponent<EffectComponent>(actor.Value());
        Need(static_cast<bool>(component), "effect component was not added");
        return component.Value();
    }

    template <class Function>
    bool On(ObjectHandle component, Function&& function) noexcept {
        return world->With<EffectComponent>(component, Forward<Function>(function)).IsOk();
    }

    // 시스템 참조를 두고 공유 값을 넣는다(로더 준비 대신 — autoActivate면 활성한다).
    bool Load(ObjectHandle component,
              const SharedPtr<const PlumeSystemRuntimeData>& loaded) noexcept {
        bool applied = false;
        const bool reached = On(component, [&](EffectComponent& effect) noexcept {
            SoftObjectRef<PlumeSystem> reference(allocator);
            applied = reference.TryAssign(EffectFixtureAsset, StringView()).IsOk() &&
                      effect.SetSystem(reference).IsOk() &&
                      effect.ApplyLoadedSystem(EffectFixtureAsset, loaded).IsOk();
        });
        return reached && applied;
    }

    bool Tick() noexcept {
        return world->Tick(EffectFixtureFrameSeconds).IsOk();
    }

    PlumeEffectHandle EffectOf(ObjectHandle component) noexcept {
        PlumeEffectHandle effect;
        (void)On(component, [&](EffectComponent& value) noexcept { effect = value.Effect(); });
        return effect;
    }

    PlumeSystemInstance* InstanceOf(ObjectHandle component) noexcept {
        return plume->FindInstance(EffectOf(component));
    }

    // 인스턴스 나이다(인스턴스가 없으면 −1).
    float AgeOf(ObjectHandle component) noexcept {
        const PlumeSystemInstance* instance = InstanceOf(component);
        return instance != nullptr ? instance->Age() : -1.0f;
    }

    bool IsSoloTickRegistered(ObjectHandle component) const noexcept {
        return world->IsTickFunctionRegistered(component, EffectSoloTickFunction);
    }

    // 리플렉션 경로 쓰기다(setter·Apply 경유 — Details·undo와 같은 길, PUD190).
    Result<void> WritePath(ObjectHandle component, const char* text,
                           const FieldValue& value) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<EffectComponent>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
            return parsed;
        }

        return PathWrite(world->Objects(), world->Access(), component, path.View(), value);
    }

    // PlumeWorldSubsystem과 LineBatchSubsystem 자리다(ctor가 차례대로 채운다).
    WorldSubsystemType subsystemTypes[2];
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    TypeRegistrationToken actorToken;
    TypeRegistrationToken parentToken;
    TypeRegistrationToken togglerToken;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    PlumeWorldSubsystem* plume = nullptr;
    LineBatchSubsystem* lines = nullptr;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
};

} // namespace rocks::engine_plume_test
