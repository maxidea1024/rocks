#include "LevelCellLoadTestSupport.h"

#include <Engine/Engine.h>
#include <Engine/EngineBlockingSection.h>
#include <EngineAssets/Tests/EngineAssetsTestSupport.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/PlayerController.generated.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

// 쿠킹한 맵을 엔진에서 열어 셀을 막고 기다리는 전체 경로의 시험이다(Docs/Design/WorldStreaming
// 4.7.2·4.7.3절, 5.5절 WS6): 디스크의 쿠킹 패키지 → EngineAssetsSubsystem → GameInstance의 맵 열기
// → WorldStreamingSubsystem.
namespace rocks::level_cell_engine_tests_file {

using namespace level_cell_load_test;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

namespace {

// 소스가 자기 셀 하나만 고르는 로드 범위다.
constexpr int32 NearRange = 500;

class PlaceSource final : public IStreamingSourceProvider {
public:
    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
        StreamingSource source(out.GetAllocator());
        source.location = location;
        return out.TryPushBack(Move(source));
    }

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return {};
    }

    Vec3d location = FirstPlace;
};

// BeginPlay 때 첫 셀이 들어와 있었는지 적는다.
class BeginPlayProbe final : public WorldSubsystem {
public:
    void OnWorldBeginPlay(World& world) noexcept override {
        ++begins;
        first = world.GetSubsystem<WorldStreamingSubsystem>()->CellState(firstCell);
    }

    static inline uint32 begins = 0;
    static inline uint32 firstCell = 0;
    static inline StreamingCellState first = StreamingCellState::Unloaded;
};

// 쿠킹한 셀 맵을 기본 맵으로 여는 엔진의 재료다.
struct CellMap {
    static Result<PreparedLevel> Prepare(World& world, void*) noexcept {
        LevelLoader* loader = world.GetSubsystem<LevelLoader>();
        SystemAllocator allocator;
        SoftObjectRef<LevelAsset> level(allocator);
        if (auto assigned = level.TryAssign(FixedId(MainId), ""); !assigned) {
            return Result<PreparedLevel>::Failure(assigned.Error());
        }

        LevelLoadOptions options;
        options.main = true;
        return loader->PrepareLevelNow(level, options);
    }

    static Result<void> Populate(World& world, PreparedLevel* prepared, void* context) noexcept {
        CellMap& map = *static_cast<CellMap*>(context);
        map.world = &world;
        if (auto added = world.AddStreamingSourceProvider(map.source); !added) {
            return added;
        }

        if (auto added = world.AddLevelListener(&OnLevel, &map); !added) {
            return added;
        }

        auto adopted = AdoptPreparedLevel(world, Move(*prepared));
        return adopted ? Result<void>::Success() : Result<void>::Failure(adopted.Error());
    }

    static void OnLevel(void* owner, World&, ObjectHandle, LevelChange change) noexcept {
        CellMap& map = *static_cast<CellMap*>(owner);
        if (change == LevelChange::Adopted) {
            ++map.adoptions;
            map.adoptedInSection = map.adoptedInSection || map.engine->IsBlockingAllowed();
        }
    }

    Engine* engine = nullptr;
    World* world = nullptr;
    PlaceSource source;
    uint32 adoptions = 0;
    // 편입 알림이 엔진 동기 구간 안에서 온 적이 있는지다.
    bool adoptedInSection = false;
};

Result<void> RegisterCellFixtures(ModuleRegistration& modules) noexcept {
    if (auto registered = engine_assets_test::RegisterFixtureTypes(modules); !registered) {
        return registered;
    }

    return level_streaming_test::RegisterFixtureTypes(modules)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

} // namespace

