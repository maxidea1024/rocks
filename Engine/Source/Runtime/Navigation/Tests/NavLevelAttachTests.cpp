// 레벨 navigation 데이터 붙이기 시험이다(Docs/Design/Navigation 5.4·5.5절 NV5a2): 편입한 레벨
// 데이터가 형상 빌드를 대신함(BeginPlay에 짓지 않음, Rebuild 거부, 떼면 미상주 좌표), 형상·레벨
// tile 쌓기와 되돌리기(맨 위·가운데 떼기), 자리 키우기, 붙이는 World(Static·ModifiersOnly Game
// World — Dynamic·Editor·활성 tile 모드 제외), 쓸 수 없는 데이터(손상·모르는 agent·다른 설정),
// 데이터 없는 레벨 Warning(빌드 전·후), 원점이 다른 레벨 재배치, 저장 쪽 ExportLevelData 왕복과
// 걷는 영역 없음 표지, 미상주 tile 결과(NV5c), ModifiersOnly 데이터 tile 다시 짓기(NV5d — link 포함
// NV6a2).
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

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
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Navigation/INavLinkCustom.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <string.h>

namespace rocks::test::nav_level_attach_tests_file {

using nav_test_geometry::Bounds;
using nav_test_geometry::PathQuery;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::QueryGate;
using nav_tile_job_gate::QueryHooksScope;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;

namespace {

constexpr double FloorHalfX = 450.0;      // cm(양쪽 바닥 반 길이)
constexpr double FloorHalfY = 500.0;      // cm
constexpr double FloorCenterX = 600.0;    // cm(바닥 사이 틈 300)
constexpr double SlabHalfZ = 10.0;        // cm(윗면 z = 0)
constexpr double BridgeHalfX = 200.0;     // cm
constexpr double NarrowBridge = 5.0;      // cm(반 폭 — 기본 agent가 못 지난다)
constexpr double WideBridge = 150.0;      // cm(반 폭 — 기본 agent가 지난다)
constexpr double PathEndX = 800.0;        // cm
const Vec3d VolumeScale(15.0, 10.0, 3.0); // 기본 반 크기 100 → 3000 × 2000 × 600
constexpr double WideFloorHalf = 3000.0;  // cm(넓은 바닥 반 크기 — tile 여럿)
const Vec3d WideVolumeScale(35.0, 35.0, 3.0);
// 넓은 바닥에만 있는 좌표의 점(cm — 기본 경계 밖)이다.
const Vec3d FarPoint(2800.0, 2800.0, 0.0);
// 시험 레벨 인스턴스 Guid 상위 값이다(편입마다 하위 값을 늘린다).
constexpr uint64 LevelInstanceHigh = 0x4E41564C45560000ull;
// 패키지 레벨 AssetId 상위 값이다.
constexpr uint64 LevelAssetHigh = 0x4E4156504B470000ull;

constexpr const char* DynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";
constexpr const char* ModifiersOnlyLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly" } })";
// 활성 tile 모드(invoker 둘레만 짓기)의 ModifiersOnly다(레벨 데이터를 붙이지 않는다).
constexpr const char* InvokerModifiersOnlyLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly", "generateOnlyAroundInvokers": true }
})";
// 구멍(area 없음 = Null) modifier volume 배율이다(기본 반 크기 100 → 200 × 400 × 600 — 다리 폭을
// 덮는다).
const Vec3d HoleScale(1.0, 2.0, 3.0);
// 시험 Tick 길이(초)다.
constexpr double TickSeconds = 1.0 / 60.0;
// 이름 붙은 기본 크기 agent 하나와 반경이 다른 같은 이름 agent다(지문이 다르다).
constexpr const char* WalkerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Walker" } ] }
})";
constexpr const char* WideWalkerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Walker", "agent": { "radius": 60 } } ] }
})";
// WalkerLayer의 Walker와 반경이 다른 Runner를 함께 짓는다.
constexpr const char* WalkerRunnerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";

bool Contains(StringView text, const char* needle) noexcept {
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

struct AttachFixture {
    // scheduler가 있으면 World scheduler(tile job)다(fixture보다 오래 산다).
    explicit AttachFixture(StringView layer = {}, WorldKind kind = WorldKind::Game,
                           WorkerScheduler* scheduler = nullptr) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk();
        if (!layer.IsEmpty()) {
            rocks::config::ConfigContext& context = settings.Context();
            registered = registered && RegisterWorldTypes(settings.registration).IsOk() &&
                         RegisterNavigationTypes(settings.registration).IsOk() &&
                         context.RegisterSettings<NavigationSettings>().IsOk() &&
                         context
                             .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5",
                                           "Engine", "<engine>", layer)
                             .IsOk() &&
                         context.Sync().IsOk();
        }

        subsystemTypes[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavigationLevelAttach";
        desc.context = {0x4e41564cull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.gcScheduler = scheduler;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = layer.IsEmpty() ? nullptr : &settings.Context();
        desc.objects.names = &settings.names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        ready = registered && created.IsOk();
        if (created) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk();
        }
    }

    ~AttachFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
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
        // 원본 Level은 하나를 만들어 두고 매번 다시 읽는다(다시 읽은 객체는 새것이다).
        if (source.IsNull()) {
            auto created = world->CreateLevel("NavDataLevel");
            if (!created) {
                return {};
            }

            source = created.Value();
        }

        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), source);
        auto permit = world->BeginExternalCreation();
        if (!bytes || !permit) {
            return {};
        }

        ObjectGraphLoadOptions loadOptions;
        loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                                      bytes.Value().View(), loadOptions);
        if (!loaded) {
            return {};
        }

        LevelAdoptOptions options;
        options.levelInstanceGuid = Guid{LevelInstanceHigh, ++levelCount};
        options.levelAsset = asset;
        options.navigationData = data;
        options.levelTransform = levelTransform;
        auto adopted = world->AdoptLevel(Move(loaded.Value()), Move(options));
        return adopted ? adopted.Value().level : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    bool ready = false;
    uint64 levelCount = 0;
    // AdoptLevel이 넘기는 레벨 Transform이다(Docs/Design/Prefab 16.42절 T6 시험 — 기본 항등).
    Transform levelTransform{};
    ObjectHandle source;
    rocks::test::config::ConfigFixture settings;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
};

// build가 장면을 놓은 Game World를 짓고, agent 0 navmesh에서 그 경계 상자의 레벨 데이터를 쓴다.
template <class Build>
Array<uint8> LevelData(const Box<double>& box, Build&& build, StringView layer = {},
                       StringView agentName = {}) noexcept {
    Array<uint8> none(NavigationAllocator());
    AttachFixture source(layer);
    if (!source.ready || !build(source) || !source.world->BeginPlay()) {
        return none;
    }

    NavLevelDataWriter writer;
    const Box<double> boxes[] = {box};
    if (!writer.AddAgent(source.Navigation().AgentNavMesh(0), agentName, boxes,
                         source.world->Objects().Names())) {
        return none;
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Move(bytes.Value()) : Move(none);
}

const Box<double> FloorsBox = Bounds(-1500.0, -1000.0, -300.0, 1500.0, 1000.0, 300.0);
const Box<double> WideBox = Bounds(-3500.0, -3500.0, -300.0, 3500.0, 3500.0, 300.0);

Array<uint8> BridgeData(double bridgeHalfY, StringView layer = {},
                        StringView agentName = {}) noexcept {
    return LevelData(
        FloorsBox, [&](AttachFixture& f) noexcept { return f.AddFloors(bridgeHalfY); }, layer,
        agentName);
}

bool Crosses(NavigationSystem& navigation, const Vec3d& offset = Vec3d::Zero()) noexcept {
    const NavPathResult path = navigation.FindPath(
        PathQuery(offset + Vec3d(-PathEndX, 0.0, 0.0), offset + Vec3d(PathEndX, 0.0, 0.0)));
    return path.result == NavQueryResult::Success && !path.partial;
}

Array<uint8> TileBytes(const NavMesh& navMesh) noexcept {
    Array<uint8> bytes(NavigationAllocator());
    (void)navigation::AppendTileBytes(navMesh, bytes);
    return bytes;
}

bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    return !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// point가 든 tile 좌표다(Recast 축 — x = −(X − ox) / w, y = −(Y − oy) / w).
NavTileCoord TileAt(const NavMesh& navMesh, const Vec3d& point, double tileWidth) noexcept {
    const Vec3d origin = navMesh.Origin();
    return NavTileCoord{static_cast<int32>(math::Floor(-(point.x - origin.x) / tileWidth)),
                        static_cast<int32>(math::Floor(-(point.y - origin.y) / tileWidth))};
}

// layer(비면 설정 없음)가 짓는 agent 지문 표다(쿠킹 검사가 쓰는 것). 실패하면 빈 표다.
Array<NavAgentFingerprint> Fingerprints(StringView layer) noexcept {
    Array<NavAgentFingerprint> out(NavigationAllocator());
    rocks::test::config::ConfigFixture settings;
    const NavigationSettings* found = nullptr;
    if (!layer.IsEmpty()) {
        rocks::config::ConfigContext& context = settings.Context();
        const bool registered = RegisterWorldTypes(settings.registration).IsOk() &&
                                RegisterNavigationTypes(settings.registration).IsOk() &&
                                context.RegisterSettings<NavigationSettings>().IsOk() &&
                                context
                                    .AddLayerText(rocks::config::ConfigLayer::Engine,
                                                  "Engine.json5", "Engine", "<engine>", layer)
                                    .IsOk() &&
                                context.Sync().IsOk();
        if (!registered) {
            return out;
        }

        found = static_cast<const NavigationSettings*>(
            context.FindSettings(GeneratedType<NavigationSettings>::Id()));
        if (found == nullptr) {
            return out;
        }
    }

    if (!NavSettingsFingerprints(found, settings.names, out)) {
        out.Clear();
    }

    return out;
}

bool NameIs(const String& name, const char* expected) noexcept {
    return name.ByteCount() == strlen(expected) && Contains(name.View(), expected);
}

// 기본 tile 너비(cm — trunc(1000 / 19) × 19)다.
constexpr double DefaultTileWidth = 988.0;
// 둘째 레벨 장면의 위치다(cm — X·Y는 tile 격자, Z는 cell 높이 10의 배수라 원점 차이가 맞는다).
const Vec3d ShiftedLevel(4.0 * DefaultTileWidth, -2.0 * DefaultTileWidth, 500.0);
// 투영 높이 허용 오차다(cm — detail mesh 높이 오차보다 넉넉하다).
constexpr double HeightTolerance = 20.0;

} // namespace

