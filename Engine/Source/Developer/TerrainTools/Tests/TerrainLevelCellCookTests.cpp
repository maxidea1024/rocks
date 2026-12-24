// region으로 나눈 지형의 스트리밍 레벨을 쿠킹해 셀마다 올리고 내리는 시험이다(Docs/Design/Terrain
// 9.8.4절 TN12b2): 주인은 주 레벨에, region은 자기 자리의 셀에 든다. 올라온 셀의 자리만 높이 질의와
// ray와 화면 값에 답하고, 올리는 차례를 바꾸거나 내렸다 다시 올려도 편집 World와 같다. Tryout도
// 같은 셀로 나누고 region의 텍스처 묶음을 셀과 함께 싣는다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "TerrainLevelCookTestSupport.h"

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Base/InitializerList.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Terrain/Render/TerrainHeightmapSlot.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <TerrainTools/World/TerrainLevelTags.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <string.h>

namespace rocks::test::terrain_level_cell_cook_tests_file {

using namespace rocks::test::terrain_level_cook;

namespace {

// 가로 네 component를 둘씩 region 둘로 나눈다. region은 1400cm이고 셀보다 작다. 지형 가운데가
// x = 0이라 왼쪽 region의 셀은 -1번, 오른쪽은 0번 칸이다.
constexpr LevelTerrainShape CellShape{4, 2, 2, 1500, 750.0};
constexpr usize CellCount = 2;
constexpr usize ComponentsPerRegion = 4;
constexpr int64 CellColumns[CellCount] = {-1, 0};
// 정점 사이의 점이다(지형 가운데에서 잰 자리, region마다 셋).
constexpr double CellPoints[CellCount][3][2] = {{{-1333.0, -610.0}, {-701.0, 15.0}, {-20.0, 350.0}},
                                                {{20.0, -333.0}, {690.0, 5.0}, {1290.0, 612.0}}};

// 올라온 region의 자리만 편집 World와 같은 값을 내는지 본다.
void CheckLoadedCells(LevelCookProject& project, LevelCookedGame& game,
                      const bool (&loaded)[CellCount]) noexcept {
    usize expected = 0;
    for (usize region = 0; region < CellCount; ++region) {
        expected += loaded[region] ? ComponentsPerRegion : 0;
        for (const double (&point)[2] : CellPoints[region]) {
            const LevelGround editor = LevelGroundAt(*project.world, project.terrainGuid, point[0],
                                                     CellShape.centerY + point[1]);
            const LevelGround cooked = LevelGroundAt(*game.world, project.terrainGuid, point[0],
                                                     CellShape.centerY + point[1]);
            REQUIRE(editor.height.HasValue() && editor.hit);
            CHECK(cooked.height.HasValue() == loaded[region] && cooked.hit == loaded[region]);
            if (cooked.height && cooked.hit) {
                CHECK(*cooked.height == *editor.height);
                CHECK(math::Abs(cooked.hitZ - editor.hitZ) <= LevelHitTolerance);
            }
        }
    }

    CHECK(LevelDrawnComponents(game, project.terrainGuid) == expected);
    const TerrainInfo* info = game.Subsystem().FindInfo(project.terrainGuid);
    REQUIRE(info != nullptr);
    CHECK(!info->Owner().IsNull());
    CHECK(info->ComponentCount() == expected && info->CollisionComponentCount() == expected);
    CHECK(!game.Subsystem().HasMergeRequests(project.terrainGuid));
}

// world의 칸 key component가 쓰는 heightmap이다(없으면 null).
SharedPtr<TerrainRenderTexture> CellHeightmap(World& world, const Guid& terrain,
                                              IntVec2 key) noexcept {
    SharedPtr<TerrainRenderTexture> found;
    const TerrainInfo* info = world.GetSubsystem<TerrainWorldSubsystem>()->FindInfo(terrain);
    if (info != nullptr) {
        (void)world.With<TerrainComponent>(
            info->FindComponent(key),
            [&](TerrainComponent& value) noexcept { found = value.HeightmapSlot().heightmap; });
    }

    return found;
}

// 편집 World의 레벨을 셀로 나눠 뜬 Tryout World다.
struct TryoutCells {
    TryoutCells(AssetEnv& sceneEnv, LevelCookProject& cookProject) noexcept
        : env(sceneEnv), project(cookProject), body(sceneEnv.allocator), cells(sceneEnv.allocator) {
        subsystems[0] = PhysicsWorldSubsystem::Type();
        subsystems[1] = TerrainWorldSubsystem::Type();
        ready = Open();
    }

