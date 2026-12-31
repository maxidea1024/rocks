#pragma once

#include "../../EnginePlume/Tests/EnginePlumeTestSupport.h"
#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"

#include <Core/Text/NamePool.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeRender/PlumeSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// PlumeRender 시험의 World 틀이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.9절 PU6c2): PlumeWorldSubsystem·RenderSceneSubsystem·PlumeSceneSubsystem을 가진 Game World,
// 가짜 렌더 자원과 inline lane 위의 렌더 연결, 손 조립 Plume 시스템(EnginePlume 시험과 같은 것).
namespace rocks::plume_render_test {

using namespace rocks::test::render_scene_test_support;
using namespace rocks::engine_plume_test;

inline constexpr double PlumeSceneFrameSeconds = 1.0 / 60.0;
inline constexpr AssetId PlumeSceneSystemAsset{Guid{0x504c5253434e0000ull, 1}};
// World 문맥 id와 시간 단계 설정이다(최대 dt 0.25초, 최대 step 8 — 다른 Plume 시험과 같다).
inline constexpr uint64 PlumeSceneContextHigh = 0x504c5253ull;
inline constexpr uint64 PlumeSceneContextLow = 1;
inline constexpr double PlumeSceneMaxDeltaSeconds = 0.25;
inline constexpr uint32 PlumeSceneMaxSteps = 8;
// subsystem 자리 수다(Plume·렌더 장면·장면 표현).
inline constexpr usize PlumeSceneSubsystemSlots = 3;

// World에 어떤 subsystem을 둘지다.
enum class PlumeSceneWorld : uint8 {
    Full,
    // PlumeWorldSubsystem이 없다(전용 서버처럼 효과를 돌리지 않는 World).
    WithoutPlume,
    // RenderSceneSubsystem이 없다.
    WithoutRenderScene
};

struct PlumeSceneRig {
    explicit PlumeSceneRig(PlumeSceneWorld kind = PlumeSceneWorld::Full) noexcept
        : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldIntegrationTypes(modules).IsOk() &&
                     RegisterEnginePlumeTypes(modules).IsOk();
        auto token = RegisterNativeClass<SceneActor>(types);
        actorRegistered = token.IsOk();
        if (token) {
            actorToken = token.Value();
        }

        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        laneStarted = lane.Start(config).IsOk();
        usize count = 0;
        if (kind != PlumeSceneWorld::WithoutPlume) {
            subsystems[count++] = PlumeWorldSubsystem::Type();
        }

        if (kind != PlumeSceneWorld::WithoutRenderScene) {
            subsystems[count++] = RenderSceneSubsystem::Type();
        }

        subsystems[count++] = PlumeSceneSubsystem::Type();
        WorldDesc desc;
        desc.name = "PlumeScene";
        desc.context = {PlumeSceneContextHigh, PlumeSceneContextLow};
        desc.timeStep = {PlumeSceneFrameSeconds, PlumeSceneMaxDeltaSeconds, PlumeSceneMaxSteps};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, count);
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~PlumeSceneRig() {
        // 받아들이지 않은 packet이 있으면 거부로 끝낸다(BuildFrame과 Commit 사이에 World를 지우면
        // 행 제거가 Fatal이다).
        if (building) {
            connection->Commit(false);
        }

        data = SharedPtr<const PlumeSystemRuntimeData>();
        world.Reset();
        connection.Reset();
        if (laneStarted) {
            CHECK(lane.Shutdown());
        }

        if (actorRegistered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    PlumeSceneRig(const PlumeSceneRig&) = delete;
    PlumeSceneRig& operator=(const PlumeSceneRig&) = delete;

    // 연결을 시작하고 World를 시작한다. attach가 거짓이면 연결을 장면에 붙이지 않는다(시험이 나중에
    // 붙인다).
    bool Begin(bool attach = true) noexcept {
        if (!registered || !actorRegistered || !laneStarted || !world) {
            return false;
        }

        auto made =
            UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, resources, lane);
        if (!made || !made.Value()->Start()) {
            return false;
        }

        connection = Move(made.Value());
        if (!world->Initialize()) {
            return false;
        }

        scene = world->GetSubsystem<RenderSceneSubsystem>();
        plume = world->GetSubsystem<PlumeWorldSubsystem>();
        plumeScene = world->GetSubsystem<PlumeSceneSubsystem>();
        if (attach && scene != nullptr && !scene->AttachConnection(connection.Get())) {
            return false;
        }

        if (!world->BeginPlay()) {
            return false;
        }

        if (systemOverride != nullptr) {
            PlumeSystemRuntimeInput input = source.Input();
            input.system = systemOverride;
            auto made = MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
            if (!made) {
                return false;
            }

            data = SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value()));
        } else {
            data = source.Make();
        }

