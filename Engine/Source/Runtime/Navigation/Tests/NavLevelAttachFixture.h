#pragma once

// 레벨 navigation 데이터 붙이기 시험(NavLevelAttachTests.cpp·NavStreamedLevelTests.cpp)이 함께 쓰는
// 장면과 World다(Docs/Design/Navigation 5.5·8.6절): 바닥·다리 장면, 그 장면의 레벨 데이터,
// 레벨 로더 대신 데이터를 넘기는 편입, Warning 세기.
#include "../Private/NavDebugConfig.h"
#include "NavHeightfieldTestSupport.h"
#include "NavTestGeometry.h"

#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavLink.generated.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavModifierComponent.generated.h>
#include <Navigation/NavModifierComponent.h>
#include <Navigation/NavRelevantComponent.generated.h>
#include <Navigation/NavSettingsFingerprint.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Navigation/Testing/NavTestSubsystem.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Level.generated.h>
#include <World/Navigation/INavLinkCustom.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <string.h>

#include "NavHeightfieldTestComponent.h"
#include "NavLateTestComponent.h"

namespace rocks::test::nav_level_attach_fixture {

using nav_test_geometry::Bounds;
using nav_test_geometry::PathQuery;

inline constexpr double FloorHalfX = 450.0;      // cm(양쪽 바닥 반 길이)
inline constexpr double FloorHalfY = 500.0;      // cm
inline constexpr double FloorCenterX = 600.0;    // cm(바닥 사이 틈 300)
inline constexpr double SlabHalfZ = 10.0;        // cm(윗면 z = 0)
inline constexpr double BridgeHalfX = 200.0;     // cm
inline constexpr double NarrowBridge = 5.0;      // cm(반 폭 — 기본 agent가 못 지난다)
inline constexpr double WideBridge = 150.0;      // cm(반 폭 — 기본 agent가 지난다)
inline constexpr double PathEndX = 800.0;        // cm
inline const Vec3d VolumeScale(15.0, 10.0, 3.0); // 기본 반 크기 100 → 3000 × 2000 × 600
inline constexpr double WideFloorHalf = 3000.0;  // cm(넓은 바닥 반 크기 — tile 여럿)
inline const Vec3d WideVolumeScale(35.0, 35.0, 3.0);
// 넓은 바닥에만 있는 좌표의 점(cm — 기본 경계 밖)이다.
inline const Vec3d FarPoint(2800.0, 2800.0, 0.0);
// 시험 레벨 인스턴스 Guid 상위 값이다(편입마다 하위 값을 늘린다).
inline constexpr uint64 LevelInstanceHigh = 0x4E41564C45560000ull;
// 패키지 레벨 AssetId 상위 값이다.
inline constexpr uint64 LevelAssetHigh = 0x4E4156504B470000ull;
// AdoptMain·AdoptCell이 편입하는 맵이다.
inline constexpr AssetId StreamedMap{Guid{LevelAssetHigh, 100}};

inline constexpr const char* DynamicLayer =
    R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";
inline constexpr const char* ModifiersOnlyLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly" } })";
// 셀 tile을 편입하고 내릴 때 한 번에 붙이고 뗀다. AttachFixture가 엔진 층으로 깔고, 나눠 붙이는
// 시험(NavStreamedAttachTests.cpp)은 자기 층으로 덮는다.
inline constexpr const char* AtOnceLayer = R"({ "Navigation": { "maxStreamedTilesPerTick": 0 } })";
// 저장할 데이터를 짓는 World의 엔진 층이다. 표면을 함께 만든다.
inline constexpr const char* SavingLayer = R"({
  "Navigation": { "maxStreamedTilesPerTick": 0, "runtimeGeneration": "DynamicModifiersOnly" }
})";
// 활성 tile 모드(invoker 둘레만 짓기)의 ModifiersOnly다(레벨 데이터를 붙이지 않는다).
inline constexpr const char* InvokerModifiersOnlyLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly", "generateOnlyAroundInvokers": true }
})";
// 구멍(area 없음 = Null) modifier volume 배율이다(기본 반 크기 100 → 200 × 400 × 600 — 다리 폭을
// 덮는다).
inline const Vec3d HoleScale(1.0, 2.0, 3.0);
// 시험 Tick 길이(초)다.
inline constexpr double TickSeconds = 1.0 / 60.0;
// 이름 붙은 기본 크기 agent 하나와 반경이 다른 같은 이름 agent다(지문이 다르다).
inline constexpr const char* WalkerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Walker" } ] }
})";
inline constexpr const char* WideWalkerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Walker", "agent": { "radius": 60 } } ] }
})";
// WalkerLayer의 Walker와 반경이 다른 Runner를 함께 짓는다.
inline constexpr const char* WalkerRunnerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";