// smart link 레벨 데이터 장면: 좁은 다리(지날 수 없음) 위 틈을 건너는 smart link다. 두 World가 같은
// Entity ID로 proxy를 놓으면 같은 link id다(저장 id는 subobject 이름에서 정해진다 —
// AiRuntime 10.4절).
constexpr double SmartLevelLinkX = 250.0;
constexpr double SmartLevelLinkZ = 10.0;
const Guid SmartLevelLinkEntity{0x534d4c4b454e5459ull, 1};

// 영구 Level에 smart link proxy를 놓는다(관여·켬). smart link 컴포넌트다(실패면 빈 handle).
ObjectHandle SpawnSmartLevelLink(AttachFixture& fixture, bool enabled) noexcept {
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

Array<uint8> SmartLinkLevelData(bool enabled) noexcept {
    return LevelData(FloorsBox, [enabled](AttachFixture& f) noexcept {
        return f.AddFloors(NarrowBridge) && !SpawnSmartLevelLink(f, enabled).IsNull();
    });
}

void SetSmartLevelLinkEnabled(AttachFixture& fixture, ObjectHandle link, bool enabled) noexcept {
    CHECK(fixture.world->With<NavLinkCustomComponent>(
        link, [enabled](NavLinkCustomComponent& value) noexcept { value.SetEnabled(enabled); }));
}

// 레벨 데이터의 smart link(Docs/Design/Navigation 6.11절 ND48·ND49): 켬·끔과 관계없이 같은 byte로
// 쓴다. 주인 없이 붙이면 닫혀 있고 편입 끝에 Warning 한 번이다. 같은 id의 link가 있으면 열리고,
// 떼었다 다시 붙인 tile은 붙이는 자리에서 표의 지금 상태로 칠해진다.
TEST(NavLevelAttach_SmartLinkPaints) {
    const Array<uint8> open = SmartLinkLevelData(true);
    const Array<uint8> closed = SmartLinkLevelData(false);
    REQUIRE(!open.IsEmpty());
    CHECK(SameBytes(open, closed));

    {
        CapturedWarnings warnings("with no registered link");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        const ObjectHandle level = fixture.AdoptLevel(open.View());
        REQUIRE(!level.IsNull());
        fixture.FinishAdoption(level);
        CHECK(warnings.Count() == 1u);
        REQUIRE(fixture.world->BeginPlay());
        REQUIRE(fixture.Tick());
        CHECK(!Crosses(*fixture.world->GetNavigationSystem()));
    }

    AttachFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle link = SpawnSmartLevelLink(fixture, true);
    REQUIRE(!link.IsNull());
    ObjectHandle level = fixture.AdoptLevel(open.View());
    REQUIRE(!level.IsNull());
    fixture.FinishAdoption(level);
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.Tick());
    NavigationSystem& navigation = *fixture.world->GetNavigationSystem();
    CHECK(Crosses(navigation));
    SetSmartLevelLinkEnabled(fixture, link, false);
    CHECK(!Crosses(navigation));

    // 떼고 켠 뒤 다시 붙이면 붙이는 자리에서 표의 지금 상태(켬)로 칠한다 — 저장 byte는 Null이라
    // 칠하기 없이는 닫혀 있다(Tick 없이 본다).
    REQUIRE(fixture.world->DestroyLevel(level));
    SetSmartLevelLinkEnabled(fixture, link, true);
    level = fixture.AdoptLevel(open.View());
    REQUIRE(!level.IsNull());
    fixture.FinishAdoption(level);
    CHECK(Crosses(navigation));
    SetSmartLevelLinkEnabled(fixture, link, false);
    CHECK(!Crosses(navigation));
}

TEST(NavLevelAttach_DataReplacesGeometryBuild) {
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    // 같은 장면을 형상으로 지은 navmesh(비교 기준)다.
    AttachFixture reference;
    REQUIRE(reference.ready);
    REQUIRE(reference.AddFloors(WideBridge));
    REQUIRE(reference.world->BeginPlay());

    // 형상이 없는 World에 BeginPlay 전 데이터를 붙인다.
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle level = fixture.AdoptLevel(wide.View());
    REQUIRE(!level.IsNull());
    CHECK(navigation.AttachedLevelCount() == 1u);
    REQUIRE(fixture.world->BeginPlay());
    CHECK(navigation.BuildCount() == 0u);
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    REQUIRE(navMesh.IsValid());
    CHECK(navMesh.TileCount() == reference.Navigation().AgentNavMesh(0).TileCount());
    CHECK(SameBytes(TileBytes(navMesh), TileBytes(reference.Navigation().AgentNavMesh(0))));
    CHECK(Crosses(*fixture.world->GetNavigationSystem()));

    // 데이터가 붙은 뒤 전체 다시 짓기는 거부한다.
    Result<void> rebuilt = navigation.Rebuild();
    CHECK(!rebuilt);
    if (!rebuilt) {
        CHECK(rebuilt.Error() == ErrorCode::Unsupported);
    }

    // 레벨을 떼면 tile이 없어지고 그 좌표는 미상주다.
    const NavTileCoord middle = TileAt(navMesh, Vec3d(0.0, 0.0, 0.0), DefaultTileWidth);
    CHECK(!navigation.IsTileUnloaded(0, middle));
    REQUIRE(fixture.world->DestroyLevel(level));
    CHECK(navigation.AttachedLevelCount() == 0u);
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation.IsTileUnloaded(0, middle));
    CHECK(!Crosses(*fixture.world->GetNavigationSystem()));
    // 붙은 레벨이 없으면 다시 지을 수 있다(형상이 없어 빈 navmesh).
    CHECK(navigation.Rebuild());
}

// Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 T6: 레벨 Transform으로 옮긴 Level의 저장
// tile은 붙이지 않고 Warning 한 줄을 낸다(쓸 데이터가 없는 레벨로 다룬다 — UE와 다르다). 항등이면
// 붙인다.
TEST(NavigationLevel_MovedLevelSkipsTiles) {
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    {
        CapturedWarnings warnings("was adopted with a level transform");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        fixture.levelTransform.translation = Vec3d(5000.0, 0.0, 0.0);
        REQUIRE(!fixture.AdoptLevel(wide.View()).IsNull());
        CHECK(warnings.Count() == 1u);
        CHECK(navigation.AttachedLevelCount() == 0u);
    }

    fixture.levelTransform = Transform{};
    REQUIRE(!fixture.AdoptLevel(wide.View()).IsNull());
    CHECK(navigation.AttachedLevelCount() == 1u);
}

namespace {

// 경로 관찰 Invalidated 수다(6.4절 NV6b).
struct AttachWatchCounter {
    void OnEvent(NavPathWatchId, NavPathEvent event, const NavPathResult*) noexcept {
        invalidated += event == NavPathEvent::Invalidated ? 1u : 0u;
    }

    uint32 invalidated = 0;
};

} // namespace

