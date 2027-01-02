#pragma once

// 맵별 내비게이션 설정
// 시험(NavMapConfigTests.cpp·NavOverrideTests.cpp·NavStreamedAttachTests.cpp)이 함께 쓰는
// 것이다(Docs/Design/Navigation 12.9절): 고를 값, WorldSettings와 덮어쓰기 Actor에 쓰기, 두 agent의
// 레벨 데이터.
#include "NavLevelAttachFixture.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Navigation/NavigationOverridePolicy.generated.h>
#include <Navigation/NavigationSettingsOverride.generated.h>
#include <Navigation/NavigationSettingsOverride.h>
#include <World/Navigation/WorldNavigationSettings.generated.h>
#include <World/Navigation/WorldNavigationSettings.h>

namespace rocks::test::nav_map_settings_test_support {

using namespace nav_level_attach_fixture;

// 편집 World가 맵 설정 바뀜을 적용하기까지(0.5초)보다 긴 Tick 수다.
inline constexpr int SettingsDelayTicks = 32;
inline constexpr const char* ClientNavigationLayer =
    R"({ "Navigation": { "allowClientSideNavigation": true } })";
inline constexpr const char* WalkerRunnerModifiersLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly",
                  "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";
inline constexpr AssetId ConfiguredMap{Guid{LevelAssetHigh, 200}};

// 맵 WorldSettings::navigation에 쓸 값이다. 빈 agent 이름은 쓰지 않는다.
struct MapChoice {
    bool enabled = true;
    StringView agents[2];
    StringView defaultAgent;
    bool strictlyStatic = false;
    bool createOnClient = true;
};

inline MapChoice OnlyAgent(StringView name) noexcept {
    MapChoice choice;
    choice.agents[0] = name;
    return choice;
}

inline bool FillSettings(NamePool& names, WorldNavigationSettings& navigation,
                         const MapChoice& choice) noexcept {
    navigation.enabled = choice.enabled;
    navigation.strictlyStatic = choice.strictlyStatic;
    navigation.createOnClient = choice.createOnClient;
    navigation.supportedAgents.Clear();
    navigation.defaultAgent = Name();
    for (const StringView& agent : choice.agents) {
        if (agent.IsEmpty()) {
            continue;
        }

        auto name = names.TryIntern(agent);
        if (!name || !navigation.supportedAgents.TryPushBack(name.Value())) {
            return false;
        }
    }

    if (!choice.defaultAgent.IsEmpty()) {
        auto name = names.TryIntern(choice.defaultAgent);
        if (!name) {
            return false;
        }

        navigation.defaultAgent = name.Value();
    }

    return true;
}

inline bool WriteChoice(World& world, ObjectHandle settings, const MapChoice& choice) noexcept {
    NamePool& names = *world.Objects().Names();
    auto written = world.With<WorldSettings>(settings, [&](WorldSettings& value) noexcept {
        return FillSettings(names, value.navigation, choice);
    });
    return written && written.Value();
}

// 영구 Level의 WorldSettings다. 없으면 만든다.
inline ObjectHandle MapSettingsOf(World& world) noexcept {
    const ObjectHandle found = world.LevelWorldSettings(world.PersistentLevel());
    if (!found.IsNull()) {
        return found;
    }

    auto spawned = world.SpawnActor<WorldSettings>();
    return spawned ? spawned.Value() : ObjectHandle{};
}

inline bool SetMap(World& world, const MapChoice& choice) noexcept {
    const ObjectHandle settings = MapSettingsOf(world);
    return !settings.IsNull() && WriteChoice(world, settings, choice);
}

inline NavAgentProperties Sized(float radius, float height) noexcept {
    NavAgentProperties properties;
    properties.radius = radius;
    properties.height = height;
    return properties;
}

inline NavAgentProperties Named(AttachFixture& fixture, StringView name) noexcept {
    NavAgentProperties properties = Sized(10.0f, 90.0f);
    if (auto interned = fixture.settings.names.TryIntern(name)) {
        properties.preferredAgent = interned.Value();
    }

    return properties;
}

// 바닥 사이 다리로 쓸 상자다. 크기를 바꿀 수 있게 component를 돌려준다.
inline ObjectHandle AddBridge(World& world, double halfY) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return {};
    }

    auto box = world.AddComponent<BoxComponent>(actor.Value());
    if (!box) {
        return {};
    }

    auto placed = world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, -SlabHalfZ)).IsOk() &&
               value.SetBoxExtent(Vec3d(BridgeHalfX, halfY, SlabHalfZ)).IsOk();
    });
    return placed && placed.Value() ? box.Value() : ObjectHandle{};
}