inline bool Contains(StringView text, const char* needle) noexcept {
    const usize needleBytes = strlen(needle);
    for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
        if (memcmp(text.Data() + start, needle, needleBytes) == 0) {
            return true;
        }
    }

    return false;
}

class WarningCounter final : public RuntimeLogSink {
public:
    explicit WarningCounter(const char* needle) noexcept : needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && Contains(event.message, needle_)) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;

private:
    const char* needle_;
};

// needle이 든 Warning을 센다(설치하는 동안만).
struct CapturedWarnings {
    explicit CapturedWarnings(const char* needle) noexcept
        : counter(needle), logs(allocator, Config()) {
        ready = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    WarningCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    bool ready = false;
};

// 물리 장면이 있는 편집 World를 고른다(링크의 떨어짐 투영이 바닥을 맞힌다).
struct PhysicsEditorWorld {};

// 디버그 표시를 보는 World를 고른다. 콘솔로 CVar를 바꿀 수 있다.
struct DebugDrawWorld {
    WorldKind kind = WorldKind::Game;
    StringView layer = {};
    // 거짓이면 World에 LineBatchSubsystem이 없다.
    bool lines = true;
    // 거짓이면 World에 DebugTextSubsystem이 없다.
    bool texts = true;
    // 참이면 시험용 Actor를 돌리는 NavTestSubsystem도 둔다.
    bool navTests = false;
    // 참이면 에디터의 선택을 쥐는 RenderSceneSubsystem도 둔다.
    bool selection = false;
    // 거짓이면 World에 설정 문맥이 없다.
    bool configured = true;
    // tile job을 도는 worker다. fixture보다 오래 산다.
    WorkerScheduler* scheduler = nullptr;
};

struct AttachFixture {
    explicit AttachFixture(const DebugDrawWorld& options) noexcept
        : types(allocator), modules(types, allocator),
          settings(rocks::test::config::DevelopmentRules()) {
        rocks::config::ConfigContext& context = settings.Context();
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterNavigationTypes(modules).IsOk() &&
                     RegisterWorldTypes(settings.registration).IsOk() &&
                     RegisterNavigationTypes(settings.registration).IsOk() &&
                     context.RegisterSettings<NavigationSettings>().IsOk() &&
                     navigation::RegisterNavDebugConfig(context).IsOk() &&
                     context
                         .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                       "<engine>", StringView(AtOnceLayer))
                         .IsOk() &&
                     (options.layer.IsEmpty() ||
                      context
                          .AddLayerText(rocks::config::ConfigLayer::Project, "Project.json5",
                                        "Engine", "<project>", options.layer)
                          .IsOk()) &&
                     context.Sync().IsOk();
        // navigation이 앞이어도 디버그 표시 Subsystem이 먼저 초기화되어야 한다.
        usize count = 0;
        subsystemTypes[count++] = NavigationWorldSubsystem::Type();
        if (options.lines) {
            subsystemTypes[count++] = LineBatchSubsystem::Type();
        }

        if (options.texts) {
            subsystemTypes[count++] = DebugTextSubsystem::Type();
        }

        if (options.navTests) {
            subsystemTypes[count++] = NavTestSubsystem::Type();
        }

        if (options.selection) {
            subsystemTypes[count++] = RenderSceneSubsystem::Type();
        }

        CreateWorld(Span<const WorldSubsystemType>(subsystemTypes, count), options.kind,
                    options.scheduler, options.configured ? &context : nullptr);
    }

