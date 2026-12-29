#pragma once

#include <Collision/BodyMaterial.h>
#include <Collision/CollisionTypes.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <World/Tests/NullPhysicsScene.h>

#include "../Private/EnginePlumeVariables.h"
#include "EnginePlumeCollisionQueryBox.h"
#include "EnginePlumeEffectFixtureActor.h"
#include "EnginePlumeTestSupport.h"

// CollisionQuery 포트 시험의 물리 World 틀이다(Docs/Design/Plume/09-DataPorts/
// 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.8절). PhysicsWorldSubsystem(또는 시험이 준 가짜 장면)과
// PlumeWorldSubsystem을 가진 게임 World에 상자를 놓고, 효과를 더해 그 인스턴스에 포트 실행 객체를
// 붙인다(EnginePlumeCollisionQueryHarness.h). 파괴 순서: 실행 데이터 → World → 형식 등록. 가짜
// 장면은 이 틀보다 오래 산다(먼저 선언).
namespace rocks::engine_plume_collision_test {

using namespace rocks::engine_plume_test;

inline constexpr double CollisionFrameSeconds = 1.0 / 60.0;
inline constexpr uint64 CollisionContextHigh = 0x504c434f4c4c5100ull;
inline constexpr double CollisionMaxDeltaSeconds = 0.25;
inline constexpr uint32 CollisionMaxSteps = 8;

// 시험 바닥 재질(9.22.8절 SyncHit — 마찰 0.4·반발 0.6·표면 3)이다.
inline constexpr double FloorFriction = 0.4;
inline constexpr double FloorRestitution = 0.6;
inline constexpr uint8 FloorSurface = 3;

inline BodyMaterial FloorMaterial() noexcept {
    BodyMaterial material;
    material.friction = FloorFriction;
    material.restitution = FloorRestitution;
    material.surfaceType = FloorSurface;
    return material;
}

// 시험 상자 하나의 모양이다(center는 World 위치, halfExtent는 반 크기 cm).
struct CollisionBoxSpec {
    Vec3d center;
    Vec3d halfExtent = Vec3d(500.0, 500.0, 50.0);
    BodyMaterial material;
    bool complexOnly = false;
    // 0 이상이면 이 채널 응답을 Ignore로 둔다(막지 않는 채널).
    int32 ignoredChannel = -1;
};

// CVar plume.collision.cpu_enabled를 콘솔 줄로 바꾸는 설정 문맥이다(DebugDraw 시험과 같은 길).
struct CollisionVariables {
    CollisionVariables() noexcept : fixture(rocks::test::config::DevelopmentRules()) {
        Need(engine_plume_variables::Register(fixture.Context()).IsOk() &&
                 fixture.Context().Sync().IsOk() && fixture.Context().CompleteStartup().IsOk(),
             "Plume collision test settings could not be made");
    }

    bool SetEnabled(bool enabled) noexcept {
        const auto queued = fixture.Context().ExecuteConsoleLine(
            enabled ? "plume.collision.cpu_enabled 1" : "plume.collision.cpu_enabled 0", nullptr);
        return queued && queued.Value() == config::ConsoleLineResult::Queued &&
               fixture.Context().Sync().IsOk();
    }

    rocks::test::config::ConfigFixture fixture;
};

struct CollisionWorldRig {
    // fake가 null이면 PhysicsWorldSubsystem(Jolt 장면)을, 아니면 그 가짜 장면을 꽂는다.
    explicit CollisionWorldRig(world_physics_test::NullPhysicsScene* fake = nullptr) noexcept
        : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterEnginePlumeTypes(modules).IsOk();
        auto actor = RegisterNativeClass<EffectFixtureActor>(types);
        auto box = RegisterNativeClass<CollisionQueryBox>(types);
        registered = registered && actor.IsOk() && box.IsOk();
        if (registered) {
            actorToken = actor.Value();
            boxToken = box.Value();
        }

