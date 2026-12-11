// 레벨 navigation 데이터 붙이기 시험이다(Docs/Design/Navigation 5.4·5.5절 NV5a2): 편입한 레벨
// 데이터가 형상 빌드를 대신함(BeginPlay에 짓지 않음, Rebuild 거부, 떼면 미상주 좌표), 형상·레벨
// tile 쌓기와 되돌리기(맨 위·가운데 떼기), 자리 키우기, Static Game World만 붙임(Dynamic·Editor·
// ModifiersOnly), 쓸 수 없는 데이터(손상·모르는 agent·다른 설정), 데이터 없는 레벨 Warning(빌드
// 전·후), 원점이 다른 레벨 재배치, 저장 쪽 ExportLevelData 왕복과 걷는 영역 없음 표지.
#include "NavTestGeometry.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavSettingsFingerprint.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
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
    explicit AttachFixture(StringView layer = {}, WorldKind kind = WorldKind::Game) noexcept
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

    bool AddBox(const Vec3d& location, const Vec3d& half) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<BoxComponent>(actor.Value());
        if (!added) {
            return false;
        }

        auto placed = world->With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
            return box.SetBoxExtent(half).IsOk() && box.SetRelativeLocation(location).IsOk();
        });
        return placed && placed.Value();
    }

    // 왼쪽·오른쪽 바닥, 반 폭 bridgeHalfY인 다리, 그것을 덮는 경계 volume이다(offset만큼 옮김).
    bool AddFloors(double bridgeHalfY, const Vec3d& offset = Vec3d::Zero()) noexcept {
        const Vec3d floorHalf(FloorHalfX, FloorHalfY, SlabHalfZ);
        return AddBox(offset + Vec3d(-FloorCenterX, 0.0, -SlabHalfZ), floorHalf) &&
               AddBox(offset + Vec3d(FloorCenterX, 0.0, -SlabHalfZ), floorHalf) &&
               AddBox(offset + Vec3d(0.0, 0.0, -SlabHalfZ),
                      Vec3d(BridgeHalfX, bridgeHalfY, SlabHalfZ)) &&
               world
                   ->SpawnActor<NavMeshBoundsVolume>(
                       SpawnParams::At(Transform(Quatd::Identity(), offset, VolumeScale)))
                   .IsOk();
    }

    // 넓은 바닥과 그것을 덮는 경계 volume이다.
    bool AddWideFloor() noexcept {
        return AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                      Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ)) &&
               world
                   ->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
                       Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale)))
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
        auto adopted = world->AdoptLevel(Move(loaded.Value()), Move(options));
        return adopted ? adopted.Value().level : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    bool ready = false;
    uint64 levelCount = 0;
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

TEST(NavLevelAttach_OnlyStaticGameWorlds) {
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

    // ModifiersOnly는 아직 쓰지 않고 World마다 한 번 알린다(NV5d 전).
    CapturedWarnings warnings("DynamicModifiersOnly");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture modifiers{StringView(ModifiersOnlyLayer)};
    REQUIRE(modifiers.ready);
    REQUIRE(!modifiers.AdoptLevel(wide.View()).IsNull());
    REQUIRE(!modifiers.AdoptLevel(wide.View()).IsNull());
    CHECK(modifiers.Navigation().AttachedLevelCount() == 0u);
    CHECK(warnings.Count() == 1u);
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

} // namespace rocks::test::nav_level_attach_tests_file