TEST(NavLevelAttach_DetachInvalidatesWatchedPaths) {
    // 레벨 떼기가 지운 tile 위 경로는 다음 Tick에 Invalidated다(6.4절 NV6b).
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle level = fixture.AdoptLevel(wide.View());
    REQUIRE(!level.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    const NavPathResult found =
        navigation.FindPath(PathQuery(Vec3d(-PathEndX, 0.0, 0.0), Vec3d(PathEndX, 0.0, 0.0)));
    REQUIRE(found.result == NavQueryResult::Success);
    AttachWatchCounter counter;
    const NavPathWatchId id = navigation.WatchPath(
        found.path, NavPathWatchDelegate::CreateRaw(&counter, &AttachWatchCounter::OnEvent));
    REQUIRE(id != InvalidNavPathWatchId);
    REQUIRE(fixture.Tick());
    CHECK(counter.invalidated == 0u);
    REQUIRE(fixture.world->DestroyLevel(level));
    CHECK(counter.invalidated == 0u);
    REQUIRE(fixture.Tick());
    CHECK(counter.invalidated == 1u);
    CHECK(navigation.WatchedPathCount() == 0u);
}

namespace {

// 비동기 경로 결과를 버리는 받는 쪽이다(6.5절 NV6c — 멈춤 시험).
struct AttachPathSink {
    void OnDone(NavPathRequestId, NavPathResult&) noexcept {
        ++delivered;
    }

    uint32 delivered = 0;
};

} // namespace

TEST(NavLevelAttach_AttachDetachWaitForAsyncQueries) {
    // 진행 중 비동기 경로 작업이 있으면 레벨 붙이기·떼기가 navmesh를 바꾸기 전에 멈추고 기다린다
    // (6.5절 ND31 — 중단 hook이 본 navmesh 판은 바뀌기 전이다). 서 있던 첫 질의는 옛 navmesh로
    // 끝나 다음 Tick에 전달된다.
    const Array<uint8> home = BridgeData(WideBridge);
    const Array<uint8> narrow = BridgeData(NarrowBridge);
    REQUIRE(!home.IsEmpty());
    REQUIRE(!narrow.IsEmpty());
    QueryGate gate;
    TileWorkers workers(1);
    REQUIRE(workers.started);
    QueryHooksScope hooks(gate);
    AttachFixture fixture({}, WorldKind::Game, &workers.scheduler);
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AdoptLevel(home.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    gate.navigation = &navigation;
    gate.Allow(0);
    AttachPathSink sink;
    const NavPathQuery across = PathQuery(Vec3d(-PathEndX, 0.0, 0.0), Vec3d(PathEndX, 0.0, 0.0));
    REQUIRE(navigation.FindPathAsync(
                across, NavPathRequestDelegate::CreateRaw(&sink, &AttachPathSink::OnDone)) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(1));

    // 붙이기(쌓아 덮음)다.
    const uint64 beforeAttach = navigation.AgentNavMesh(0).Version();
    const ObjectHandle upper = fixture.AdoptLevel(narrow.View());
    REQUIRE(!upper.IsNull());
    CHECK(gate.stops == 1u);
    CHECK(gate.stopVersion == beforeAttach);
    CHECK(navigation.AgentNavMesh(0).Version() > beforeAttach);
    REQUIRE(fixture.Tick());
    CHECK(sink.delivered == 1u);

    // 새 작업이 선 동안 떼기다.
    gate.Allow(0);
    REQUIRE(navigation.FindPathAsync(
                across, NavPathRequestDelegate::CreateRaw(&sink, &AttachPathSink::OnDone)) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(1));
    const uint64 beforeDetach = navigation.AgentNavMesh(0).Version();
    REQUIRE(fixture.world->DestroyLevel(upper));
    CHECK(gate.stops == 2u);
    CHECK(gate.stopVersion == beforeDetach);
    CHECK(navigation.AgentNavMesh(0).Version() > beforeDetach);
    CHECK(sink.delivered == 1u);
    CHECK(navigation.PendingPathRequestCount() == 1u);
    REQUIRE(fixture.Tick());
    CHECK(sink.delivered == 2u);
    CHECK(navigation.PendingPathRequestCount() == 0u);
}

TEST(NavLevelAttach_PoolGrowthKeepsWatchedPaths) {
    // 경로 밖 레벨 붙이기가 자리를 키워도 관찰한 경로는 산다(salt 보존 — 6.4절 NV6b). 경로 위
    // tile을 쌓아 덮는 붙이기는 다음 Tick에 Invalidated다.
    const Vec3d eastShift(4.0 * DefaultTileWidth, 0.0, 0.0);
    const Vec3d westShift(-4.0 * DefaultTileWidth, 0.0, 0.0);
    const Array<uint8> home = BridgeData(WideBridge);
    const Array<uint8> narrow = BridgeData(NarrowBridge);
    const Array<uint8> east =
        LevelData(Box<double>(FloorsBox.min + eastShift, FloorsBox.max + eastShift),
                  [&](AttachFixture& f) noexcept { return f.AddFloors(WideBridge, eastShift); });
    const Array<uint8> west =
        LevelData(Box<double>(FloorsBox.min + westShift, FloorsBox.max + westShift),
                  [&](AttachFixture& f) noexcept { return f.AddFloors(WideBridge, westShift); });
    REQUIRE(!home.IsEmpty());
    REQUIRE(!narrow.IsEmpty());
    REQUIRE(!east.IsEmpty());
    REQUIRE(!west.IsEmpty());
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!fixture.AdoptLevel(home.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    const NavPathResult found =
        navigation.FindPath(PathQuery(Vec3d(-PathEndX, 0.0, 0.0), Vec3d(PathEndX, 0.0, 0.0)));
    REQUIRE(found.result == NavQueryResult::Success);
    AttachWatchCounter counter;
    REQUIRE(navigation.WatchPath(found.path, NavPathWatchDelegate::CreateRaw(
                                                 &counter, &AttachWatchCounter::OnEvent)) !=
            InvalidNavPathWatchId);

    // 붙이기 둘로 tile 수가 자리(첫 레벨 tile의 두 배)를 넘는다.
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    const uint32 pool = navMesh.TilePoolSize();
    REQUIRE(!fixture.AdoptLevel(east.View()).IsNull());
    REQUIRE(!fixture.AdoptLevel(west.View()).IsNull());
    CHECK(navMesh.TilePoolSize() > pool);
    REQUIRE(fixture.Tick());
    CHECK(counter.invalidated == 0u);
    CHECK(navigation.WatchedPathCount() == 1u);

    REQUIRE(!fixture.AdoptLevel(narrow.View()).IsNull());
    CHECK(counter.invalidated == 0u);
    REQUIRE(fixture.Tick());
    CHECK(counter.invalidated == 1u);
    CHECK(navigation.WatchedPathCount() == 0u);
}

TEST(NavLevelAttach_StacksAndRestoresTiles) {
    const Array<uint8> wide = BridgeData(WideBridge);
    const Array<uint8> narrow = BridgeData(NarrowBridge);
    REQUIRE(!wide.IsEmpty());
    REQUIRE(!narrow.IsEmpty());
    // 형상은 좁은 다리다(건너지 못함).
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(NarrowBridge));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    NavigationSystem& queries = *fixture.world->GetNavigationSystem();
    REQUIRE(navigation.BuildCount() == 1u);
    const Array<uint8> geometry = TileBytes(navigation.AgentNavMesh(0));
    CHECK(!Crosses(queries));

    // 맨 위를 떼면 아래 레벨 tile이 돌아온다.
    const ObjectHandle first = fixture.AdoptLevel(wide.View());
    REQUIRE(!first.IsNull());
    CHECK(Crosses(queries));
    const ObjectHandle second = fixture.AdoptLevel(narrow.View());
    REQUIRE(!second.IsNull());
    CHECK(navigation.AttachedLevelCount() == 2u);
    CHECK(!Crosses(queries));
    REQUIRE(fixture.world->DestroyLevel(second));
    CHECK(Crosses(queries));
    REQUIRE(fixture.world->DestroyLevel(first));
    CHECK(!Crosses(queries));
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), geometry));

    // 가운데를 떼면 맨 위는 그대로이고, 맨 위까지 떼면 형상 tile이 돌아온다.
    const ObjectHandle lower = fixture.AdoptLevel(wide.View());
    const ObjectHandle upper = fixture.AdoptLevel(narrow.View());
    REQUIRE(!lower.IsNull());
    REQUIRE(!upper.IsNull());
    REQUIRE(fixture.world->DestroyLevel(lower));
    CHECK(!Crosses(queries));
    CHECK(navigation.AttachedLevelCount() == 1u);
    REQUIRE(fixture.world->DestroyLevel(upper));
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), geometry));
    // 형상 tile로 돌아간 좌표는 미상주가 아니고, 형상 빌드는 한 번뿐이다.
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    CHECK(!navigation.IsTileUnloaded(0, TileAt(navMesh, Vec3d(0.0, 0.0, 0.0), DefaultTileWidth)));
    CHECK(navigation.BuildCount() == 1u);
}

TEST(NavLevelAttach_GrowsTilePool) {
    const Array<uint8> floors = BridgeData(WideBridge);
    const Array<uint8> wide =
        LevelData(WideBox, [](AttachFixture& f) noexcept { return f.AddWideFloor(); });
    REQUIRE(!floors.IsEmpty());
    REQUIRE(!wide.IsEmpty());
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle small = fixture.AdoptLevel(floors.View());
    REQUIRE(!small.IsNull());
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    const uint32 smallTiles = navMesh.TileCount();
    const uint32 smallPool = navMesh.TilePoolSize();
    REQUIRE(smallTiles > 0u);
    CHECK(smallPool == smallTiles * 2u);

    // 넓은 레벨은 자리보다 많은 tile이라 자리를 키운다(좁은 레벨 좌표는 넓은 레벨이 덮는다).
    Result<NavLevelData> opened = NavLevelData::Open(wide.View());
    REQUIRE(opened);
    const usize wideTiles = opened.Value().Agents()[0].tiles.Size();
    REQUIRE(wideTiles > smallPool);
    const uint64 before = navMesh.Version();
    const ObjectHandle large = fixture.AdoptLevel(wide.View());
    REQUIRE(!large.IsNull());
    CHECK(navMesh.TileCount() == wideTiles);
    CHECK(navMesh.TilePoolSize() >= wideTiles);
    CHECK(navMesh.Version() > before);
    const NavTileCoord far = TileAt(navMesh, FarPoint, DefaultTileWidth);
    CHECK(navigation.ProjectPoint(FarPoint));

    // 넓은 레벨을 떼면 좁은 레벨 tile만 남고 넓은 레벨에만 있던 좌표는 미상주다.
    REQUIRE(fixture.world->DestroyLevel(large));
    CHECK(navMesh.TileCount() == smallTiles);
    CHECK(navigation.IsTileUnloaded(0, far));
    CHECK(!navigation.ProjectPoint(FarPoint));
    REQUIRE(fixture.world->BeginPlay());
    CHECK(Crosses(*fixture.world->GetNavigationSystem()));
}