        return plumeScene != nullptr;
    }

    // 장면 Actor 하나와 그 효과 컴포넌트를 만든다(시스템 없음). actorOut이 있으면 Actor를 쓴다.
    ObjectHandle Spawn(ObjectHandle* actorOut = nullptr) noexcept {
        auto actor = world->SpawnActor<SceneActor>();
        if (!actor) {
            return {};
        }

        if (actorOut != nullptr) {
            *actorOut = actor.Value();
        }

        auto component = world->AddComponent<EffectComponent>(actor.Value());
        return component ? component.Value() : ObjectHandle{};
    }

    template <class Function>
    bool On(ObjectHandle component, Function&& function) noexcept {
        return world->With<EffectComponent>(component, Forward<Function>(function)).IsOk();
    }

    // 시스템 참조를 두고 공유 값을 넣는다(로더 준비 대신 — autoActivate면 활성한다).
    bool Load(ObjectHandle component) noexcept {
        bool applied = false;
        const bool reached = On(component, [&](EffectComponent& effect) noexcept {
            SoftObjectRef<PlumeSystem> reference(allocator);
            applied = reference.TryAssign(PlumeSceneSystemAsset, StringView()).IsOk() &&
                      effect.SetSystem(reference).IsOk() &&
                      effect.ApplyLoadedSystem(PlumeSceneSystemAsset, data).IsOk();
        });
        return reached && applied;
    }

    // component의 입자 행이다(없으면 null id).
    RenderPrimitiveId PrimitiveOf(ObjectHandle component) const noexcept {
        const EffectSceneProxy* proxy = plumeScene->FindEffect(component);
        return proxy != nullptr ? proxy->primitive : RenderPrimitiveId{};
    }

    PlumeSystemInstance* InstanceOf(ObjectHandle component) noexcept {
        PlumeSystemInstance* instance = nullptr;
        (void)On(component,
                 [&instance](EffectComponent& effect) noexcept { instance = effect.Instance(); });
        return instance;
    }

    // 한 프레임: Tick(phase·시스템 상태 다시 만들기) → 연결 Update → BuildFrame.
    bool Frame(RenderSceneFrame& frame) noexcept {
        (void)arena.Reset();
        if (!world->Tick(PlumeSceneFrameSeconds)) {
            return false;
        }

        connection->Update();
        building = connection->BuildFrame(arena, nullptr, nullptr, frame).IsOk();
        return building;
    }

    // 받아들인 뒤 lane 표지를 기다려 Retiring 항목을 놓는다.
    bool Accept() noexcept {
        connection->Commit(true);
        building = false;
        auto marker = lane.PostMarker();
        if (!marker || !lane.WaitMarker(marker.Value())) {
            return false;
        }

        connection->Update();
        return true;
    }

    // 기본 머티리얼을 실은 첫 프레임을 받아들인다.
    bool Prime() noexcept {
        RenderSceneFrame frame;
        return Frame(frame) && Accept();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    bool actorRegistered = false;
    render::testing::RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    bool laneStarted = false;
    // 마지막 Frame의 packet을 아직 Commit하지 않았다.
    bool building = false;
    FakeResources resources;
    FrameArena arena{allocator};
    WorldSubsystemType subsystems[PlumeSceneSubsystemSlots];
    UniquePtr<RenderSceneConnection> connection;
    UniquePtr<World> world;
    RenderSceneSubsystem* scene = nullptr;
    PlumeWorldSubsystem* plume = nullptr;
    PlumeSceneSubsystem* plumeScene = nullptr;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
    // Begin 전에 두면 source.system 대신 이 시스템으로 실행 데이터를 만든다(객체 User 선언처럼
    // Registry 안 시스템이 필요한 시험 — Begin 동안만 살아 있으면 된다).
    const PlumeSystem* systemOverride = nullptr;
};

// packet의 Particles 추가 수다.
inline usize ParticleAdds(const render::SceneChangeList& changes) noexcept {
    usize count = 0;
    for (const auto& add : changes.adds) {
        if (add.desc.kind == render::RenderInstanceKind::Particles) {
            ++count;
        }
    }

    return count;
}

// 렌더 행 경계가 컴포넌트 경계와 같은가다.
inline bool SameRowBounds(const render::RenderLocalBounds& row,
                          const ComponentBounds& component) noexcept {
    return row.center == component.origin && row.extent == component.boxExtent &&
           row.sphereRadius == component.sphereRadius;
}

} // namespace rocks::plume_render_test