    ~TryoutCells() {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    bool Open() noexcept {
        if (!SyncLevelsForTryout(*project.world) ||
            !EncodeLevelForTryout(env.allocator, *project.world, project.level, nullptr, body) ||
            !EncodeLevelStreamingForTryout(env.allocator, *project.world, project.level,
                                           project.hooks, project.set, body)) {
            return false;
        }

        constexpr uint64 TryoutSalt = 9;
        auto made = UniquePtr<World>::TryMake(
            env.allocator, env.allocator, env.types,
            LevelWorldDesc("ValleyTryout", WorldKind::Tryout, TryoutSalt, env,
                           Span<const WorldSubsystemType>(subsystems, 2)));
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        TryoutLevelAdoption report;
        auto prepared = PrepareTryoutStreamingLevel(env.allocator, *world, body, nullptr, cells,
                                                    report, nullptr);
        return prepared && world->ReserveMainLevel(prepared.Value().Level()) &&
               AdoptPreparedTryoutLevel(*world, Move(prepared.Value()), report);
    }

    // 칸 x의 셀을 편입한 Level이다(실패하면 null).
    ObjectHandle OpenCell(int64 x) noexcept {
        for (usize cell = 0; cell < cells.records.Size(); ++cell) {
            if (cells.records[cell].x != x) {
                continue;
            }

            auto prepared = PrepareTryoutCell(env.allocator, *world, body, cells,
                                              static_cast<uint32>(cell), nullptr);
            if (!prepared) {
                return {};
            }

            auto adopted = AdoptPreparedLevel(*world, Move(prepared.Value()));
            return adopted ? adopted.Value().level : ObjectHandle{};
        }

        return {};
    }

    AssetEnv& env;
    LevelCookProject& project;
    TryoutLevelBody body;
    TryoutLevelCells cells;
    WorldSubsystemType subsystems[2] = {};
    UniquePtr<World> world;
    bool ready = false;
};

// region마다 다른 원본이다(component가 덮어쓰는 머티리얼 — 쿠킹은 id와 색인만 본다).
constexpr uint64 CellMaterialIds[CellCount] = {BaseId, LeafId};

// 조합 머티리얼 자리에 빈 TestAsset을 만드는 생성기다. 이름만 제품과 같다.
class CellCombinationGenerator final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return TerrainMaterialGeneratorName;
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override {
        out.type = IdOf<TestAsset>();
        return out.dependencies.TryPushBack(
            PackageDependencyEntry{recipe.source, PackageDependencyKind::Hard, TypeId{}, false});
    }