    explicit AttachFixture(PhysicsEditorWorld) noexcept
        : types(allocator), modules(types, allocator) {
        rocks::config::ConfigContext& context = settings.Context();
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterNavigationTypes(modules).IsOk() &&
                     RegisterWorldTypes(settings.registration).IsOk() &&
                     RegisterCollisionTypes(settings.registration).IsOk() &&
                     RegisterNavigationTypes(settings.registration).IsOk() &&
                     context.RegisterSettings<CollisionSettings>().IsOk() &&
                     context.RegisterSettings<NavigationSettings>().IsOk() &&
                     navigation::RegisterNavDebugConfig(context).IsOk() &&
                     context
                         .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                       "<engine>", StringView(nav_test_geometry::ProfileLayer))
                         .IsOk() &&
                     context.Sync().IsOk();
        subsystemTypes[0] = PhysicsWorldSubsystem::Type();
        subsystemTypes[1] = NavigationWorldSubsystem::Type();
        CreateWorld(Span<const WorldSubsystemType>(subsystemTypes, 2), WorldKind::Editor, nullptr,
                    &settings.Context());
    }

    // scheduler가 있으면 World scheduler(tile job)다(fixture보다 오래 산다).
    explicit AttachFixture(StringView layer = {}, WorldKind kind = WorldKind::Game,
                           WorkerScheduler* scheduler = nullptr,
                           StringView engineLayer = StringView(AtOnceLayer)) noexcept
        : types(allocator), modules(types, allocator) {
        rocks::config::ConfigContext& context = settings.Context();
        registered =
            RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk() &&
            RegisterWorldTypes(settings.registration).IsOk() &&
            RegisterNavigationTypes(settings.registration).IsOk() &&
            context.RegisterSettings<NavigationSettings>().IsOk() &&
            navigation::RegisterNavDebugConfig(context).IsOk() &&
            context
                .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                              "<engine>", engineLayer)
                .IsOk() &&
            (layer.IsEmpty() || context
                                    .AddLayerText(rocks::config::ConfigLayer::Project,
                                                  "Project.json5", "Engine", "<project>", layer)
                                    .IsOk()) &&
            context.Sync().IsOk();
        subsystemTypes[0] = NavigationWorldSubsystem::Type();
        CreateWorld(Span<const WorldSubsystemType>(subsystemTypes, 1), kind, scheduler,
                    &settings.Context());
    }

    ~AttachFixture() {
        world.Reset();
        while (testTokenCount != 0) {
            CHECK(types.Unregister(testTokens[--testTokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // heightfield 시험 컴포넌트를 쓸 수 있게 한다(AddField 앞에 한 번).
    bool RegisterFields() noexcept {
        return RegisterTestClass<nav_heightfield::NavFieldActor>() &&
               RegisterTestClass<nav_heightfield::NavFieldComponent>();
    }

    // 형상이 늦게 오는 시험 컴포넌트를 쓸 수 있게 한다(그 컴포넌트를 놓기 앞에 한 번).
    bool RegisterLateComponent() noexcept {
        return RegisterTestClass<nav_late::NavLateComponent>();
    }

    template <class T>
    bool RegisterTestClass() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token) {
            return false;
        }

        testTokens[testTokenCount++] = token.Value();
        return true;
    }

    // location에 첫 샘플을 둔 heightfield다(level이 비면 영구 Level).
    bool AddField(SharedPtr<HeightfieldData>&& samples, const Vec3d& location,
                  ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<nav_heightfield::NavFieldActor>(params);
        if (!actor || !samples) {
            return false;
        }

        auto added = world->AddComponent<nav_heightfield::NavFieldComponent>(actor.Value());
        if (!added) {
            return false;
        }

        auto placed = world->With<nav_heightfield::NavFieldComponent>(
            added.Value(), [&](nav_heightfield::NavFieldComponent& field) noexcept {
                const bool ready =
                    field.SetCollisionProfileName(nav_test_geometry::BlockProfileName).IsOk() &&
                    field.SetRelativeLocation(location).IsOk();
                field.SetSamples(Move(samples));
                return ready;
            });
        return placed && placed.Value();
    }

    // World를 만들고 초기화한다. 생성자만 부른다. 타입 등록이 실패했으면 ready는 거짓이다.
    void CreateWorld(Span<const WorldSubsystemType> subsystems, WorldKind kind,
                     WorkerScheduler* scheduler, rocks::config::ConfigContext* context) noexcept {
        WorldDesc desc;
        desc.name = "NavigationLevelAttach";
        desc.context = {0x4e41564cull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.gcScheduler = scheduler;
        desc.subsystems = subsystems;
        desc.settings = context;
        desc.objects.names = &settings.names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk() && registered;
        }
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return *world->GetSubsystem<NavigationWorldSubsystem>();
    }

    // level이 비면 영구 Level에 놓는다.
    bool AddBox(const Vec3d& location, const Vec3d& half, ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<Actor>(params);
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<BoxComponent>(actor.Value());
        if (!added) {
            return false;
        }

        auto placed = world->With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
            // 위치 먼저: ModifiersOnly는 형상 이동을 알리지 않으므로 마지막 값 바뀜(편입 창 다시
            // 고정)이 최종 위치를 본다.
            return box.SetRelativeLocation(location).IsOk() && box.SetBoxExtent(half).IsOk();
        });
        return placed && placed.Value();
    }

    // 왼쪽·오른쪽 바닥, 반 폭 bridgeHalfY인 다리, 그것을 덮는 경계 volume이다(offset만큼 옮김,
    // level이 비면 영구 Level).
    bool AddFloors(double bridgeHalfY, const Vec3d& offset = Vec3d::Zero(),
                   ObjectHandle level = {}) noexcept {
        const Vec3d floorHalf(FloorHalfX, FloorHalfY, SlabHalfZ);
        return AddBox(offset + Vec3d(-FloorCenterX, 0.0, -SlabHalfZ), floorHalf, level) &&
               AddBox(offset + Vec3d(FloorCenterX, 0.0, -SlabHalfZ), floorHalf, level) &&
               AddBox(offset + Vec3d(0.0, 0.0, -SlabHalfZ),
                      Vec3d(BridgeHalfX, bridgeHalfY, SlabHalfZ), level) &&
               world
                   ->SpawnActor<NavMeshBoundsVolume>(
                       SpawnParams::At(Transform(Quatd::Identity(), offset, VolumeScale), level))
                   .IsOk();
    }

    // at에 구멍 modifier volume을 놓는다(level이 비면 영구 Level). Actor다(실패면 빈 handle).
    ObjectHandle AddHole(const Vec3d& at, ObjectHandle level = {},
                         const Vec3d& scale = HoleScale) noexcept {
        auto spawned = world->SpawnActor<NavModifierVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), at, scale), level));
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    bool Tick() noexcept {
        return world->Tick(TickSeconds).IsOk();
    }

    // 레벨 로더(LevelAdopt)처럼 배치를 마친 편입을 알린다(편입 창을 닫는다 — 5.5절 NV5d).
    void FinishAdoption(ObjectHandle level) noexcept {
        Navigation().OnLevelAdopted(level);
    }

    // Actor 파괴는 Tick 끝에 해제를 알리므로 다음 Tick이 다시 짓는다(두 Tick).
    bool TickAfterDestroy() noexcept {
        return Tick() && Tick();
    }

    // 넓은 바닥과 그것을 덮는 경계 volume이다(level이 비면 영구 Level).
    bool AddWideFloor(ObjectHandle level = {}) noexcept {
        return AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ),
                      level) &&
               world
                   ->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
                       Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale), level))
                   .IsOk();
    }

    // 빈 Level을 저장했다 다시 읽어 data와 함께 편입한다(레벨 로더 대신). asset이 비지 않으면
    // 패키지 레벨이다.
    ObjectHandle AdoptLevel(Span<const uint8> data, AssetId asset = {}) noexcept {
        return AdoptLevelData(LevelNavigationData::Borrow(data), asset);
    }

    // AdoptLevel과 같되 byte를 쥔 데이터를 넘길 수 있다.
    ObjectHandle AdoptLevelData(LevelNavigationData&& data, AssetId asset = {}) noexcept {
        // 원본 Level은 하나를 만들어 두고 매번 다시 읽는다(다시 읽은 객체는 새것이다).
        if (source.IsNull()) {
            auto created = world->CreateLevel("NavDataLevel");
            if (!created) {
                return {};
            }

            source = created.Value();
        }

        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), source);
        if (!bytes) {
            return {};
        }

        LevelAdoptOptions options;
        options.levelInstanceGuid = Guid{LevelInstanceHigh, ++levelCount};
        options.levelAsset = asset;
        options.navigationData = Move(data);
        options.levelTransform = levelTransform;
        return AdoptGraph(bytes.Value().View(), Move(options));
    }

    // 셀을 스트리밍하는 맵(StreamedMap)의 주 Level을 data와 함께 편입한다.
    ObjectHandle AdoptMain(Span<const uint8> data) noexcept {
        return AdoptMainData(LevelNavigationData::Borrow(data));
    }

    // AdoptMain과 같되 낡음 표시가 있는 데이터를 넘길 수 있다.
    ObjectHandle AdoptMainData(LevelNavigationData&& data) noexcept {
        if (mainGraph.IsEmpty() && !MakeMainGraph()) {
            return {};
        }

        LevelAdoptOptions options;
        options.levelAsset = StreamedMap;
        options.navigationData = Move(data);
        options.main = true;
        return AdoptGraph(mainGraph.View(), Move(options));
    }

    // 그 맵의 셀 cell을 빈 Level로 편입한다. data는 셀 데이터이고, 비면 tile이 없는 셀이다.
    ObjectHandle AdoptCell(Span<const uint8> data, int32 cell) noexcept {
        return AdoptCellWith(data, cell, true);
    }

    // 저장한 navmesh에 들지 않은 셀(층에 든 셀)을 편입한다. 자기 tile이 없다.
    ObjectHandle AdoptLayeredCell(int32 cell) noexcept {
        return AdoptCellWith({}, cell, false);
    }

    // baseNavigation이면 저장한 navmesh가 담은 셀이다(8.7.1절).
    ObjectHandle AdoptCellWith(Span<const uint8> data, int32 cell, bool baseNavigation) noexcept {
        return AdoptCellData(LevelNavigationData::Borrow(data), cell, baseNavigation);
    }

    // AdoptCellWith와 같되 byte를 쥔 데이터를 넘길 수 있다.
    ObjectHandle AdoptCellData(LevelNavigationData&& data, int32 cell,
                               bool baseNavigation) noexcept {
        if (source.IsNull()) {
            auto created = world->CreateLevel("NavDataLevel");
            if (!created) {
                return {};
            }

            source = created.Value();
        }

        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), source);
        if (!bytes) {
            return {};
        }

        LevelAdoptOptions options;
        options.levelAsset = StreamedMap;
        options.navigationData = Move(data);
        options.streamingCell = cell;
        options.baseNavigation = baseNavigation;
        return AdoptGraph(bytes.Value().View(), Move(options));
    }

    // 저장한 Level을 다시 읽어 options로 편입한다.
    ObjectHandle AdoptGraph(Span<const uint8> graph, LevelAdoptOptions&& options) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return {};
        }

        ObjectGraphLoadOptions loadOptions;
        loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(allocator, world->Objects(), types, world->Access(), graph,
                                      loadOptions);
        if (!loaded) {
            return {};
        }

        auto adopted = world->AdoptLevel(Move(loaded.Value()), Move(options));
        return adopted ? adopted.Value().level : ObjectHandle{};
    }

    // 스트리밍을 켠 WorldSettings 하나가 든 Level을 mainGraph에 저장한다. 읽은 Actor와 Entity
    // Guid가 겹치지 않게 원본은 지운다.
    bool MakeMainGraph() noexcept {
        auto created = world->CreateLevel("NavMainLevel");
        if (!created) {
            return false;
        }

        // 편집 World는 Level을 만들 때 WorldSettings도 둔다. 게임 World는 두지 않는다.
        ObjectHandle settingsActor = world->LevelWorldSettings(created.Value());
        if (settingsActor.IsNull()) {
            SpawnParams params;
            params.level = created.Value();
            auto spawned = world->SpawnActor<WorldSettings>(params);
            if (!spawned) {
                return false;
            }

            settingsActor = spawned.Value();
        }

        if (!world->With<WorldSettings>(settingsActor, [](WorldSettings& value) noexcept {
                value.streaming.enabled = true;
            })) {
            return false;
        }

        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), created.Value());
        if (!bytes || !world->DestroyLevel(created.Value()) || !world->Settle()) {
            return false;
        }

        mainGraph = Move(bytes.Value());
        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken testTokens[3] = {};
    usize testTokenCount = 0;
    bool registered = false;
    bool ready = false;
    uint64 levelCount = 0;
    // AdoptLevel이 넘기는 레벨 Transform이다(Docs/Design/Prefab 16.42절 T6 시험 — 기본 항등).
    Transform levelTransform{};
    ObjectHandle source;
    Array<uint8> mainGraph{NavigationAllocator()};
    rocks::test::config::ConfigFixture settings;
    WorldSubsystemType subsystemTypes[5];
    UniquePtr<World> world;
};

