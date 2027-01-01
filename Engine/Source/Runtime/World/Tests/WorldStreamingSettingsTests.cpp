#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/EditChange.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorReferences.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeterogeneousVolume.generated.h>
#include <World/Environment/LocalFogVolume.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/VolumetricCloud.generated.h>
#include <World/Level.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelScript.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/HlodBatching.h>
#include <World/Streaming/WorldStreamingSettings.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <math.h>

// 월드 스트리밍 데이터 시험이다(Docs/Design/WorldStreaming 5.5절 WS1): 맵 설정의 격자 번호와 저장
// 검증 규칙, Actor 스트리밍 필드의 클래스 기본값·setter·편집 잠금, Actor 참조 모으기, 배치 소속
// 묻기.
using namespace rocks;
namespace world_streaming_settings_tests_file {

namespace {

using world_fixture::EditorMarkerActor;
using world_fixture::EditorMarkerComponent;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SaveComponent;
using world_fixture::SavePlacement;

constexpr uint64 NightLayer = 0x4e494748;
constexpr uint64 RainLayer = 0x5241494e;
constexpr Guid PlacedInstance{0x91ace000ull, 0x7};

AssetId LayerId(uint64 id) noexcept {
    return AssetId{Guid{0x4c41594552ull, id}};
}

struct StreamingFixture {
    explicit StreamingFixture(WorldKind kind = WorldKind::Editor) noexcept
        : types(allocator), modules(types, allocator), names(allocator) {
        const bool registered = RegisterWorldTypes(modules).IsOk() &&
                                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "WorldStreamingSettings";
        desc.context = {0x57535331ull, static_cast<uint64>(kind)};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.objects.names = &names;
        if (!registered || !names.Initialize()) {
            return;
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        ready = world->Initialize().IsOk();
    }

    ~StreamingFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    Name NameOf(StringView text) noexcept {
        auto made = names.TryIntern(text);
        CHECK(made);
        return made ? made.Value() : Name{};
    }

    // persistent Level의 스트리밍 설정을 쓴다.
    template <class Write>
    bool Settings(Write&& write) noexcept {
        auto done = world->WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
            settings.streaming.enabled = true;
            settings.streaming.mainGrid = StreamingGrid{};
            settings.streaming.additionalGrids.Clear();
            settings.streaming.navigationChunkSize = DefaultStreamingNavigationChunkSize;
            settings.streaming.layers.Clear();
            settings.streaming.baseNavigationLayers.Clear();
            settings.streaming.hlodGrids.Clear();
            return write(settings.streaming);
        });
        return done && done.Value();
    }

    // 격자 하나를 더한다.
    bool AddGrid(WorldStreamingSettings& streaming, StringView name) noexcept {
        StreamingGrid grid;
        grid.name = name.IsEmpty() ? Name{} : NameOf(name);
        return streaming.additionalGrids.TryPushBack(grid).IsOk();
    }

    bool AddLayer(WorldStreamingSettings& streaming, uint64 id,
                  int32 parent = NoWorldLayerParent) noexcept {
        WorldLayerEntry entry(allocator);
        entry.parent = parent;
        if (id != 0 && !entry.layer.TryAssign(LayerId(id), "")) {
            return false;
        }

        return streaming.layers.TryPushBack(Move(entry)).IsOk();
    }

    // HLOD 격자 하나를 더한다. 빈 이름은 None이고 층 0은 빈 참조다.
    bool AddHlodGrid(WorldStreamingSettings& streaming, StringView name, StringView sourceGrid,
                     std::initializer_list<uint64> layers) noexcept {
        HlodGridSettings grid(allocator);
        grid.name = name.IsEmpty() ? Name{} : NameOf(name);
        grid.sourceGrid = sourceGrid.IsEmpty() ? Name{} : NameOf(sourceGrid);
        for (const uint64 id : layers) {
            SoftObjectRef<Object> layer(allocator);
            if ((id != 0 && !layer.TryAssign(LayerId(id), "")) ||
                !grid.layers.TryPushBack(Move(layer))) {
                return false;
            }
        }

        return streaming.hlodGrids.TryPushBack(Move(grid)).IsOk();
    }