TEST(LevelCellEngine_BlocksWithRealAssets) {
    CellSceneOptions options;
    options.loadingRange = NearRange;
    CellLoadScene cooked("cell-engine", options);
    REQUIRE(cooked.ready);
    engine_assets_test::DiskScene disk("cell-engine");
    asset_test::LoaderNode& node = disk.scene.Add(MainId);
    node.cookedPackage = cooked.cooked.sink.Bytes();
    node.cookedSidecar = cooked.cooked.sidecar.Bytes();
    (void)disk.scene.Add(BaseId);
    REQUIRE(disk.Write());

    BeginPlayProbe::begins = 0;
    BeginPlayProbe::firstCell = static_cast<uint32>(cooked.CellAt(FirstCellX));
    const uint32 second = static_cast<uint32>(cooked.CellAt(SecondCellX));
    ConfigFixture settings(DevelopmentRules());
    REQUIRE(engine_assets_test::PrepareSettings(settings.Context(), disk.Root()));
    SystemAllocator allocator;
    CellMap map;
    const WorldSubsystemType worldSubsystems[] = {
        LevelLoader::Type(), WorldStreamingSubsystem::Type(),
        MakeSubsystemType<WorldSubsystem, BeginPlayProbe>("BeginPlayProbe")};
    GameInstanceConfig game;
    game.timeStep = {TickSeconds, 0.25, 8};
    game.worldSubsystems = worldSubsystems;
    game.defaultMap.name = "Cells";
    game.defaultMap.prepare = &CellMap::Prepare;
    game.defaultMap.populate = &CellMap::Populate;
    game.defaultMap.populateContext = &map;
    GameInstanceClient client(allocator, game);
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
    Engine engine(allocator);
    map.engine = &engine;
    EngineConfig config =
        engine_assets_test::MakeEngineConfig(&settings.Context(), subsystems, &client);
    config.registerModuleTypes = &RegisterCellFixtures;

    // 맵을 열 때 소스 둘레의 셀이 BeginPlay 전에 들어온다.
    REQUIRE(engine.Initialize(config));
    REQUIRE(map.world != nullptr);
    CHECK(BeginPlayProbe::begins == 1);
    CHECK(BeginPlayProbe::first == StreamingCellState::Activated);
    // 주 Level과 셀 하나다.
    CHECK(map.adoptions == 2);
    WorldStreamingSubsystem* streaming = map.world->GetSubsystem<WorldStreamingSubsystem>();
    REQUIRE(streaming != nullptr);
    CHECK(streaming->CellState(second) == StreamingCellState::Unloaded);

    // 순간 이동한 자리의 셀이 요청한 그 프레임에 들어온다.
    map.source.location = SecondPlace;
    map.world->RequestStreamingBlock(StreamingBlockScope::AllCells);
    REQUIRE(engine.RunFrame());
    CHECK(streaming->CellState(second) == StreamingCellState::Activated);
    // 로컬 플레이어도 소스다. 원점에 있는 동안 첫 셀을 붙든다.
    CHECK(streaming->CellState(BeginPlayProbe::firstCell) == StreamingCellState::Activated);
    CHECK(streaming->Stats().blocks == 2);
    CHECK(streaming->Stats().failedCells == 0);
    // 셀을 넣는 일은 구간 밖이라 게임 hook이 동기 로드를 하지 못한다.
    CHECK(!map.adoptedInSection);

    // 플레이어 소스를 끄면 남은 소스가 고르지 않는 첫 셀이 다음 프레임에 내려간다.
    uint32 players = 0;
    const auto turnOff = [](PlayerController& player) noexcept {
        player.streamingSourceEnabled = false;
    };
    map.world->ForEachActor([&](ObjectHandle actor) noexcept {
        if (map.world->With<PlayerController>(actor, turnOff)) {
            ++players;
        }
    });
    CHECK(players == 1);
    REQUIRE(engine.RunFrame());
    CHECK(streaming->CellState(BeginPlayProbe::firstCell) == StreamingCellState::Unloaded);
    CHECK(streaming->CellState(second) == StreamingCellState::Activated);
    CHECK(streaming->Stats().blocks == 2);

    // 구간 안의 편입은 거절되고, 준비한 레벨은 그대로 다시 쓸 수 있다.
    SoftObjectRef<LevelAsset> level(allocator);
    REQUIRE(level.TryAssign(FixedId(MainId), ""));
    LevelLoadOptions cell;
    cell.streamingCell = cooked.CellAt(BareCellX);
    LevelLoader* loader = map.world->GetSubsystem<LevelLoader>();
    auto prepared = loader->PrepareLevelNow(level, cell);
    REQUIRE(prepared);
    {
        // 편입까지 하는 요청은 구간 안에서 끝낼 수 없다. 실패하지 않고 걸린 채 남는다.
        uint32 calls = 0;
        auto counted = LevelLoadCallback::TryCreate(
            allocator, [&calls](Result<LoadedLevel>) noexcept { ++calls; });
        REQUIRE(counted);
        auto adopting = loader->RequestLevel(level, cell, Move(counted.Value()));
        REQUIRE(adopting);
        EngineBlockingSection section(engine, "LevelCellEngineTests");
        REQUIRE(section.IsOpen());
        CHECK(AdoptPreparedLevel(*map.world, Move(prepared.Value())).Error() ==
              ErrorCode::WrongContext);
        CHECK(loader->FinishRequest(adopting.Value()).Error() == ErrorCode::WrongContext);
        CHECK(calls == 0);
    }

    CHECK(prepared.Value().IsValid());
    CHECK(AdoptPreparedLevel(*map.world, Move(prepared.Value())));
    REQUIRE(engine.Shutdown());
}

} // namespace rocks::level_cell_engine_tests_file