TEST(NavLevelAttach_GameWorldsByGeneration) {
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    {
        AttachFixture dynamic{StringView(DynamicLayer)};
        REQUIRE(dynamic.ready);
        REQUIRE(!dynamic.AdoptLevel(wide.View()).IsNull());
        CHECK(dynamic.Navigation().AttachedLevelCount() == 0u);
    }

    {
        AttachFixture editor{StringView(), WorldKind::Editor};
        REQUIRE(editor.ready);
        REQUIRE(!editor.AdoptLevel(wide.View()).IsNull());
        CHECK(editor.Navigation().AttachedLevelCount() == 0u);
        CHECK(!editor.Navigation().AgentNavMesh(0).IsValid());
    }

    {
        AttachFixture invokers{StringView(InvokerModifiersOnlyLayer)};
        REQUIRE(invokers.ready);
        REQUIRE(!invokers.AdoptLevel(wide.View()).IsNull());
        CHECK(invokers.Navigation().AttachedLevelCount() == 0u);
    }

    // ModifiersOnly는 Static처럼 붙인다(NV5d).
    AttachFixture modifiers{StringView(ModifiersOnlyLayer)};
    REQUIRE(modifiers.ready);
    REQUIRE(!modifiers.AdoptLevel(wide.View()).IsNull());
    REQUIRE(!modifiers.AdoptLevel(wide.View()).IsNull());
    CHECK(modifiers.Navigation().AttachedLevelCount() == 2u);
}