    bool AddBaseNavigationLayer(WorldStreamingSettings& streaming, uint64 id) noexcept {
        SoftObjectRef<Object> layer(allocator);
        if (id != 0 && !layer.TryAssign(LayerId(id), "")) {
            return false;
        }

        return streaming.baseNavigationLayers.TryPushBack(Move(layer)).IsOk();
    }

    Result<void> Validate(LevelCheckPoint point, Array<LevelDiagnostic>& found) noexcept {
        return ValidateLevelForSave(world->Objects(), types, world->Access(),
                                    world->PersistentLevel(), point, found);
    }

    // 저장·쿠킹 검증이 paths 순서의 InvalidStreamingSettings만 내는지다(빈 목록이면 통과).
    bool Expect(Span<const StringView> paths) noexcept {
        const ObjectHandle settings = world->WorldSettingsActor();
        for (const LevelCheckPoint point : {LevelCheckPoint::EditorSave, LevelCheckPoint::Cook}) {
            Array<LevelDiagnostic> found(allocator);
            auto checked = Validate(point, found);
            if (checked.IsOk() != paths.IsEmpty() || found.Size() != paths.Size() ||
                (!checked && checked.Error() != ErrorCode::InvalidArgument)) {
                return false;
            }

            for (usize index = 0; index < paths.Size(); ++index) {
                if (found[index].code != LevelDiagnosticCode::InvalidStreamingSettings ||
                    found[index].object != settings ||
                    found[index].fieldPath.View() != paths[index]) {
                    return false;
                }
            }
        }

        return true;
    }

    bool ExpectOne(StringView path) noexcept {
        return Expect(Span<const StringView>(&path, 1));
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        auto actor = world->SpawnActor<T>();
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<World> world;
    bool ready = false;
};

// probe의 참조 칸을 쓴다.
template <class Write>
bool WriteProbe(World& world, ObjectHandle probe, Write&& write) noexcept {
    return world
        .With<ReferenceProbeComponent>(
            probe, [&](ReferenceProbeComponent& value) noexcept { write(value); })
        .IsOk();
}

bool Holds(Span<const ObjectHandle> targets, ObjectHandle target) noexcept {
    for (const ObjectHandle each : targets) {
        if (each == target) {
            return true;
        }
    }

    return false;
}

// 배치 소속 hook 상태다: owned Actor만 답한다.
struct MemberHook {
    static LevelPlacementMember Of(World&, ObjectHandle actor, void* user) noexcept {
        auto& hook = *static_cast<MemberHook*>(user);
        ++hook.calls;
        LevelPlacementMember member;
        if (actor == hook.owned) {
            member.instance = PlacedInstance;
            member.first = true;
        }

        return member;
    }

    static Result<uint32> Spawn(World&, ObjectHandle, Span<const uint32>, void*) noexcept {
        return Result<uint32>::Success(0);
    }

    ObjectHandle owned;
    uint32 calls = 0;
};

} // namespace

// 기본값은 UE URuntimePartitionLHGrid 값이고 꺼져 있다. 격자 번호 0은 주 격자, i + 1은 더한 격자다.
TEST(WorldStreaming_SettingsDefaultsAndGridIndex) {
    SystemAllocator allocator;
    WorldStreamingSettings streaming(allocator);
    CHECK(!streaming.enabled);
    CHECK(streaming.layerOperator == WorldLayerOperator::Or);
    CHECK(streaming.mainGrid.cellSize == 12800 && streaming.mainGrid.loadingRange == 25600);
    CHECK(streaming.mainGrid.is2D && streaming.mainGrid.name.IsNone());
    CHECK(streaming.GridCount() == 1);
    CHECK(&streaming.Grid(0) == &streaming.mainGrid);
    StreamingGrid first;
    first.cellSize = 100;
    StreamingGrid second;
    second.cellSize = 200;
    REQUIRE(streaming.additionalGrids.TryPushBack(first) &&
            streaming.additionalGrids.TryPushBack(second));
    CHECK(streaming.GridCount() == 3);
    CHECK(streaming.Grid(1).cellSize == 100 && streaming.Grid(2).cellSize == 200);
}

// 켠 설정의 규칙(2.1절): 격자 이름·크기·원점, 층 에셋·부모. 저장과 쿠킹 지점이 같은 위반을 내고,
// 끈 설정과 쿠킹 본문 로드는 보지 않는다.
TEST(WorldStreaming_SaveCheckRejectsBadSettings) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    constexpr const char* foliage = "Foliage";