    Result<void> Build(const DerivedAssetBuildContext&) const noexcept override {
        return Result<void>::Success();
    }
};

// region마다 CellMaterialIds의 원본을 쓰게 하고 레벨을 다시 저장한다.
bool AssignCellMaterials(LevelCookProject& project) noexcept {
    Sources sources(project.env.allocator);
    PackageReadOptions read;
    read.engineVersion = TestEngineVersion;
    if (!MakeSources(project.env, sources) ||
        !project.files.AddFile("Content/Base.rasset", sources.base.View()) ||
        !project.files.AddFile("Content/Leaf.rasset", sources.leaf.View()) ||
        !project.index.Rebuild(project.files, read) ||
        !RegisterTerrainLevelTags(project.hooks, project.tokens)) {
        return false;
    }

    const TerrainInfo* info =
        project.world->GetSubsystem<TerrainWorldSubsystem>()->FindInfo(project.terrainGuid);
    if (info == nullptr) {
        return false;
    }

    for (int32 y = 0; y < CellShape.componentsY; ++y) {
        for (int32 x = 0; x < CellShape.componentsX; ++x) {
            const uint64 material = CellMaterialIds[x / CellShape.gridSize];
            auto assigned = project.world->With<TerrainComponent>(
                info->FindComponent(IntVec2{x, y}), [&](TerrainComponent& value) noexcept {
                    return value.overrideMaterial.TryAssign(FixedId(material), StringView());
                });
            if (!assigned) {
                return false;
            }
        }
    }

    return project.Save();
}

// region의 조합이 메모리에 있는지 region마다 본다. 내린 것이 비워질 때까지 진행을 돌린다.
bool HoldsCombinations(LevelCookedGame& game, const bool (&expected)[CellCount]) noexcept {
    for (uint32 round = 0; round < LevelLoadRounds; ++round) {
        bool same = true;
        for (usize region = 0; region < CellCount; ++region) {
            auto id = DerivedAssetId(
                {TerrainMaterialGeneratorName, FixedId(CellMaterialIds[region]), StringView()});
            same = same && id &&
                   game.rig.manager->Loader().FindPackage(id.Value()).IsOk() == expected[region];
        }

        if (same) {
            return true;
        }

        if (!game.rig.Settle()) {
            return false;
        }
    }

    return false;
}

} // namespace

TEST(TerrainTools_LevelCellsLoadInAnyOrder) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    TerrainTestLogs logs;
    LevelCookProject project(env, "terrain-level-cells", CellShape);
    REQUIRE(project.ready);
    REQUIRE(project.Cook("Windows", false));

    uint64 salt = 1;
    for (const usize first : {usize{0}, usize{1}}) {
        const usize second = CellCount - 1 - first;
        LevelCookedGame game(env);
        REQUIRE(game.Start(project, "Windows", salt++));
        usize cells = 0;
        REQUIRE(game.CellAt(CellColumns[first], 0, &cells) != NoStreamingCell);
        CHECK(cells == CellCount);
        CheckLoadedCells(project, game, {false, false});

        LoadedLevel levels[CellCount];
        REQUIRE(game.LoadCell(CellColumns[first], 0, levels[first]));
        CheckLoadedCells(project, game, {first == 0, first == 1});
        REQUIRE(game.LoadCell(CellColumns[second], 0, levels[second]));
        CheckLoadedCells(project, game, {true, true});

        // 먼저 올린 셀을 내려도 다른 셀은 그대로이고, 다시 올리면 처음과 같다.
        REQUIRE(game.Unload(levels[first]));
        CheckLoadedCells(project, game, {second == 0, second == 1});
        REQUIRE(game.LoadCell(CellColumns[first], 0, levels[first]));
        CheckLoadedCells(project, game, {true, true});
        REQUIRE(game.Unload(levels[second]) && game.Unload(levels[first]));
        CheckLoadedCells(project, game, {false, false});
    }

    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// region의 조합 머티리얼은 쿠킹 대상이 되고, 그 region의 셀이 올라와 있는 동안만 메모리에 있다.
TEST(TerrainTools_LevelCellsHoldTheirCombinations) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    TerrainTestLogs logs;
    const CellCombinationGenerator generator;
    LevelCookProject project(env, "terrain-level-combinations", CellShape);
    project.generator = &generator;
    REQUIRE(project.ready && AssignCellMaterials(project));
    REQUIRE(project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(project, "Windows", 1));
    CHECK(HoldsCombinations(game, {false, false}));