TEST(NavLevelAttach_RejectsUnusableData) {
    const Array<uint8> wide = BridgeData(WideBridge, StringView(WalkerLayer), "Walker");
    REQUIRE(!wide.IsEmpty());
    SystemAllocator allocator;
    Array<uint8> corrupt(allocator);
    REQUIRE(corrupt.TryAppend(wide.View()));
    corrupt[0] = static_cast<uint8>(corrupt[0] ^ 0xffu);

    CapturedWarnings warnings("Navigation data of level");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    {
        // 손상 byte·모르는 agent 이름(기본 agent만 있는 World)은 붙지 않는다.
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(!fixture.AdoptLevel(corrupt.View()).IsNull());
        REQUIRE(!fixture.AdoptLevel(wide.View()).IsNull());
        CHECK(fixture.Navigation().AttachedLevelCount() == 0u);
        CHECK(warnings.Count() == 2u);
    }

    {
        // 같은 이름이라도 설정이 다르면(지문) 붙지 않는다.
        AttachFixture fixture{StringView(WideWalkerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(!fixture.AdoptLevel(wide.View()).IsNull());
        CHECK(fixture.Navigation().AttachedLevelCount() == 0u);
        CHECK(warnings.Count() == 3u);
    }

    // 같은 설정 World에는 붙는다.
    AttachFixture fixture{StringView(WalkerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptLevel(wide.View()).IsNull());
    CHECK(fixture.Navigation().AttachedLevelCount() == 1u);
    CHECK(warnings.Count() == 3u);
}

TEST(NavLevelAttach_WarnsLevelsWithoutData) {
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    const AssetId package{Guid{LevelAssetHigh, 1}};
    {
        // 데이터 없는 레벨은 데이터가 처음 붙을 때 알리고, 그 뒤에 편입한 것은 바로 알린다.
        CapturedWarnings warnings("has no usable navigation data");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(!fixture.AdoptLevel(Span<const uint8>(), package).IsNull());
        CHECK(warnings.Count() == 0u);
        REQUIRE(!fixture.AdoptLevel(wide.View()).IsNull());
        CHECK(warnings.Count() == 1u);
        REQUIRE(!fixture.AdoptLevel(Span<const uint8>()).IsNull());
        CHECK(warnings.Count() == 2u);
        REQUIRE(fixture.world->BeginPlay());
        CHECK(fixture.Navigation().BuildCount() == 0u);
    }

    {
        // 데이터가 없으면 형상으로 짓고, 패키지 레벨이 있으면 알린다.
        CapturedWarnings warnings("No level navigation data is attached");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(!fixture.AdoptLevel(Span<const uint8>(), package).IsNull());
        REQUIRE(fixture.world->BeginPlay());
        CHECK(fixture.Navigation().BuildCount() == 1u);
        CHECK(Crosses(*fixture.world->GetNavigationSystem()));
        CHECK(warnings.Count() == 1u);
    }

    // 저장 레벨이 없는 World(코드로 만든 장면)는 알리지 않는다.
    CapturedWarnings warnings("No level navigation data is attached");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(!fixture.AdoptLevel(Span<const uint8>()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(warnings.Count() == 0u);
}

TEST(NavLevelAttach_WarnsPackageLevelsAfterBuild) {
    // 형상 빌드 뒤 편입한 데이터 없는 패키지 레벨은 바로 알린다(Static은 다시 짓지 않는다). 코드로
    // 만든 레벨은 알리지 않는다.
    const AssetId package{Guid{LevelAssetHigh, 2}};
    CapturedWarnings warnings("has no usable navigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.Navigation().BuildCount() == 1u);
    REQUIRE(!fixture.AdoptLevel(Span<const uint8>()).IsNull());
    CHECK(warnings.Count() == 0u);
    REQUIRE(!fixture.AdoptLevel(Span<const uint8>(), package).IsNull());
    CHECK(warnings.Count() == 1u);
    CHECK(fixture.Navigation().BuildCount() == 1u);
}

TEST(NavLevelAttach_RebasesLevelOrigins) {
    // 원점이 X·Y·Z 모두 다른 두 레벨 데이터를 한 navmesh에 붙인다(둘째는 첫째 원점으로 옮긴다).
    const Array<uint8> home = BridgeData(WideBridge);
    const Box<double> shiftedBox(FloorsBox.min + ShiftedLevel, FloorsBox.max + ShiftedLevel);
    const Array<uint8> shifted = LevelData(shiftedBox, [](AttachFixture& f) noexcept {
        return f.AddFloors(WideBridge, ShiftedLevel);
    });
    REQUIRE(!home.IsEmpty());
    REQUIRE(!shifted.IsEmpty());
    Result<NavLevelData> homeData = NavLevelData::Open(home.View());
    Result<NavLevelData> shiftedData = NavLevelData::Open(shifted.View());
    REQUIRE(homeData);
    REQUIRE(shiftedData);
    const Vec3d delta =
        shiftedData.Value().Agents()[0].origin - homeData.Value().Agents()[0].origin;
    CHECK(delta.x != 0.0);
    CHECK(delta.y != 0.0);
    CHECK(delta.z != 0.0);

    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    NavigationSystem& queries = *fixture.world->GetNavigationSystem();
    const ObjectHandle first = fixture.AdoptLevel(home.View());
    const ObjectHandle second = fixture.AdoptLevel(shifted.View());
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    CHECK(navigation.AttachedLevelCount() == 2u);
    CHECK(Crosses(queries));
    CHECK(Crosses(queries, ShiftedLevel));
    Result<NavLocation> projected = navigation.ProjectPoint(ShiftedLevel);
    REQUIRE(projected);
    CHECK(math::Abs(projected.Value().location.z - ShiftedLevel.z) < HeightTolerance);

    // 첫째를 떼도 옮겨 붙인 둘째는 그대로다.
    REQUIRE(fixture.world->DestroyLevel(first));
    CHECK(!Crosses(queries));
    CHECK(Crosses(queries, ShiftedLevel));
}

TEST(NavLevelAttach_ExportRoundTrip) {
    // 형상으로 지은 Static World가 레벨 데이터를 쓰고, 다른 World가 그것을 붙여 같은 tile을 얻는다.
    AttachFixture source;
    REQUIRE(source.ready);
    NavigationWorldSubsystem& built = source.Navigation();
    REQUIRE(source.AddFloors(WideBridge));
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    // 짓기 전에는 NotReady다.
    Result<uint32> early = built.ExportLevelData(source.world->PersistentLevel(), bytes);
    CHECK(!early);
    if (!early) {
        CHECK(early.Error() == ErrorCode::NotReady);
    }

    REQUIRE(source.world->BeginPlay());
    Result<uint32> exported = built.ExportLevelData(source.world->PersistentLevel(), bytes);
    REQUIRE(exported);
    CHECK(exported.Value() == 0u);
    REQUIRE(!bytes.IsEmpty());

    // 경계 volume이 없는 레벨은 걷는 영역 없음 표지(agent마다 상자 0)를 쓴다.
    auto empty = source.world->CreateLevel("NavNoAreaLevel");
    REQUIRE(empty);
    Array<uint8> noArea(allocator);
    REQUIRE(built.ExportLevelData(empty.Value(), noArea));
    Result<NavLevelData> marker = NavLevelData::Open(noArea.View());
    REQUIRE(marker);
    REQUIRE(marker.Value().Agents().Size() == 1u);
    CHECK(marker.Value().Agents()[0].boxes.IsEmpty());
    CHECK(marker.Value().Agents()[0].tiles.IsEmpty());

    {
        // 영역 없음 패키지 레벨만 있으면 형상으로 짓고 데이터가 없다고 알리지 않는다.
        CapturedWarnings unattached("No level navigation data is attached");
        REQUIRE(unattached.ready);
        LogInstallScope installed(unattached.logs);
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(!fixture.AdoptLevel(noArea.View(), AssetId{Guid{LevelAssetHigh, 4}}).IsNull());
        REQUIRE(fixture.world->BeginPlay());
        CHECK(fixture.Navigation().BuildCount() == 1u);
        CHECK(unattached.Count() == 0u);
    }

    CapturedWarnings warnings("has no usable navigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    // 영역 없음 표지는 붙일 것이 없고 데이터 모드에도 들지 않는다(Warning 없음).
    const AssetId package{Guid{LevelAssetHigh, 3}};
    REQUIRE(!fixture.AdoptLevel(noArea.View(), package).IsNull());
    CHECK(navigation.AttachedLevelCount() == 0u);
    const ObjectHandle level = fixture.AdoptLevel(bytes.View());
    REQUIRE(!level.IsNull());
    CHECK(navigation.AttachedLevelCount() == 1u);
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)), TileBytes(built.AgentNavMesh(0))));
    CHECK(Crosses(*fixture.world->GetNavigationSystem()));
    // 같은 레벨에 다시 붙이라고 하면 Warning을 내고 무시한다.
    navigation.OnLevelAdopting(level, bytes.View());
    CHECK(navigation.AttachedLevelCount() == 1u);
    REQUIRE(!fixture.AdoptLevel(noArea.View(), package).IsNull());
    CHECK(warnings.Count() == 0u);
}

TEST(NavLevelAttach_FindsUnusableAgents) {
    // 쿠킹 검사(NV5b2): 프로젝트 지문 표에 비춰 런타임 붙이기가 버릴 agent를 찾는다.
    const Array<uint8> walker = BridgeData(WideBridge, StringView(WalkerLayer), "Walker");
    const Array<uint8> plain = BridgeData(WideBridge);
    REQUIRE(!walker.IsEmpty());
    REQUIRE(!plain.IsEmpty());
    const Array<NavAgentFingerprint> walkerPrints = Fingerprints(StringView(WalkerLayer));
    const Array<NavAgentFingerprint> widePrints = Fingerprints(StringView(WideWalkerLayer));
    const Array<NavAgentFingerprint> pairPrints = Fingerprints(StringView(WalkerRunnerLayer));
    const Array<NavAgentFingerprint> defaultPrints = Fingerprints({});
    REQUIRE(walkerPrints.Size() == 1u);
    REQUIRE(widePrints.Size() == 1u);
    REQUIRE(pairPrints.Size() == 2u);
    REQUIRE(defaultPrints.Size() == 1u);
    CHECK(NameIs(walkerPrints[0].name, "Walker"));
    CHECK(walkerPrints[0].fingerprint == pairPrints[0].fingerprint);
    CHECK(walkerPrints[0].fingerprint != widePrints[0].fingerprint);

    SystemAllocator allocator;
    {
        // 같은 설정, 그 agent를 포함하는 설정은 버릴 것이 없다.
        Array<NavUnusableLevelAgent> dropped(allocator);
        REQUIRE(FindUnusableLevelAgents(walker.View(), walkerPrints.View(), dropped));
        REQUIRE(FindUnusableLevelAgents(walker.View(), pairPrints.View(), dropped));
        REQUIRE(FindUnusableLevelAgents(plain.View(), defaultPrints.View(), dropped));
        CHECK(dropped.IsEmpty());
    }

    {
        // 같은 이름, 다른 설정은 Unsupported다.
        Array<NavUnusableLevelAgent> dropped(allocator);
        REQUIRE(FindUnusableLevelAgents(walker.View(), widePrints.View(), dropped));
        REQUIRE(dropped.Size() == 1u);
        CHECK(NameIs(dropped[0].name, "Walker"));
        CHECK(dropped[0].reason == ErrorCode::Unsupported);
    }

    {
        // 프로젝트에 없는 이름은 NotFound다(기본 agent 하나는 이름이 비었다).
        Array<NavUnusableLevelAgent> dropped(allocator);
        REQUIRE(FindUnusableLevelAgents(walker.View(), defaultPrints.View(), dropped));
        REQUIRE(dropped.Size() == 1u);
        CHECK(dropped[0].reason == ErrorCode::NotFound);
    }

    // 열 수 없는 byte는 오류다.
    Array<uint8> corrupt(allocator);
    REQUIRE(corrupt.TryAppend(walker.View()));
    corrupt[0] = static_cast<uint8>(corrupt[0] ^ 0xffu);
    Array<NavUnusableLevelAgent> dropped(allocator);
    CHECK(!FindUnusableLevelAgents(corrupt.View(), walkerPrints.View(), dropped));
}

TEST(NavLevelAttach_WarnsMissingSupportedAgent) {
    // 두 agent 프로젝트에 한 agent 데이터만 있는 레벨은 그 agent만 붙이고 빠진 agent를 알린다.
    const Array<uint8> walker = BridgeData(WideBridge, StringView(WalkerLayer), "Walker");
    REQUIRE(!walker.IsEmpty());
    CapturedWarnings warnings("has no data for supported agent 'Runner'");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptLevel(walker.View()).IsNull());
    CHECK(fixture.Navigation().AttachedLevelCount() == 1u);
    CHECK(warnings.Count() == 1u);
}

namespace {

// 넓은 바닥을 세 레벨(왼쪽·가운데·오른쪽 상자) 데이터로 나눈다. 가운데 상자는 tile 너비의 두 배보다
// 넓어 가운데 레벨만 덮는 tile이 있다(원점이 어디든 x = 0을 품는다).
// 세 레벨 배치 하나다(X축이면 바깥 변 쪽 0·4, Y축이면 쪽 2·6을 지난다).
struct StreamingLayout {
    Box<double> west;
    Box<double> middle;
    Box<double> east;
    Vec3d westPoint;
    Vec3d eastPoint;
    Vec3d gap;
    // 서쪽 바닥 끝 바깥(경계 volume 가장자리 — 미상주와 무관한 방향)이다.
    Vec3d outward;
};

// 축 위의 값(along)과 다른 수평 축 값(across)을 X·Y로 놓는다.
Vec3d Along(bool alongY, double along, double across) noexcept {
    return alongY ? Vec3d(across, along, 0.0) : Vec3d(along, across, 0.0);
}

Box<double> SpanBox(bool alongY, double from, double to) noexcept {
    const Vec3d low = Along(alongY, from, -3500.0);
    const Vec3d high = Along(alongY, to, 3500.0);
    return Bounds(low.x, low.y, -300.0, high.x, high.y, 300.0);
}

StreamingLayout LayoutAlong(bool alongY) noexcept {
    return StreamingLayout{SpanBox(alongY, -3500.0, -1300.0), SpanBox(alongY, -1300.0, 1300.0),
                           SpanBox(alongY, 1300.0, 3500.0),   Along(alongY, -2500.0, 0.0),
                           Along(alongY, 2500.0, 0.0),        Along(alongY, 0.0, 0.0),
                           Along(alongY, -5000.0, 0.0)};
}

const StreamingLayout StreamingLayouts[] = {LayoutAlong(false), LayoutAlong(true)};
// 끝점이 옆 tile로 투영되지 않게 하는 좁은 질의 범위다(cm — 반 크기).
const Vec3d NarrowExtent(50.0, 50.0, 250.0);

Array<uint8> WideData(const Box<double>& box) noexcept {
    return LevelData(box, [](AttachFixture& f) noexcept { return f.AddWideFloor(); });
}

NavPathQuery NarrowQuery(const Vec3d& start, const Vec3d& end) noexcept {
    NavPathQuery query = PathQuery(start, end);
    query.queryExtent = Optional<Vec3d>(NarrowExtent);
    return query;
}

} // namespace

TEST(NavLevelAttach_ReportsUnloadedTiles) {
    for (const StreamingLayout& layout : StreamingLayouts) {
        // 가운데 레벨을 떼면 그 tile에 막힌 질의가 needsStreaming이다(5.7절 NV5c).
        const Array<uint8> west = WideData(layout.west);
        const Array<uint8> middle = WideData(layout.middle);
        const Array<uint8> east = WideData(layout.east);
        REQUIRE(!west.IsEmpty());
        REQUIRE(!middle.IsEmpty());
        REQUIRE(!east.IsEmpty());
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        NavigationSystem& queries = *fixture.world->GetNavigationSystem();
        REQUIRE(!fixture.AdoptLevel(west.View()).IsNull());
        const ObjectHandle middleLevel = fixture.AdoptLevel(middle.View());
        REQUIRE(!middleLevel.IsNull());
        REQUIRE(!fixture.AdoptLevel(east.View()).IsNull());
        {
            const NavPathResult path =
                queries.FindPath(PathQuery(layout.westPoint, layout.eastPoint));
            CHECK(path.result == NavQueryResult::Success);
            CHECK(!path.partial);
            CHECK(!path.needsStreaming);
        }

        REQUIRE(fixture.world->DestroyLevel(middleLevel));
        CHECK(navigation.IsTileUnloaded(
            0, TileAt(navigation.AgentNavMesh(0), layout.gap, DefaultTileWidth)));
        {
            // 부분 경로 검색이 미상주 tile 경계에 닿는다.
            const NavPathResult path =
                queries.FindPath(PathQuery(layout.westPoint, layout.eastPoint));
            CHECK(path.result == NavQueryResult::Success);
            CHECK(path.partial);
            CHECK(path.needsStreaming);
            NavPathQuery strict = PathQuery(layout.westPoint, layout.eastPoint);
            strict.allowPartialPaths = false;
            const NavPathResult failed = queries.FindPath(strict);
            CHECK(failed.result == NavQueryResult::Fail);
            CHECK(failed.needsStreaming);
        }

        {
            // 끝점·시작점이 미상주 tile이다.
            const NavPathResult toGap = queries.FindPath(NarrowQuery(layout.westPoint, layout.gap));
            CHECK(toGap.result == NavQueryResult::Fail);
            CHECK(toGap.needsStreaming);
            // 끝점 투영을 요구하지 않으면 투영하지 않은 끝점으로 부분 경로를 찾고 표지를 둔다.
            NavPathQuery loose = NarrowQuery(layout.westPoint, layout.gap);
            loose.requireNavigableEndLocation = false;
            const NavPathResult looseGap = queries.FindPath(loose);
            CHECK(looseGap.result == NavQueryResult::Success);
            CHECK(looseGap.partial);
            CHECK(looseGap.needsStreaming);
            const NavPathResult fromGap =
                queries.FindPath(NarrowQuery(layout.gap, layout.eastPoint));
            CHECK(fromGap.result == NavQueryResult::Fail);
            CHECK(fromGap.startNotNavigable);
            CHECK(fromGap.needsStreaming);
        }

        {
            // raycast가 미상주 tile 경계에서 막히고, 미상주 tile에서 시작하면 바로 막힌다.
            const NavRaycastResult ray = queries.Raycast(layout.westPoint, layout.eastPoint);
            CHECK(ray.result == NavQueryResult::Success);
            CHECK(ray.hit);
            CHECK(ray.needsStreaming);
            const NavRaycastResult fromGap = queries.Raycast(layout.gap, layout.eastPoint);
            CHECK(fromGap.hit);
            CHECK(fromGap.needsStreaming);
            // 미상주 경계와 무관한 방향으로 막히면 아니다(바닥 끝 — 경계 volume 가장자리).
            const NavRaycastResult outward = queries.Raycast(layout.westPoint, layout.outward);
            CHECK(outward.hit);
            CHECK(!outward.needsStreaming);
        }

        // 다시 붙이면 표지가 없다.
        REQUIRE(!fixture.AdoptLevel(middle.View()).IsNull());
        const NavPathResult path = queries.FindPath(PathQuery(layout.westPoint, layout.eastPoint));
        CHECK(path.result == NavQueryResult::Success);
        CHECK(!path.partial);
        CHECK(!path.needsStreaming);
        CHECK(!queries.Raycast(layout.westPoint, layout.eastPoint).hit);
    }
}

TEST(NavLevelAttach_OpenEdgesAreNotUnloaded) {
    for (const StreamingLayout& layout : StreamingLayouts) {
        // 한 번도 붙지 않은 가운데는 미상주가 아니다(알 수 없는 tile — 5.2절 ND22).
        const Array<uint8> west = WideData(layout.west);
        const Array<uint8> east = WideData(layout.east);
        REQUIRE(!west.IsEmpty());
        REQUIRE(!east.IsEmpty());
        AttachFixture fixture;
        REQUIRE(fixture.ready);
        NavigationSystem& queries = *fixture.world->GetNavigationSystem();
        REQUIRE(!fixture.AdoptLevel(west.View()).IsNull());
        REQUIRE(!fixture.AdoptLevel(east.View()).IsNull());
        const NavPathResult path = queries.FindPath(PathQuery(layout.westPoint, layout.eastPoint));
        CHECK(path.partial);
        CHECK(!path.needsStreaming);
        const NavPathResult toGap = queries.FindPath(NarrowQuery(layout.westPoint, layout.gap));
        CHECK(toGap.result == NavQueryResult::Fail);
        CHECK(!toGap.needsStreaming);
        const NavPathResult fromGap = queries.FindPath(NarrowQuery(layout.gap, layout.eastPoint));
        CHECK(fromGap.result == NavQueryResult::Error);
        CHECK(fromGap.startNotNavigable);
        CHECK(!fromGap.needsStreaming);
        const NavRaycastResult ray = queries.Raycast(layout.westPoint, layout.eastPoint);
        CHECK(ray.hit);
        CHECK(!ray.needsStreaming);
        CHECK(!queries.Raycast(layout.gap, layout.eastPoint).needsStreaming);
    }
}

namespace {

// 바닥 장면을 X·Y로만 옮긴 위치다(cm — 같은 높이 범위, 기본 장면 tile과 겹치지 않는다).
const Vec3d FlatShift(4.0 * DefaultTileWidth, -2.0 * DefaultTileWidth, 0.0);
// 데이터 tile 틈을 건너는 link 끝점이다(cm — 바닥 위, 좁은 다리 옆).
constexpr double DataLinkEndX = 250.0;
constexpr double DataLinkY = 200.0;
constexpr double DataLinkZ = 10.0;
// 같은 레벨을 올리고 내리는 횟수다(고정 형상 compaction — 3번째부터 compaction 없이 넘는다).
constexpr int StreamingCycles = 5;
// job·대기가 끝날 때까지 도는 Tick 상한이다.
constexpr int MaxSettleTicks = 64;

// ModifiersOnly World에 BeginPlay 전 데이터 레벨(data)과 그 레벨 장면(넓은 다리 바닥)을 붙이고
// BeginPlay한다. scheduler가 있으면 tile job으로 짓는다.
struct ModifiersWorld {
    explicit ModifiersWorld(Span<const uint8> data, WorkerScheduler* scheduler = nullptr) noexcept
        : fixture(StringView(ModifiersOnlyLayer), WorldKind::Game, scheduler) {
        if (!fixture.ready) {
            return;
        }

        level = fixture.AdoptLevel(data);
        ready = !level.IsNull() && fixture.AddFloors(WideBridge, Vec3d::Zero(), level) &&
                fixture.world->BeginPlay().IsOk();
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return fixture.Navigation();
    }

    NavigationSystem& Queries() noexcept {
        return *fixture.world->GetNavigationSystem();
    }

    // job과 대기가 끝날 때까지 Tick한다.
    bool Settle() noexcept {
        for (int i = 0; i < MaxSettleTicks; ++i) {
            Navigation().WaitForTileJobs();
            if (!fixture.Tick()) {
                return false;
            }

            if (Navigation().PendingTileCount() + Navigation().RunningTileJobCount() == 0) {
                return true;
            }
        }

        return false;
    }

    AttachFixture fixture;
    ObjectHandle level;
    bool ready = false;
};

} // namespace

TEST(NavLevelAttach_ModifiersOnlyRebuildsDataTiles) {
    // 5.5절 NV5d: ModifiersOnly도 데이터가 시작 빌드를 대신하고(형상 수집·고정 없음), modifier
    // 바뀜은 데이터 tile을 다시 짓는다(형상은 처음 다시 지을 때 한 번 고정).
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    AttachFixture reference;
    REQUIRE(reference.ready);
    REQUIRE(!reference.AdoptLevel(wide.View()).IsNull());
    REQUIRE(reference.world->BeginPlay());

    ModifiersWorld modifiers(wide.View());
    REQUIRE(modifiers.ready);
    NavigationWorldSubsystem& navigation = modifiers.Navigation();
    CHECK(navigation.AttachedLevelCount() == 1u);
    CHECK(navigation.BuildCount() == 0u);
    CHECK(SameBytes(TileBytes(navigation.AgentNavMesh(0)),
                    TileBytes(reference.Navigation().AgentNavMesh(0))));
    REQUIRE(modifiers.fixture.Tick());
    CHECK(navigation.GeometryFreezeCount() == 0u);
    CHECK(navigation.FrozenIndexCount() == 0u);
    CHECK(navigation.TileRebuildCount() == 0u);
    CHECK(Crosses(modifiers.Queries()));

    // 다리 위 구멍은 데이터 tile을 다시 짓고, 치우면 고정한 바닥으로 다시 짓는다.
    const ObjectHandle hole = modifiers.fixture.AddHole(Vec3d::Zero());
    REQUIRE(!hole.IsNull());
    REQUIRE(modifiers.fixture.Tick());
    CHECK(navigation.GeometryFreezeCount() == 1u);
    CHECK(navigation.FrozenIndexCount() > 0u);
    CHECK(navigation.TileRebuildCount() > 0u);
    CHECK(!Crosses(modifiers.Queries()));
    REQUIRE(modifiers.fixture.world->DestroyActor(hole));
    REQUIRE(modifiers.fixture.TickAfterDestroy());
    CHECK(Crosses(modifiers.Queries()));
    CHECK(navigation.GeometryFreezeCount() == 1u);
    CHECK(navigation.BuildCount() == 0u);
    CHECK(navigation.PendingTileCount() == 0u);
}

TEST(NavLevelAttach_ModifiersOnlyLinkRebuildsDataTiles) {
    // 6.3.2절 NV6a2: ModifiersOnly 데이터 tile에 link를 놓으면 그 tile을 고정 형상으로 다시 짓고
    // link가 든다(좁은 다리 데이터 — link로만 건넌다).
    const Array<uint8> narrow = BridgeData(NarrowBridge);
    REQUIRE(!narrow.IsEmpty());
    ModifiersWorld modifiers(narrow.View());
    REQUIRE(modifiers.ready);
    NavigationWorldSubsystem& navigation = modifiers.Navigation();
    World& world = *modifiers.fixture.world;
    REQUIRE(modifiers.fixture.Tick());
    CHECK(!Crosses(modifiers.Queries()));

    NavLink link;
    link.left = Vec3d(-DataLinkEndX, DataLinkY, DataLinkZ);
    link.right = Vec3d(DataLinkEndX, DataLinkY, DataLinkZ);
    link.maxFallDownLength = 0.0;
    auto proxy = world.SpawnActor<NavLinkProxy>();
    REQUIRE(proxy);
    auto component = world.With<NavLinkProxy>(
        proxy.Value(), [](NavLinkProxy& value) noexcept { return value.LinkComponentHandle(); });
    REQUIRE(component);
    auto set =
        world.With<NavLinkComponent>(component.Value(), [&](NavLinkComponent& value) noexcept {
            return value.SetLinks(Span<const NavLink>(&link, 1)).IsOk();
        });
    REQUIRE(set);
    REQUIRE(set.Value());
    REQUIRE(modifiers.Settle());
    CHECK(navigation.NavLinkCount() == 1u);
    CHECK(navigation.GeometryFreezeCount() == 1u);
    CHECK(navigation.TileRebuildCount() > 0u);
    CHECK(navigation.BuildCount() == 0u);
    CHECK(Crosses(modifiers.Queries()));
}

TEST(NavLevelAttach_ModifiersOnlyAdoptionNotices) {
    // 편입 창(5.5절 NV5d): 편입 레벨의 modifier는 그 레벨 데이터 tile을 다시 짓지 않고(저장 때
    // 담았다) 다른 레벨 tile만 다시 짓는다. 고정 뒤 편입한 형상은 고정 형상에 더하고, 레벨을 떼면
    // 뺀다(같은 레벨을 되풀이해 올리고 내려도 고정 형상이 커지지 않는다).
    const Array<uint8> home = BridgeData(WideBridge);
    const Box<double> shiftedBox(FloorsBox.min + FlatShift, FloorsBox.max + FlatShift);
    const Array<uint8> shifted = LevelData(
        shiftedBox, [](AttachFixture& f) noexcept { return f.AddFloors(WideBridge, FlatShift); });
    REQUIRE(!home.IsEmpty());
    REQUIRE(!shifted.IsEmpty());
    ModifiersWorld modifiers(home.View());
    REQUIRE(modifiers.ready);
    AttachFixture& fixture = modifiers.fixture;
    NavigationWorldSubsystem& navigation = modifiers.Navigation();
    NavigationSystem& queries = modifiers.Queries();
    const ObjectHandle trigger = fixture.AddHole(Vec3d::Zero());
    REQUIRE(!trigger.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.world->DestroyActor(trigger));
    REQUIRE(fixture.TickAfterDestroy());
    REQUIRE(navigation.GeometryFreezeCount() == 1u);
    const usize homeIndices = navigation.FrozenIndexCount();
    REQUIRE(homeIndices > 0u);
    CHECK(Crosses(queries));

    for (int cycle = 0; cycle < StreamingCycles; ++cycle) {
        // 편입 프레임에 레벨 장면과 배치 구멍 둘(자기 tile 위·기본 레벨 tile 위)을 놓는다.
        const ObjectHandle level = fixture.AdoptLevel(shifted.View());
        REQUIRE(!level.IsNull());
        REQUIRE(fixture.AddFloors(WideBridge, FlatShift, level));
        const ObjectHandle ownHole = fixture.AddHole(FlatShift, level);
        const ObjectHandle homeHole = fixture.AddHole(Vec3d::Zero(), level);
        REQUIRE(!ownHole.IsNull());
        REQUIRE(!homeHole.IsNull());
        fixture.FinishAdoption(level);
        CHECK(navigation.FrozenIndexCount() > homeIndices);
        const uint64 before = navigation.TileRebuildCount();
        REQUIRE(fixture.Tick());
        CHECK(navigation.TileRebuildCount() > before);
        CHECK(Crosses(queries, FlatShift));
        CHECK(!Crosses(queries));
        const NavTileCoord own = TileAt(navigation.AgentNavMesh(0), FlatShift, DefaultTileWidth);

        // 실행 중 파괴한 배치 구멍은 다시 짓는다. 편입 형상을 더했으므로 그 레벨 tile을 다시
        // 지어도 바닥이 남는다.
        REQUIRE(fixture.world->DestroyActor(homeHole));
        REQUIRE(fixture.world->DestroyActor(ownHole));
        REQUIRE(fixture.TickAfterDestroy());
        CHECK(Crosses(queries));
        CHECK(Crosses(queries, FlatShift));

        // 떼면 고정 형상에서 빠지고 그 좌표는 대기 없이 미상주다.
        REQUIRE(fixture.world->DestroyLevel(level));
        CHECK(navigation.FrozenIndexCount() == homeIndices);
        CHECK(navigation.FrozenStoredIndexCount() < 3u * homeIndices);
        REQUIRE(fixture.Tick());
        CHECK(navigation.PendingTileCount() == 0u);
        CHECK(navigation.IsTileUnloaded(0, own));
        CHECK(!Crosses(queries, FlatShift));
    }

    CHECK(navigation.GeometryFreezeCount() == 1u);
    CHECK(navigation.BuildCount() == 0u);
}

TEST(NavLevelAttach_ModifiersOnlyRequeuesRestoredTiles) {
    // 떼기로 되돌린 아래 데이터 tile은 저장 당시 것이라 지금 modifier로 다시 짓는다(5.5절 NV5d).
    const Array<uint8> wide = BridgeData(WideBridge);
    const Array<uint8> narrow = BridgeData(NarrowBridge);
    REQUIRE(!wide.IsEmpty());
    REQUIRE(!narrow.IsEmpty());
    ModifiersWorld modifiers(wide.View());
    REQUIRE(modifiers.ready);
    AttachFixture& fixture = modifiers.fixture;
    NavigationWorldSubsystem& navigation = modifiers.Navigation();
    const ObjectHandle upper = fixture.AdoptLevel(narrow.View());
    REQUIRE(!upper.IsNull());
    REQUIRE(fixture.Tick());
    const ObjectHandle hole = fixture.AddHole(Vec3d::Zero());
    REQUIRE(!hole.IsNull());
    REQUIRE(fixture.Tick());
    CHECK(!Crosses(modifiers.Queries()));

    REQUIRE(fixture.world->DestroyLevel(upper));
    CHECK(navigation.PendingTileCount() > 0u);
    REQUIRE(fixture.Tick());
    CHECK(!Crosses(modifiers.Queries()));
    REQUIRE(fixture.world->DestroyActor(hole));
    REQUIRE(fixture.TickAfterDestroy());
    CHECK(Crosses(modifiers.Queries()));
}

TEST(NavLevelAttach_ModifiersOnlyDropsStaleJobs) {
    // 짓는 중 레벨을 떼면(붙이기 세대가 바뀜) job 결과를 버리고, 미상주 좌표는 다시 짓지 않는다
    // (5.5절 NV5d — 뗀 좌표에 commit하지 않는다).
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    ModifiersWorld modifiers(wide.View(), &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(modifiers.ready);
    AttachFixture& fixture = modifiers.fixture;
    NavigationWorldSubsystem& navigation = modifiers.Navigation();
    const NavTileCoord middle = TileAt(navigation.AgentNavMesh(0), Vec3d::Zero(), DefaultTileWidth);
    REQUIRE(!fixture.AddHole(Vec3d::Zero()).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(navigation.RunningTileJobCount() > 0u);
    REQUIRE(gate.WaitEntered());

    REQUIRE(fixture.world->DestroyLevel(modifiers.level));
    gate.Open();
    REQUIRE(modifiers.Settle());
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation.IsTileUnloaded(0, middle));
    CHECK(!navigation.ProjectPoint(Vec3d::Zero()));
}

TEST(NavLevelAttach_ModifiersOnlyFullRebuildRequeues) {
    // 데이터가 붙은 동안 전체 다시 짓기 요청은 색인을 다시 채우고 좌표를 다시 대기에 넣는다(5.5절
    // NV5d — Rebuild는 거부되므로 형상 빌드를 하지 않는다).
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    TestGate gate;
    TileJobHooksScope hooks(gate);
    ModifiersWorld modifiers(wide.View());
    REQUIRE(modifiers.ready);
    AttachFixture& fixture = modifiers.fixture;
    NavigationWorldSubsystem& navigation = modifiers.Navigation();
    const uint32 tiles = navigation.AgentNavMesh(0).TileCount();
    REQUIRE(tiles > 0u);
    hooks.FailCommit(ErrorCode::OutOfMemory);
    REQUIRE(!fixture.AddHole(Vec3d::Zero()).IsNull());
    REQUIRE(fixture.Tick());
    hooks.FailCommit(ErrorCode::None);
    CHECK(Crosses(modifiers.Queries()));

    REQUIRE(fixture.Tick());
    CHECK(navigation.BuildCount() == 0u);
    CHECK(navigation.PendingTileCount() >= tiles);
    REQUIRE(modifiers.Settle());
    CHECK(!Crosses(modifiers.Queries()));
    CHECK(navigation.BuildCount() == 0u);
    CHECK(navigation.AttachedLevelCount() == 1u);
}

namespace {

// 작은 투영 범위다(cm — 구멍 자리의 다각형만 찾는다).
const Vec3d SmallExtent(5.0, 5.0, 50.0);
// 왼쪽 바닥 가운데다(cm).
const Vec3d LeftFloor(-FloorCenterX, 0.0, 0.0);
// 넓은 바닥 가장자리만 남기고 덮는 구멍 배율이다(기본 반 크기 100 → 반 3300 — 안쪽 tile은
// 저장 때 비어 데이터 tile이 가장자리뿐이다).
const Vec3d WideHoleScale(33.0, 33.0, 3.0);
// 그 안쪽을 덮는 장애물 반 크기(cm)다(바뀌면 안쪽 좌표를 모두 다시 짓는다).
const Vec3d InnerMarkerHalf(3000.0, 3000.0, 50.0);

bool ProjectsSmall(NavigationWorldSubsystem& navigation, const Vec3d& point) noexcept {
    return navigation.AgentNavMesh(0).ProjectPoint(point, SmallExtent).IsOk();
}

// gate로 첫 job을 막은 동안 adopt면 같은 좌표에 데이터 레벨을 붙이고 끝까지 돌린 뒤 job 몸체가
// 지나간 수다(실패면 0).
uint32 StaleJobEntries(Span<const uint8> data, Span<const uint8> upper, bool adopt) noexcept {
    TileWorkers workers(1);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    ModifiersWorld modifiers(data, &workers.scheduler);
    GateOpener opener(gate);
    if (!workers.started || !modifiers.ready || modifiers.fixture.AddHole(Vec3d::Zero()).IsNull() ||
        !modifiers.fixture.Tick() || modifiers.Navigation().RunningTileJobCount() == 0 ||
        !gate.WaitEntered()) {
        return 0;
    }

    if (adopt && modifiers.fixture.AdoptLevel(upper).IsNull()) {
        return 0;
    }

    gate.Open();
    return modifiers.Settle() ? gate.Entries() : 0u;
}

} // namespace

TEST(NavLevelAttach_ModifiersOnlyAdoptionWindowCloses) {
    // 편입 창은 OnLevelAdopted(레벨 로더의 편입 끝)에서 닫힌다(5.5절 NV5d 리뷰 M-1): 그 뒤 같은
    // 레벨 modifier는 그 레벨 데이터 tile을 다시 짓는다. 데이터 없는 레벨 형상은 고정에 더하지
    // 않는다(리뷰 L-1).
    const Array<uint8> home = BridgeData(WideBridge);
    const Box<double> shiftedBox(FloorsBox.min + FlatShift, FloorsBox.max + FlatShift);
    const Array<uint8> shifted = LevelData(
        shiftedBox, [](AttachFixture& f) noexcept { return f.AddFloors(WideBridge, FlatShift); });
    REQUIRE(!home.IsEmpty());
    REQUIRE(!shifted.IsEmpty());
    ModifiersWorld modifiers(home.View());
    REQUIRE(modifiers.ready);
    AttachFixture& fixture = modifiers.fixture;
    NavigationWorldSubsystem& navigation = modifiers.Navigation();
    const ObjectHandle trigger = fixture.AddHole(Vec3d::Zero());
    REQUIRE(!trigger.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.world->DestroyActor(trigger));
    REQUIRE(fixture.TickAfterDestroy());
    const usize homeIndices = navigation.FrozenIndexCount();
    REQUIRE(homeIndices > 0u);

    const ObjectHandle bare = fixture.AdoptLevel(Span<const uint8>());
    REQUIRE(!bare.IsNull());
    REQUIRE(fixture.AddFloors(WideBridge, -FlatShift, bare));
    fixture.FinishAdoption(bare);
    CHECK(navigation.FrozenIndexCount() == homeIndices);

    const ObjectHandle level = fixture.AdoptLevel(shifted.View());
    REQUIRE(!level.IsNull());
    REQUIRE(fixture.AddFloors(WideBridge, FlatShift, level));
    fixture.FinishAdoption(level);
    CHECK(navigation.FrozenIndexCount() > homeIndices);
    REQUIRE(!fixture.AddHole(FlatShift, level).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(!Crosses(modifiers.Queries(), FlatShift));
}

TEST(NavLevelAttach_ModifiersOnlyBuildsEmptySavedTiles) {
    // 저장 때 구멍이 덮어 tile이 없던 레벨 경계 좌표도 다시 짓는다(5.5절 NV5d 리뷰 M-2). 새 tile은
    // 데이터 tile 수만큼 잡은 자리를 키운다.
    const Array<uint8> holed = LevelData(WideBox, [](AttachFixture& f) noexcept {
        return f.AddWideFloor() && !f.AddHole(Vec3d::Zero(), {}, WideHoleScale).IsNull();
    });
    REQUIRE(!holed.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const ObjectHandle level = fixture.AdoptLevel(holed.View());
    REQUIRE(!level.IsNull());
    REQUIRE(fixture.AddWideFloor(level));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    const uint32 tilesBefore = navMesh.TileCount();
    const uint32 poolBefore = navMesh.TilePoolSize();
    CHECK(!ProjectsSmall(navigation, FarPoint));

    // 실행 World에는 그 구멍이 없다: 안쪽 장애물 바뀜이 빈 좌표를 다시 짓는다.
    auto actor = fixture.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto marker = fixture.world->AddComponent<BoxComponent>(actor.Value());
    REQUIRE(marker);
    auto placed = fixture.world->With<BoxComponent>(marker.Value(), [](BoxComponent& box) noexcept {
        return box.SetRelativeLocation(Vec3d(0.0, 0.0, InnerMarkerHalf.z)).IsOk() &&
               box.SetBoxExtent(InnerMarkerHalf).IsOk();
    });
    REQUIRE(placed && placed.Value());
    REQUIRE(fixture.world->With<BoxComponent>(
        marker.Value(), [](BoxComponent& box) noexcept { box.SetDynamicObstacle(true); }));
    // 동기 짓기는 Tick마다 몇 tile이므로 대기가 빌 때까지 돈다.
    REQUIRE(fixture.Tick());
    for (int i = 0; i < MaxSettleTicks && navigation.PendingTileCount() > 0; ++i) {
        REQUIRE(fixture.Tick());
    }

    CHECK(navigation.PendingTileCount() == 0u);
    // 새 tile이 데이터 자리(데이터 tile 수 × 여유)를 넘으므로 자리를 키웠다.
    CHECK(navMesh.TileCount() > poolBefore);
    CHECK(navMesh.TileCount() > tilesBefore);
    CHECK(ProjectsSmall(navigation, FarPoint));

    // 그 레벨을 떼면 다시 지어 생긴 tile(쌓기 밖)도 없어지고 미상주다(재확인 M-A).
    const NavTileCoord far = TileAt(navMesh, FarPoint, DefaultTileWidth);
    REQUIRE(fixture.world->DestroyLevel(level));
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(!ProjectsSmall(navigation, FarPoint));
    CHECK(navigation.IsTileUnloaded(0, far));
}

TEST(NavLevelAttach_ModifiersOnlyRequeuesBaseTiles) {
    // 형상으로 지은 뒤 데이터를 붙인 World: 떼어 되돌린 형상 항목 좌표도 지금 modifier로 다시
    // 짓는다(base 경계는 살아 있는 좌표 — 5.5절 NV5d).
    const Array<uint8> wide = BridgeData(WideBridge);
    REQUIRE(!wide.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(NarrowBridge));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.BuildCount() == 1u);
    const ObjectHandle level = fixture.AdoptLevel(wide.View());
    REQUIRE(!level.IsNull());
    REQUIRE(fixture.Tick());
    CHECK(ProjectsSmall(navigation, LeftFloor));

    REQUIRE(!fixture.AddHole(LeftFloor).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(!ProjectsSmall(navigation, LeftFloor));
    REQUIRE(fixture.world->DestroyLevel(level));
    CHECK(ProjectsSmall(navigation, LeftFloor));
    CHECK(navigation.PendingTileCount() > 0u);
    REQUIRE(fixture.Tick());
    CHECK(!ProjectsSmall(navigation, LeftFloor));
    CHECK(!navigation.IsTileUnloaded(
        0, TileAt(navigation.AgentNavMesh(0), LeftFloor, DefaultTileWidth)));
}

TEST(NavLevelAttach_ModifiersOnlyRebuildsAfterAttachDuringJob) {
    // 짓는 중 같은 좌표에 데이터를 붙이면(세대가 바뀜) 그 job 결과를 버리고 좌표를 다시 짓는다
    // (5.5절 NV5d 리뷰 L-3 — 붙이지 않은 같은 장면보다 job 하나가 더 지나간다).
    const Array<uint8> wide = BridgeData(WideBridge);
    const Array<uint8> narrow = BridgeData(NarrowBridge);
    REQUIRE(!wide.IsEmpty());
    REQUIRE(!narrow.IsEmpty());
    const uint32 control = StaleJobEntries(wide.View(), narrow.View(), false);
    const uint32 attached = StaleJobEntries(wide.View(), narrow.View(), true);
    REQUIRE(control > 0u);
    CHECK(attached == control + 1u);
}

} // namespace rocks::test::nav_level_attach_tests_file