    // 올바른 설정: 주 격자 이름은 비워도 되고, 부모는 앞 원소다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddGrid(value, foliage) && fixture.AddGrid(value, "Buildings") &&
               fixture.AddLayer(value, NightLayer) && fixture.AddLayer(value, RainLayer, 0);
    }));
    CHECK(fixture.Expect({}));

    // 빈 이름·앞 격자와 같은 이름·이름 없는 주 격자의 이름("Main").
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddGrid(value, "") && fixture.AddGrid(value, foliage) &&
               fixture.AddGrid(value, foliage) && fixture.AddGrid(value, DefaultStreamingGridName);
    }));
    const StringView names[] = {"streaming.additionalGrids[0].name",
                                "streaming.additionalGrids[2].name",
                                "streaming.additionalGrids[3].name"};
    CHECK(fixture.Expect(names));

    // 이름 붙인 주 격자와 겹치면 위반이고, 그때 "Main"은 다른 격자가 써도 된다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        value.mainGrid.name = fixture.NameOf("Ground");
        return fixture.AddGrid(value, DefaultStreamingGridName) && fixture.AddGrid(value, "Ground");
    }));
    CHECK(fixture.ExpectOne("streaming.additionalGrids[1].name"));

    // 크기 0·음수와 유한하지 않은 원점.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        value.mainGrid.cellSize = 0;
        value.mainGrid.loadingRange = -1;
        value.mainGrid.origin.y = INFINITY;
        if (!fixture.AddGrid(value, foliage)) {
            return false;
        }

        value.additionalGrids[0].cellSize = -5;
        value.additionalGrids[0].loadingRange = 0;
        value.additionalGrids[0].origin.x = NAN;
        return true;
    }));
    const StringView sizes[] = {"streaming.mainGrid.cellSize",
                                "streaming.mainGrid.loadingRange",
                                "streaming.mainGrid.origin",
                                "streaming.additionalGrids[0].cellSize",
                                "streaming.additionalGrids[0].loadingRange",
                                "streaming.additionalGrids[0].origin"};
    CHECK(fixture.Expect(sizes));

    // navigation 묶음 칸의 하한이다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        value.navigationChunkSize = MinStreamingNavigationChunkSize;
        return true;
    }));
    CHECK(fixture.Expect({}));
    for (const int32 size : {MinStreamingNavigationChunkSize - 1, 0, -1}) {
        REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
            value.navigationChunkSize = size;
            return true;
        }));
        CHECK(fixture.ExpectOne("streaming.navigationChunkSize"));
    }

    // 빈 층·겹친 층, 자기·뒤 원소·범위 밖 부모.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddLayer(value, 0) && fixture.AddLayer(value, NightLayer, 1) &&
               fixture.AddLayer(value, NightLayer, 0) && fixture.AddLayer(value, RainLayer, 9) &&
               fixture.AddLayer(value, 0, -2);
    }));
    const StringView layers[] = {"streaming.layers[0].layer", "streaming.layers[1].parent",
                                 "streaming.layers[2].layer", "streaming.layers[3].parent",
                                 "streaming.layers[4].layer", "streaming.layers[4].parent"};
    CHECK(fixture.Expect(layers));

    // 저장 navmesh에 넣을 층은 맵의 층이어야 한다. 같은 층을 두 번 적어도 된다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddLayer(value, NightLayer) && fixture.AddLayer(value, RainLayer) &&
               fixture.AddBaseNavigationLayer(value, RainLayer) &&
               fixture.AddBaseNavigationLayer(value, RainLayer);
    }));
    CHECK(fixture.Expect({}));
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddLayer(value, NightLayer) &&
               fixture.AddBaseNavigationLayer(value, RainLayer) &&
               fixture.AddBaseNavigationLayer(value, NightLayer) &&
               fixture.AddBaseNavigationLayer(value, 0);
    }));
    const StringView navigation[] = {"streaming.baseNavigationLayers[0]",
                                     "streaming.baseNavigationLayers[2]"};
    CHECK(fixture.Expect(navigation));
    // 맵의 빈 층 칸과 빈 값이 서로 맞는 것으로 치지 않는다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddLayer(value, 0) && fixture.AddBaseNavigationLayer(value, 0);
    }));
    const StringView empties[] = {"streaming.layers[0].layer", "streaming.baseNavigationLayers[0]"};
    CHECK(fixture.Expect(empties));

    // 쿠킹 본문 로드는 다시 보지 않는다.
    Array<LevelDiagnostic> found(fixture.allocator);
    CHECK(fixture.Validate(LevelCheckPoint::CookedLoad, found));
    CHECK(found.IsEmpty());

    // 끄면 같은 값도 통과한다.
    REQUIRE(fixture.world->WithWorldSettings<WorldSettings>(
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = false; }));
    CHECK(fixture.Expect({}));
    CHECK(LevelDiagnosticCodeName(LevelDiagnosticCode::InvalidStreamingSettings) ==
          StringView("InvalidStreamingSettings"));
    REQUIRE(fixture.world->Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA

// HLOD 격자의 규칙이다(Docs/Design/Hlod 2.2절).
TEST(WorldStreaming_SaveCheckRejectsBadHlodGrids) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    constexpr const char* foliage = "Foliage";

    // 다른 소스 격자면 같은 이름과 같은 층을 써도 된다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddGrid(value, foliage) &&
               fixture.AddHlodGrid(value, "Far", "", {NightLayer, RainLayer}) &&
               fixture.AddHlodGrid(value, "Far", foliage, {NightLayer}) &&
               fixture.AddHlodGrid(value, "Farther", "", {});
    }));
    CHECK(fixture.Expect({}));

    // 빈 이름, ':', 자동 격자의 이름(대소문자를 가리지 않는다), 같은 소스 격자에서 겹친 이름이다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddHlodGrid(value, "", "", {}) &&
               fixture.AddHlodGrid(value, "A:B", "", {}) &&
               fixture.AddHlodGrid(value, "Hlod0", "", {}) &&
               fixture.AddHlodGrid(value, "hLOD12", "", {}) &&
               fixture.AddHlodGrid(value, "Far", "", {}) &&
               fixture.AddHlodGrid(value, "FAR", "", {});
    }));
    const StringView names[] = {"streaming.hlodGrids[0].name", "streaming.hlodGrids[1].name",
                                "streaming.hlodGrids[2].name", "streaming.hlodGrids[3].name",
                                "streaming.hlodGrids[5].name"};
    CHECK(fixture.Expect(names));

    // 앞부분만 같은 이름은 자동 격자의 이름이 아니다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddHlodGrid(value, "Hlod", "", {}) &&
               fixture.AddHlodGrid(value, "Hlod1Far", "", {}) &&
               fixture.AddHlodGrid(value, "MyHlod1", "", {});
    }));
    CHECK(fixture.Expect({}));

    // 빈 소스 격자와 이름 없는 주 격자의 기본 이름은 같은 격자다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddHlodGrid(value, "Far", "", {NightLayer}) &&
               fixture.AddHlodGrid(value, "Far", DefaultStreamingGridName, {NightLayer});
    }));
    const StringView same[] = {"streaming.hlodGrids[1].name", "streaming.hlodGrids[1].layers"};
    CHECK(fixture.Expect(same));

    // 주 격자에 이름이 있으면 기본 이름은 없는 격자다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        value.mainGrid.name = fixture.NameOf("Ground");
        return fixture.AddHlodGrid(value, "A", "Ground", {}) &&
               fixture.AddHlodGrid(value, "B", "", {}) &&
               fixture.AddHlodGrid(value, "C", DefaultStreamingGridName, {}) &&
               fixture.AddHlodGrid(value, "D", foliage, {});
    }));
    const StringView sources[] = {"streaming.hlodGrids[2].sourceGrid",
                                  "streaming.hlodGrids[3].sourceGrid"};
    CHECK(fixture.Expect(sources));

    // 빈 층, 한 격자와 두 격자에서 겹친 층이다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        return fixture.AddHlodGrid(value, "A", "", {NightLayer, 0}) &&
               fixture.AddHlodGrid(value, "B", "", {RainLayer, RainLayer}) &&
               fixture.AddHlodGrid(value, "C", "", {NightLayer});
    }));
    const StringView layers[] = {"streaming.hlodGrids[0].layers", "streaming.hlodGrids[1].layers",
                                 "streaming.hlodGrids[2].layers"};
    CHECK(fixture.Expect(layers));

    // 크기와 범위의 하한은 1이다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        if (!fixture.AddHlodGrid(value, "A", "", {}) || !fixture.AddHlodGrid(value, "B", "", {})) {
            return false;
        }

        value.hlodGrids[0].cellSize = 1;
        value.hlodGrids[0].loadingRange = 1;
        value.hlodGrids[1].cellSize = 0;
        value.hlodGrids[1].loadingRange = -1;
        return true;
    }));
    const StringView sizes[] = {"streaming.hlodGrids[1].cellSize",
                                "streaming.hlodGrids[1].loadingRange"};
    CHECK(fixture.Expect(sizes));

    // 보통 격자의 이름에도 ':'을 쓸 수 없다.
    REQUIRE(fixture.Settings([&](WorldStreamingSettings& value) noexcept {
        value.mainGrid.name = fixture.NameOf("Main:Hlod0");
        return fixture.AddGrid(value, "A:B");
    }));
    const StringView separated[] = {"streaming.mainGrid.name", "streaming.additionalGrids[0].name"};
    CHECK(fixture.Expect(separated));
    REQUIRE(fixture.world->Shutdown());
}