    LoadedLevel left;
    LoadedLevel right;
    REQUIRE(game.LoadCell(CellColumns[1], 0, right));
    CHECK(HoldsCombinations(game, {false, true}));
    REQUIRE(game.LoadCell(CellColumns[0], 0, left));
    CHECK(HoldsCombinations(game, {true, true}));
    REQUIRE(game.Unload(right));
    CHECK(HoldsCombinations(game, {true, false}));
    REQUIRE(game.LoadCell(CellColumns[1], 0, right));
    CHECK(HoldsCombinations(game, {true, true}));
    REQUIRE(game.Unload(left) && game.Unload(right));
    CHECK(HoldsCombinations(game, {false, false}));
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// 가까울 때만 읽지 않는 region은 주 레벨에 든다.
TEST(TerrainTools_LevelCellsKeepAlwaysLoadedRegions) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    LevelCookProject project(env, "terrain-level-always", CellShape);
    REQUIRE(project.ready);
    const TerrainInfo* info =
        project.world->GetSubsystem<TerrainWorldSubsystem>()->FindInfo(project.terrainGuid);
    REQUIRE(info != nullptr && info->RegionCount() == CellCount);
    REQUIRE(
        project.world->With<Actor>(info->ComponentProxy(IntVec2{0, 0}), [](Actor& region) noexcept {
            return region.SetSpatiallyLoaded(false);
        }));
    REQUIRE(project.Save() && project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(project, "Windows", 1));
    CHECK(game.CellAt(CellColumns[0], 0) == NoStreamingCell);
    CheckLoadedCells(project, game, {true, false});
    LoadedLevel right;
    REQUIRE(game.LoadCell(CellColumns[1], 0, right));
    CheckLoadedCells(project, game, {true, true});
}

// Tryout도 셀마다 region을 싣는다. region의 component 넷은 사본 한 장을 나누고 byte가 편집 World와
// 같다. 내렸다 다시 올린 셀은 새 사본을 갖는다.
TEST(TerrainTools_TryoutCellsCarryRenderData) {
    AssetEnv env;
    REQUIRE(LevelRegisterTypes(env));
    TerrainTestLogs logs;
    LevelCookProject project(env, "terrain-tryout-cells", CellShape);
    REQUIRE(project.ready);
    REQUIRE(TerrainWorldRenderData::Process(*project.world, project.terrainGuid));
    TryoutCells tryout(env, project);
    REQUIRE(tryout.ready && tryout.cells.records.Size() == CellCount);
    CHECK(!CellHeightmap(*tryout.world, project.terrainGuid, IntVec2{0, 0}));

    for (const usize region : {usize{1}, usize{0}}) {
        SharedPtr<TerrainRenderTexture> previous;
        for (uint32 round = 0; round < 2; ++round) {
            const ObjectHandle level = tryout.OpenCell(CellColumns[region]);
            REQUIRE(!level.IsNull());
            const int32 left = static_cast<int32>(region) * CellShape.gridSize;
            SharedPtr<TerrainRenderTexture> shared;
            for (int32 index = 0; index < static_cast<int32>(ComponentsPerRegion); ++index) {
                const IntVec2 key{left + index % CellShape.gridSize, index / CellShape.gridSize};
                const SharedPtr<TerrainRenderTexture> source =
                    CellHeightmap(*project.world, project.terrainGuid, key);
                const SharedPtr<TerrainRenderTexture> copy =
                    CellHeightmap(*tryout.world, project.terrainGuid, key);
                REQUIRE(source && copy);
                CHECK(!(copy == source) && !(copy == previous));
                CHECK(!shared || copy == shared);
                shared = copy;
                const Span<const uint8> expected = source->MipChain();
                const Span<const uint8> actual = copy->MipChain();
                REQUIRE(expected.Size() == actual.Size());
                CHECK(memcmp(expected.Data(), actual.Data(), expected.Size()) == 0);
            }

            for (const double (&point)[2] : CellPoints[region]) {
                const LevelGround editor = LevelGroundAt(*project.world, project.terrainGuid,
                                                         point[0], CellShape.centerY + point[1]);
                const LevelGround copied = LevelGroundAt(*tryout.world, project.terrainGuid,
                                                         point[0], CellShape.centerY + point[1]);
                REQUIRE(editor.height.HasValue() && copied.height.HasValue());
                CHECK(*copied.height == *editor.height && copied.hit);
            }

            previous = shared;
            if (round == 0) {
                REQUIRE(tryout.world->DestroyLevel(level) && tryout.world->Settle());
                CHECK(!CellHeightmap(*tryout.world, project.terrainGuid, IntVec2{left, 0}));
            }
        }
    }

    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_level_cell_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