        WorldDesc desc;
        desc.name = "PlumeCollisionQueryTest";
        desc.context = {CollisionContextHigh, 1};
        desc.timeStep = {CollisionFrameSeconds, CollisionMaxDeltaSeconds, CollisionMaxSteps};
        usize count = 0;
        if (fake == nullptr) {
            subsystemTypes[count++] = PhysicsWorldSubsystem::Type();
        }

        subsystemTypes[count++] = PlumeWorldSubsystem::Type();
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, count);
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        started = registered && world && world->Initialize().IsOk() &&
                  (fake == nullptr || world->SetPhysicsScene(fake).IsOk()) &&
                  world->BeginPlay().IsOk();
        if (started) {
            plume = world->GetSubsystem<PlumeWorldSubsystem>();
            data = source.Make();
            started = plume != nullptr && world->GetPhysicsScene() != nullptr;
        }
    }

    ~CollisionWorldRig() {
        data = SharedPtr<const PlumeSystemRuntimeData>();
        if (world) {
            CHECK(world->Shutdown().IsOk());
            world.Reset();
        }

        if (registered) {
            CHECK(types.Unregister(boxToken).IsOk());
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    CollisionWorldRig(const CollisionWorldRig&) = delete;
    CollisionWorldRig& operator=(const CollisionWorldRig&) = delete;

    bool Tick() noexcept {
        return world->Tick(CollisionFrameSeconds).IsOk();
    }

    // location에 효과를 더하고 World를 두 번 tick한다(첫 tick 모으기가 LWC tile을 정한다).
    PlumeSystemInstance* AddEffectAt(const Vec3d& location) noexcept {
        PlumeInstanceSimSettings settings;
        settings.transform.translation = location;
        auto added = plume->AddEffect(data, PlumeLateUpdatePhase, {}, settings);
        if (!added || !Tick() || !Tick()) {
            return nullptr;
        }

        return plume->FindInstance(added.Value());
    }

    // 상자 하나를 가진 Actor를 만든다(실패하면 빈 handle).
    ObjectHandle SpawnBox(const CollisionBoxSpec& spec) noexcept {
        auto actor = world->SpawnActorDeferred<EffectFixtureActor>();
        if (!actor) {
            return {};
        }

        auto component = world->AddComponent<CollisionQueryBox>(actor.Value());
        if (!component) {
            return {};
        }

        bool configured = false;
        (void)world->With<CollisionQueryBox>(
            component.Value(), [&](CollisionQueryBox& box) noexcept {
                box.SetFallbackMaterial(spec.material);
                box.complexOnly = spec.complexOnly;
                configured = box.SetBoxExtent(spec.halfExtent).IsOk() &&
                             box.SetRelativeLocation(spec.center).IsOk();
                if (configured && spec.ignoredChannel >= 0) {
                    configured = box.SetCollisionResponseToChannel(
                                        static_cast<CollisionChannel>(spec.ignoredChannel),
                                        CollisionResponse::Ignore)
                                     .IsOk();
                }
            });
        if (!configured || !world->FinishSpawning(actor.Value())) {
            return {};
        }

        return component.Value();
    }

    // 상자를 옮긴다(위치는 World 위치 — 루트 컴포넌트).
    bool MoveBox(ObjectHandle box, const Vec3d& center) noexcept {
        bool moved = false;
        (void)world->With<CollisionQueryBox>(box, [&](CollisionQueryBox& value) noexcept {
            moved = value.SetRelativeLocation(center).IsOk();
        });
        return moved;
    }

    // 상자의 Actor를 파괴한다(프레임 끝 정리 — 다음 tick 끝에 body가 없어진다).
    bool DestroyBox(ObjectHandle box) noexcept {
        ObjectHandle owner;
        (void)world->With<CollisionQueryBox>(
            box, [&](CollisionQueryBox& value) noexcept { owner = value.GetOwner(); });
        return !owner.IsNull() && world->DestroyActor(owner).IsOk();
    }

    WorldSubsystemType subsystemTypes[2];
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    TypeRegistrationToken actorToken;
    TypeRegistrationToken boxToken;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    PlumeWorldSubsystem* plume = nullptr;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
};

} // namespace rocks::engine_plume_collision_test