// Actor와 Component의 HLOD 칸이다(Docs/Design/Hlod 2.3절): 기본값과 setter. 파괴를
// 요청한 Actor는 ActorSetters 시험이 본다.
TEST(WorldStreaming_HlodFields) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    SoftObjectRef<Object> layer(fixture.allocator);
    REQUIRE(layer.TryAssign(LayerId(NightLayer), ""));
    const ObjectHandle actor = fixture.Spawn<Actor>();
    auto changed = world.With<Actor>(actor, [&](Actor& value) noexcept {
        const bool defaults = value.IncludesInHlod() && value.HlodLayer().IsNull();
        return defaults && value.SetIncludeInHlod(false).IsOk() && !value.IncludesInHlod() &&
               value.SetHlodLayer(layer).IsOk() && value.HlodLayer() == layer;
    });
    CHECK(changed && changed.Value());

    const ObjectHandle owner = fixture.Spawn<Actor>();
    auto component = world.AddComponent<BoxComponent>(owner);
    REQUIRE(component);
    auto batched = world.With<BoxComponent>(component.Value(), [](BoxComponent& value) noexcept {
        const bool defaults = value.IncludesInHlod() && value.HlodBatching() == HlodBatching::None;
        value.SetIncludeInHlod(false);
        value.SetHlodBatching(HlodBatching::MeshSections);
        return defaults && !value.IncludesInHlod() &&
               value.HlodBatching() == HlodBatching::MeshSections;
    });
    CHECK(batched && batched.Value());
    REQUIRE(world.Shutdown());
}