// at에 nav 관여 컴포넌트(구멍)를 든 Actor를 놓는다. 주인 상자는 navigation에 관여하지 않으므로
// 구멍은 컴포넌트의 기본 상자(반 100 cm)다. 실패면 빈 handle이다.
inline ObjectHandle SpawnRelevantHole(AttachFixture& fixture, const Vec3d& at,
                                      ObjectHandle level) noexcept {
    SpawnParams params;
    params.level = level;
    auto actor = fixture.world->SpawnActor<Actor>(params);
    if (!actor) {
        return {};
    }

    auto box = fixture.world->AddComponent<BoxComponent>(actor.Value());
    if (!box) {
        return {};
    }

    auto rooted = fixture.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(box.Value()).IsOk();
    });
    auto placed = fixture.world->With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        value.SetCanEverAffectNavigation(false);
        return value.SetRelativeLocation(at).IsOk();
    });
    const bool made = rooted && rooted.Value() && placed && placed.Value() &&
                      fixture.world->AddComponent<NavModifierComponent>(actor.Value()).IsOk();
    return made ? actor.Value() : ObjectHandle{};
}

// SpawnRelevantHole로 놓은 Actor를 옮긴다.
inline bool MoveRelevantHole(AttachFixture& fixture, ObjectHandle actor, const Vec3d& to) noexcept {
    auto root = fixture.world->With<Actor>(
        actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return false;
    }

    auto moved = fixture.world->With<BoxComponent>(root.Value(), [&](BoxComponent& box) noexcept {
        return box.SetRelativeLocation(to).IsOk();
    });
    return moved && moved.Value();
}