inline bool ResizeBridge(World& world, ObjectHandle bridge, double halfY) noexcept {
    auto resized = world.With<BoxComponent>(bridge, [&](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(BridgeHalfX, halfY, SlabHalfZ)).IsOk();
    });
    return resized && resized.Value();
}

inline bool TickTimes(AttachFixture& fixture, int count) noexcept {
    for (int i = 0; i < count; ++i) {
        if (!fixture.Tick()) {
            return false;
        }
    }

    return true;
}

// 편집 World의 나눠 짓는 전체 짓기를 끝낸다. 기다리던 맵 설정도 적용한다.
inline bool FinishEditorBuild(NavigationWorldSubsystem& navigation) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return navigation.FinishBuild(NumericLimits<uint32>::Max());
#else
    (void)navigation;
    return true;
#endif
}

// 설정 choice로 덮는 Actor를 놓는다(level이 비면 영구 Level).
inline ObjectHandle SpawnOverride(World& world, const MapChoice& choice,
                                  NavigationOverridePolicy policy, bool loadOnClient = false,
                                  ObjectHandle level = {}) noexcept {
    SpawnParams params;
    params.level = level;
    auto spawned = world.SpawnActorDeferred<NavigationSettingsOverride>(params);
    if (!spawned) {
        return {};
    }

    NamePool& names = *world.Objects().Names();
    auto filled = world.With<NavigationSettingsOverride>(
        spawned.Value(), [&](NavigationSettingsOverride& value) noexcept {
            value.policy = policy;
            value.loadOnClient = loadOnClient;
            return FillSettings(names, value.settings, choice);
        });
    const bool ready = filled && filled.Value() && world.FinishSpawning(spawned.Value());
    return ready ? spawned.Value() : ObjectHandle{};
}

// Walker와 Runner의 tile과 표면이 모두 든 다리 장면의 레벨 데이터다(offset만큼 옮김). 실패하면 비어
// 있다.
inline Array<uint8> BothAgentsData(const Vec3d& offset = Vec3d::Zero()) noexcept {
    Array<uint8> none(NavigationAllocator());
    AttachFixture source(StringView(WalkerRunnerLayer), WorldKind::Game, nullptr,
                         StringView(SavingLayer));
    if (!source.ready || !source.AddFloors(WideBridge, offset) || !source.world->BeginPlay()) {
        return none;
    }

    NavLevelDataWriter writer;
    const Box<double> boxes[] = {Box<double>(FloorsBox.min + offset, FloorsBox.max + offset)};
    NamePool* const names = source.world->Objects().Names();
    if (!writer.AddAgent(source.Navigation().AgentNavMesh(0), "Walker", boxes, names, true) ||
        !writer.AddAgent(source.Navigation().AgentNavMesh(1), "Runner", boxes, names, true)) {
        return none;
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Move(bytes.Value()) : Move(none);
}

// 맵 설정 choice를 든 Level을 저장한 byte다. 실패하면 비어 있다.
inline Array<uint8> SaveConfiguredMain(AttachFixture& fixture, const MapChoice& choice) noexcept {
    Array<uint8> none(NavigationAllocator());
    World& world = *fixture.world;
    auto created = world.CreateLevel("NavConfiguredMain");
    if (!created) {
        return none;
    }

    SpawnParams params;
    params.level = created.Value();
    auto settings = world.SpawnActor<WorldSettings>(params);
    if (!settings || !WriteChoice(world, settings.Value(), choice)) {
        return none;
    }

    auto graph =
        SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), created.Value());
    if (!graph || !world.DestroyLevel(created.Value()) || !world.Settle() ||
        !none.TryAppend(graph.Value().View())) {
        return Array<uint8>(NavigationAllocator());
    }

    return none;
}

inline LevelAdoptOptions ConfiguredMainOptions(Span<const uint8> data) noexcept {
    LevelAdoptOptions options;
    options.levelAsset = ConfiguredMap;
    options.navigationData = LevelNavigationData::Borrow(data);
    options.main = true;
    return options;
}

// 맵 설정 choice를 든 주 Level을 data와 함께 편입한다(레벨 로더처럼, 미리 알리는 예약 없이).
inline ObjectHandle AdoptConfiguredMain(AttachFixture& fixture, const MapChoice& choice,
                                        Span<const uint8> data) noexcept {
    const Array<uint8> graph = SaveConfiguredMain(fixture, choice);
    return graph.IsEmpty() ? ObjectHandle{}
                           : fixture.AdoptGraph(graph.View(), ConfiguredMainOptions(data));
}

} // namespace rocks::test::nav_map_settings_test_support