// 클래스 기본값(2.3절 표): 맵 전체에 하나인 Actor는 끔·잠김, 안개 볼륨은 끔·바꿀 수 있음, 보통
// Actor는 켬이다. 잠긴 클래스에 켜기를 주면 InvalidArgument고 값은 그대로다.
TEST(WorldStreaming_ActorClassDefaults) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    struct Row {
        TypeId type;
        bool spatial;
        bool locked;
    };
    const Row rows[] = {
        {ObjectTypeIdOf<Actor>(), true, false},
        {ObjectTypeIdOf<PointLight>(), true, false},
        {ObjectTypeIdOf<LocalFogVolume>(), false, false},
        {ObjectTypeIdOf<HeightFog>(), false, true},
        {ObjectTypeIdOf<SkyAtmosphere>(), false, true},
        {ObjectTypeIdOf<VolumetricCloud>(), false, true},
        {ObjectTypeIdOf<HeterogeneousVolume>(), false, true},
        {ObjectTypeIdOf<DirectionalLight>(), false, true},
        {ObjectTypeIdOf<SkyLight>(), false, true},
    };
    const auto matches = [&world](ObjectHandle actor, const Row& row) noexcept {
        auto checked = world.With<Actor>(actor, [&](Actor& value) noexcept {
            const bool defaults = value.IsSpatiallyLoaded() == row.spatial &&
                                  value.CanBeSpatiallyLoaded() == !row.locked &&
                                  value.RuntimeGrid().IsNone() && value.WorldLayers().IsEmpty();
            const Result<void> on = value.SetSpatiallyLoaded(true);
            const bool switched =
                row.locked ? on.Error() == ErrorCode::InvalidArgument && !value.IsSpatiallyLoaded()
                           : on.IsOk() && value.IsSpatiallyLoaded();
            return defaults && switched && value.SetSpatiallyLoaded(false).IsOk() &&
                   !value.IsSpatiallyLoaded();
        });
        return checked && checked.Value();
    };
    for (const Row& row : rows) {
        auto actor = world.SpawnActor(row.type);
        REQUIRE(actor);
        CHECK(matches(actor.Value(), row));
    }

    // 레벨 스크립트는 SetLevelScript만 만든다.
    auto script =
        world.SetLevelScript(world.PersistentLevel(), ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(script);
    CHECK(matches(script.Value(), Row{ObjectTypeIdOf<LevelScript>(), false, true}));

    auto settings = world.WithWorldSettings<WorldSettings>([](WorldSettings& value) noexcept {
        return !value.IsSpatiallyLoaded() && !value.CanBeSpatiallyLoaded();
    });
    CHECK(settings && settings.Value());
    REQUIRE(world.Shutdown());
}