// proxy의 링크를 links로 바꾼다.
inline bool SetProxyLinks(AttachFixture& fixture, ObjectHandle proxy,
                          Span<const NavLink> links) noexcept {
    auto component = fixture.world->With<NavLinkProxy>(
        proxy, [](NavLinkProxy& value) noexcept { return value.LinkComponentHandle(); });
    if (!component) {
        return false;
    }

    auto set = fixture.world->With<NavLinkComponent>(
        component.Value(),
        [&](NavLinkComponent& value) noexcept { return value.SetLinks(links).IsOk(); });
    return set && set.Value();
}

// build가 장면을 놓은 Game World를 짓고, agent 0 navmesh에서 그 경계 상자의 레벨 데이터를 쓴다.
// layer가 갱신 방식을 정하지 않으면 표면도 담는다.
template <class Build>
Array<uint8> LevelData(const Box<double>& box, Build&& build, StringView layer = {},
                       StringView agentName = {}) noexcept {
    Array<uint8> none(NavigationAllocator());
    AttachFixture source(layer, WorldKind::Game, nullptr, StringView(SavingLayer));
    if (!source.ready || !build(source) || !source.world->BeginPlay()) {
        return none;
    }

    NavLevelDataWriter writer;
    const Box<double> boxes[] = {box};
    const NavMesh& navMesh = source.Navigation().AgentNavMesh(0);
    if (!writer.AddAgent(navMesh, agentName, boxes, source.world->Objects().Names(),
                         NavMeshBuilder::KeepsSurfaces(navMesh))) {
        return none;
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Move(bytes.Value()) : Move(none);
}

inline const Box<double> FloorsBox = Bounds(-1500.0, -1000.0, -300.0, 1500.0, 1000.0, 300.0);
inline const Box<double> WideBox = Bounds(-3500.0, -3500.0, -300.0, 3500.0, 3500.0, 300.0);

inline Array<uint8> BridgeData(double bridgeHalfY, StringView layer = {},
                               StringView agentName = {}) noexcept {
    return LevelData(
        FloorsBox, [&](AttachFixture& f) noexcept { return f.AddFloors(bridgeHalfY); }, layer,
        agentName);
}

inline bool Crosses(NavigationSystem& navigation, const Vec3d& offset = Vec3d::Zero()) noexcept {
    const NavPathResult path = navigation.FindPath(
        PathQuery(offset + Vec3d(-PathEndX, 0.0, 0.0), offset + Vec3d(PathEndX, 0.0, 0.0)));
    return path.result == NavQueryResult::Success && !path.partial;
}

inline Array<uint8> TileBytes(const NavMesh& navMesh) noexcept {
    Array<uint8> bytes(NavigationAllocator());
    (void)navigation::AppendTileBytes(navMesh, bytes);
    return bytes;
}

inline bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    return !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// point가 든 tile 좌표다(Recast 축 — x = −(X − ox) / w, y = −(Y − oy) / w).
inline NavTileCoord TileAt(const NavMesh& navMesh, const Vec3d& point, double tileWidth) noexcept {
    const Vec3d origin = navMesh.Origin();
    return NavTileCoord{static_cast<int32>(math::Floor(-(point.x - origin.x) / tileWidth)),
                        static_cast<int32>(math::Floor(-(point.y - origin.y) / tileWidth))};
}

// 기본 tile 너비(cm — trunc(1000 / 19) × 19)다.
inline constexpr double DefaultTileWidth = 988.0;
// 둘째 레벨 장면의 위치다(cm — X·Y는 tile 격자, Z는 cell 높이 10의 배수라 원점 차이가 맞는다).
inline const Vec3d ShiftedLevel(4.0 * DefaultTileWidth, -2.0 * DefaultTileWidth, 500.0);
// job·대기가 끝날 때까지 도는 Tick 상한이다.
inline constexpr int MaxSettleTicks = 64;
// smart link 레벨 데이터 장면: 좁은 다리(지날 수 없음) 위 틈을 건너는 smart link다. 두 World가 같은
// Entity ID로 proxy를 놓으면 같은 link id다(저장 id는 subobject 이름에서 정해진다 —
// AiRuntime 10.4절).
inline constexpr double SmartLevelLinkX = 250.0;
inline constexpr double SmartLevelLinkZ = 10.0;
inline const Guid SmartLevelLinkEntity{0x534d4c4b454e5459ull, 1};

// 영구 Level에 smart link proxy를 놓는다(관여·켬). smart link 컴포넌트다(실패면 빈 handle).
inline ObjectHandle SpawnSmartLevelLink(AttachFixture& fixture, bool enabled) noexcept {
    SpawnParams params;
    params.entityGuid = SmartLevelLinkEntity;
    auto proxy = fixture.world->SpawnActor<NavLinkProxy>(params);
    if (!proxy) {
        return {};
    }

    ObjectHandle root;
    ObjectHandle smart;
    (void)fixture.world->With<NavLinkProxy>(proxy.Value(), [&](NavLinkProxy& value) noexcept {
        root = value.LinkComponentHandle();
        smart = value.SmartLinkComponentHandle();
    });
    auto cleared = fixture.world->With<NavLinkComponent>(
        root, [](NavLinkComponent& value) noexcept { return value.SetLinks({}).IsOk(); });
    auto placed = fixture.world->With<NavLinkCustomComponent>(
        smart, [enabled](NavLinkCustomComponent& link) noexcept {
            link.SetLinkData(Vec3d(-SmartLevelLinkX, 0.0, SmartLevelLinkZ),
                             Vec3d(SmartLevelLinkX, 0.0, SmartLevelLinkZ),
                             NavLinkDirection::BothWays);
            link.SetNavigationRelevancy(true);
            link.SetEnabled(enabled);
        });
    return cleared && cleared.Value() && placed ? smart : ObjectHandle{};
}

inline Array<uint8> SmartLinkLevelData(bool enabled) noexcept {
    return LevelData(FloorsBox, [enabled](AttachFixture& f) noexcept {
        return f.AddFloors(NarrowBridge) && !SpawnSmartLevelLink(f, enabled).IsNull();
    });
}

} // namespace rocks::test::nav_level_attach_fixture