// 격자·층 setter: 층은 통째로 바뀌고, 다른 pool의 이름 토큰은 거부하며 값이 그대로다. 파괴 요청한
// Actor는 Destroyed다.
TEST(WorldStreaming_ActorSetters) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn<Actor>();
    NamePool foreign(fixture.allocator);
    REQUIRE(foreign.Initialize());
    auto stranger = foreign.TryIntern("Stranger");
    REQUIRE(stranger);
    const Name foliage = fixture.NameOf("Foliage");
    auto written = world.With<Actor>(actor, [&](Actor& value) noexcept {
        SoftObjectRef<Object> layers[2] = {SoftObjectRef<Object>(fixture.allocator),
                                           SoftObjectRef<Object>(fixture.allocator)};
        return layers[0].TryAssign(LayerId(NightLayer), "").IsOk() &&
               layers[1].TryAssign(LayerId(RainLayer), "").IsOk() &&
               value.SetRuntimeGrid(foliage).IsOk() && value.RuntimeGrid() == foliage &&
               !value.SetRuntimeGrid(stranger.Value()) && value.RuntimeGrid() == foliage &&
               value.SetWorldLayers(Span<const SoftObjectRef<Object>>(layers, 2)).IsOk() &&
               value.WorldLayers().Size() == 2 &&
               value.WorldLayers()[1].asset == LayerId(RainLayer) &&
               value.SetWorldLayers(Span<const SoftObjectRef<Object>>(layers, 1)).IsOk() &&
               value.WorldLayers().Size() == 1 && value.SetRuntimeGrid(Name{}).IsOk() &&
               value.RuntimeGrid().IsNone();
    });
    CHECK(written && written.Value());

    REQUIRE(world.DestroyActor(actor));
    auto refused = world.With<Actor>(actor, [&](Actor& value) noexcept {
        return value.SetRuntimeGrid(foliage).Error() == ErrorCode::Destroyed &&
               value.SetSpatiallyLoaded(false).Error() == ErrorCode::Destroyed &&
               value.SetWorldLayers({}).Error() == ErrorCode::Destroyed &&
               value.SetIncludeInHlod(false).Error() == ErrorCode::Destroyed &&
               value.SetHlodLayer(SoftObjectRef<Object>(fixture.allocator)).Error() ==
                   ErrorCode::Destroyed;
    });
    // 파괴 요청 뒤에도 정리 전까지는 빌릴 수 있다.
    CHECK(!refused || refused.Value());
    REQUIRE(world.Shutdown());
    CHECK(foreign.Shutdown());
}

// 공간 로드를 막는 클래스는 사용자·도구 편집에서 spatiallyLoaded를 잠근다. undo와 다른 필드,
// 막지 않는 클래스는 열려 있다. 자기 CanEdit이 있는 WorldSettings·LevelScript도 함께 본다.
TEST(WorldStreaming_ActorEditLock) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    Guid spatialField{};
    for (const FieldSchema& field : GeneratedType<Actor>::Schema().fields) {
        const Span<const char> tool = EffectiveToolName(field);
        if (StringView(tool.Data(), tool.Size()) == Actor::SpatiallyLoadedFieldName) {
            spatialField = field.id;
        }
    }

    REQUIRE(!(spatialField == Guid{}));
    const auto locked = [&](const auto& value) noexcept {
        return !value.CanEdit(EditQuery{spatialField, PropertyPath{}, EditOrigin::User}) &&
               !value.CanEdit(EditQuery{spatialField, PropertyPath{}, EditOrigin::Tool}) &&
               value.CanEdit(EditQuery{spatialField, PropertyPath{}, EditOrigin::Undo}) &&
               value.CanEdit(EditQuery{Guid{0x12, 0x34}, PropertyPath{}, EditOrigin::User});
    };
    auto fog = world.With<HeightFog>(fixture.Spawn<HeightFog>(), locked);
    auto made =
        world.SetLevelScript(world.PersistentLevel(), ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(made);
    auto script = world.With<LevelScript>(made.Value(), locked);
    auto settings = world.WithWorldSettings<WorldSettings>(locked);
    CHECK(fog && fog.Value());
    CHECK(script && script.Value());
    CHECK(settings && settings.Value());
    auto open = world.With<Actor>(fixture.Spawn<Actor>(), [&](const Actor& value) noexcept {
        return value.CanEdit(EditQuery{spatialField, PropertyPath{}, EditOrigin::User}) &&
               value.CanEdit(EditQuery{spatialField, PropertyPath{}, EditOrigin::Tool});
    });
    CHECK(open && open.Value());
    REQUIRE(world.Shutdown());
}

#endif

// Actor 참조 모으기: 강한·weak·Map 참조를 처음 본 순서로 겹치지 않게 모으고, 자기 안 객체와
// EditorOnly 필드·EditorOnly Component·EditorOnly Actor의 참조는 뺀다. Actor가 아니면
// TypeMismatch다.
TEST(WorldStreaming_CollectActorReferences) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle holder = fixture.Spawn<Actor>();
    const ObjectHandle strong = fixture.Spawn<Actor>();
    const ObjectHandle weak = fixture.Spawn<Actor>();
    const ObjectHandle mapped = fixture.Spawn<Actor>();
    const ObjectHandle editorTarget = fixture.Spawn<Actor>();
    auto weakPart = world.AddComponent<SaveComponent>(weak);
    auto probe = world.AddComponent<ReferenceProbeComponent>(holder);
    auto own = world.AddComponent<SaveComponent>(holder);
    REQUIRE(weakPart && probe && own);
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    const auto refer = [&](ReferenceProbeComponent& value) noexcept {
        CHECK(registry.SetReference(access, probe.Value(), value.strong, strong));
        CHECK(registry.SetMapReference(access, probe.Value(), value.mapped, 1, mapped));
        CHECK(registry.SetMapReference(access, probe.Value(), value.mapped, 2, strong));
        value.weak = WeakObjectRef<Object>(weakPart.Value());
#if ROCKS_WITH_EDITOR_DATA
        CHECK(registry.SetReference(access, probe.Value(), value.editorStrong, editorTarget));
#endif
    };
    REQUIRE(WriteProbe(world, probe.Value(), refer));

    Array<ObjectHandle> found(fixture.allocator);
    REQUIRE(CollectActorReferences(registry, access, holder, found, LooseReferences::Skip));
    CHECK(Holds(found.View(), strong));
    CHECK(Holds(found.View(), weakPart.Value()));
    CHECK(Holds(found.View(), mapped));
    CHECK(!Holds(found.View(), editorTarget));
    CHECK(!Holds(found.View(), own.Value()) && !Holds(found.View(), holder));
    // strong은 두 자리에서 가리켜도 한 번이다.
    usize repeats = 0;
    for (const ObjectHandle each : found) {
        repeats += each == strong ? 1 : 0;
    }

    CHECK(repeats == 1);

    // 이어 모아도 앞서 있던 값과 겹치지 않는다.
    const usize before = found.Size();
    REQUIRE(CollectActorReferences(registry, access, holder, found, LooseReferences::Skip));
    CHECK(found.Size() == before);

    // EditorOnly Actor는 쿠킹에 없으므로 참조도 없다.
    const ObjectHandle marker = fixture.Spawn<EditorMarkerActor>();
    auto markerProbe = world.AddComponent<ReferenceProbeComponent>(marker);
    REQUIRE(markerProbe);
    REQUIRE(WriteProbe(world, markerProbe.Value(), [&](ReferenceProbeComponent& value) noexcept {
        CHECK(registry.SetReference(access, markerProbe.Value(), value.strong, strong));
    }));
    Array<ObjectHandle> none(fixture.allocator);
    REQUIRE(CollectActorReferences(registry, access, marker, none, LooseReferences::Skip));
    CHECK(none.IsEmpty());

    CHECK(CollectActorReferences(registry, access, probe.Value(), none, LooseReferences::Skip)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(!CollectActorReferences(registry, access, ObjectHandle{}, none, LooseReferences::Skip));
    REQUIRE(world.Shutdown());
}

// 배치 소속 묻기: hook이 없거나 memberOf가 null이면 빈 값, 답한 hook의 값을 그대로 돌려준다.
TEST(WorldStreaming_PlacementMember) {
    StreamingFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle placed = fixture.Spawn<Actor>();
    const ObjectHandle plain = fixture.Spawn<Actor>();
    CHECK(world.GetPlacementMember(placed).instance == Guid{});

    MemberHook hook;
    hook.owned = placed;
    LevelPlacementHooks silent;
    silent.spawn = &MemberHook::Spawn;
    silent.user = &hook;
    REQUIRE(world.BindLevelPlacementHooks(GeneratedType<world_fixture::SaveWeakPlacement>::Id(),
                                          silent));
    CHECK(world.GetPlacementMember(placed).instance == Guid{});
    CHECK(hook.calls == 0);

    LevelPlacementHooks answering = silent;
    answering.memberOf = &MemberHook::Of;
    REQUIRE(world.BindLevelPlacementHooks(GeneratedType<SavePlacement>::Id(), answering));
    const LevelPlacementMember member = world.GetPlacementMember(placed);
    CHECK(member.instance == PlacedInstance && member.first);
    CHECK(world.GetPlacementMember(plain).instance == Guid{});
    CHECK(hook.calls == 2);
    REQUIRE(world.Shutdown());
}

} // namespace world_streaming_settings_tests_file
