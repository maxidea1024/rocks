#include "CookedLevelTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelNavigationTestSupport.h"
#include "LevelStreamingTestSupport.h"
#include "RecordingNavigation.h"

#include <AssetCooker/CookConfig.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavSettingsFingerprint.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Actor.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <string.h>

// 스트리밍 레벨의 navigation 데이터 쿠킹 시험이다(Docs/Design/Navigation 8.4·8.10절 NV9b): tile이
// 셀 하나에 한 번씩 들고, 주 데이터는 좌표만 적고, Actor 없는 셀이 생기고, 다시 쿠킹하면 같은
// byte이며, 나누지 않는 레벨과 tile이 없는 데이터는 그대로 싣고, 읽을 수 없는 데이터는 Warning
// 뒤에 빠진다.
namespace rocks::level_navigation_cook_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_navigation_test;
using namespace level_streaming_test;
using cooked_level_test::CookedBulkBytes;

namespace {

constexpr uint8 Junk[] = {1, 2, 3, 4, 5, 6, 7, 8};
constexpr int64 FarCellX = 5;

// 쿠킹한 navigation byte를 풀어 읽는다.
bool ReadNavigation(CookedStreamingLevel& level, const BulkDataRef& data, WorldBodyCodec codec,
                    uint64 rawBytes, Array<uint8>& out) noexcept {
    return CookedBulkBytes(level.env, *level.registry, level.loaded, level.cook.sink.Bytes(),
                           level.cook.sidecar.Bytes(), data, codec, rawBytes, out, level.inPackage);
}

bool ReadMain(CookedStreamingLevel& level, Array<uint8>& out) noexcept {
    return ReadNavigation(level, level.asset->navigationData, level.asset->navigationCodec,
                          level.asset->navigationRawBytes, out);
}

// 데이터를 내보내는 navigation을 꽂고 저장한다. Actor는 첫 칸과 먼 칸에 하나씩이다.
bool SaveWith(DescriptorScene& scene, RecordingNavigation& navigation, Span<const uint8> bytes,
              bool streaming) noexcept {
    if (streaming && (!EnableStreaming(scene) || !UseSmallChunks(scene))) {
        return false;
    }

    return !PointActor<Actor>(scene, Vec3d(100.0, 100.0, 0.0)).IsNull() &&
           !PointActor<Actor>(scene, Vec3d(5100.0, 100.0, 0.0)).IsNull() &&
           ExportBytes(navigation, bytes) && scene.world->SetNavigationSystem(&navigation).IsOk() &&
           scene.Save().IsOk();
}

} // namespace

TEST(LevelNavigationCook_SplitsTilesIntoCells) {
    const Array<uint8> whole = StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    const Array<uint8> expectedMain = ExpectedMain(whole.View());
    REQUIRE(!expectedMain.IsEmpty());
    RecordingNavigation navigation;
    DescriptorScene scene("level-navigation-cook");
    REQUIRE(scene.ready);
    REQUIRE(SaveWith(scene, navigation, whole.View(), true));

    CellCookOptions options[3];
    options[1].codec = CookBulkCodec::Zstd;
    options[2].sidecar = false;
    uint64 serial = 10;
    for (const CellCookOptions& option : options) {
        CellCook first(scene.env.allocator);
        CellCook second(scene.env.allocator);
        REQUIRE(CookMain(scene, first, option));
        REQUIRE(CookMain(scene, second, option));
        CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));
        CHECK(SameBytes(first.sidecar.Bytes(), second.sidecar.Bytes()));

        CookedStreamingLevel level(scene, first, serial++);
        REQUIRE(level.asset != nullptr);
        // 묶음 셋 가운데 하나는 Actor의 셀에 합쳐지고, 먼 Actor의 셀에는 tile이 없다.
        REQUIRE(level.cells.Size() == StripChunks + 1);
        const WorldBodyCodec codec =
            option.codec == CookBulkCodec::Zstd ? WorldBodyCodec::Zstd : WorldBodyCodec::None;
        Array<uint8> bytes(scene.env.allocator);
        REQUIRE(ReadMain(level, bytes));
        CHECK(level.inPackage == !option.sidecar);
        CHECK(level.asset->navigationCodec == codec);
        CHECK(SameNavigation(bytes.View(), expectedMain.View()));
        for (int64 x = 0; x < static_cast<int64>(StripChunks); ++x) {
            const StreamingCellRecord* cell = level.Cell(0, true, x, 0, 0);
            REQUIRE(cell != nullptr);
            CHECK(cell->navigationCodec == codec);
            REQUIRE(ReadNavigation(level, cell->navigationData, cell->navigationCodec,
                                   cell->navigationRawBytes, bytes));
            CHECK(level.inPackage == !option.sidecar);
            const Array<uint8> expected = ExpectedCell(whole.View(), x);
            CHECK(!expected.IsEmpty());
            CHECK(SameNavigation(bytes.View(), expected.View()));
            // Actor가 없는 셀도 읽을 수 있는 본문을 갖는다.
            CellBody body(scene.env.allocator);
            REQUIRE(level.Body(*cell, body));
            CHECK(body.actors.Size() == (x == 0 ? 1u : 0u));
            CHECK(cell->actorCount == (x == 0 ? 1u : 0u));
        }

        const StreamingCellRecord* distant = level.Cell(0, true, FarCellX, 0, 0);
        REQUIRE(distant != nullptr);
        CHECK(distant->navigationData.IsEmpty());
        CHECK(distant->navigationRawBytes == 0);
        CHECK(distant->actorCount == 1);
    }
}

// 묶음 칸을 키우면 셀이 바뀐다. 기본값이면 모든 tile이 한 셀에 든다.
TEST(LevelNavigationCook_ChunkSizeDecidesTheCells) {
    const Array<uint8> whole = StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    RecordingNavigation navigation;
    DescriptorScene scene("level-navigation-cook-chunk");
    REQUIRE(scene.ready);
    REQUIRE(SaveWith(scene, navigation, whole.View(), true));
    REQUIRE(scene.Settings([](WorldStreamingSettings& value) noexcept {
        value.navigationChunkSize = DefaultStreamingNavigationChunkSize;
    }));
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 20);
    REQUIRE(level.asset != nullptr);
    usize withTiles = 0;
    Array<uint8> bytes(scene.env.allocator);
    for (const StreamingCellRecord& cell : level.cells) {
        if (cell.navigationData.IsEmpty()) {
            continue;
        }

        ++withTiles;
        REQUIRE(ReadNavigation(level, cell.navigationData, cell.navigationCodec,
                               cell.navigationRawBytes, bytes));
        Result<NavLevelData> opened = NavLevelData::Open(bytes.View());
        REQUIRE(opened);
        CHECK(opened.Value().Kind() == NavLevelDataKind::Cell);
        CHECK(opened.Value().Agents()[0].tiles.Size() == StripChunks);
    }

    CHECK(withTiles == 1);
}

// 스트리밍하지 않는 레벨과 tile이 하나도 없는 데이터는 나누지 않는다.
TEST(LevelNavigationCook_KeepsUndividedData) {
    const Array<uint8> whole = StripNavigation(0.0);
    const Array<uint8> empty = EmptyNavigation();
    REQUIRE(!whole.IsEmpty());
    REQUIRE(!empty.IsEmpty());
    uint64 serial = 30;
    for (const bool streaming : {false, true}) {
        const Array<uint8>& source = streaming ? empty : whole;
        RecordingNavigation navigation;
        DescriptorScene scene(streaming ? "level-navigation-cook-empty"
                                        : "level-navigation-cook-whole");
        REQUIRE(scene.ready);
        REQUIRE(SaveWith(scene, navigation, source.View(), streaming));
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        CookedStreamingLevel level(scene, cooked, serial++);
        REQUIRE(level.asset != nullptr);
        CHECK(level.cells.Size() == (streaming ? 2u : 0u));
        Array<uint8> bytes(scene.env.allocator);
        REQUIRE(ReadMain(level, bytes));
        CHECK(SameNavigation(bytes.View(), source.View()));
        for (const StreamingCellRecord& cell : level.cells) {
            CHECK(cell.navigationData.IsEmpty());
        }
    }
}

// 데이터가 없거나 열 수 없어도 레벨은 쿠킹된다. 열 수 없으면 알리고 싣지 않는다.
TEST(LevelNavigationCook_LevelsWithoutUsableData) {
    uint64 serial = 40;
    for (const bool junk : {false, true}) {
        RecordingNavigation navigation;
        DescriptorLogs logs("navigation data cannot be split into streaming cells");
        REQUIRE(logs.started);
        DescriptorScene scene(junk ? "level-navigation-cook-junk" : "level-navigation-cook-none");
        REQUIRE(scene.ready);
        REQUIRE(SaveWith(scene, navigation, junk ? Span<const uint8>(Junk) : Span<const uint8>(),
                         true));
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        logs.Pump();
        CHECK(logs.counter.warnings == (junk ? 1u : 0u));
        CookedStreamingLevel level(scene, cooked, serial++);
        REQUIRE(level.asset != nullptr);
        CHECK(level.asset->navigationData.IsEmpty());
        REQUIRE(level.cells.Size() == 2);
        for (const StreamingCellRecord& cell : level.cells) {
            CHECK(cell.navigationData.IsEmpty());
        }
    }
}

// 레벨보다 낡은 것으로 적힌 데이터는 그대로 싣고 알린다(Docs/Design/Navigation 15.6절).
TEST(LevelNavigationCook_WarnsOutdatedData) {
    uint64 serial = 45;
    for (const bool outdated : {false, true}) {
        RecordingNavigation navigation;
        navigation.status.pending = outdated;
        DescriptorLogs logs("was saved with navigation data that does not match it");
        REQUIRE(logs.started);
        DescriptorScene scene(outdated ? "level-navigation-cook-old" : "level-navigation-cook-new");
        REQUIRE(scene.ready);
        const Array<uint8> whole = StripNavigation(0.0);
        REQUIRE(!whole.IsEmpty());
        REQUIRE(SaveWith(scene, navigation, whole.View(), false));
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        logs.Pump();
        CHECK(logs.counter.warnings == (outdated ? 1u : 0u));
        CookedStreamingLevel level(scene, cooked, serial++);
        REQUIRE(level.asset != nullptr);
        CHECK(!level.asset->navigationData.IsEmpty());
    }
}

// 맵이 쓰는 agent의 navmesh가 저장한 데이터에 없으면 알린다. 맵이 끈 agent는 알리지 않는다
// (Docs/Design/Navigation 12.8절).
TEST(LevelNavigationCook_WarnsAgentsTheMapMisses) {
    const Array<uint8> whole = StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    const struct {
        const char* name;
        bool enabled;
        const char* agent;
        uint32 warnings;
    } cases[] = {{"level-navigation-cook-agents-all", true, nullptr, 1},
                 {"level-navigation-cook-agents-used", true, "Runner", 1},
                 {"level-navigation-cook-agents-unused", true, "Walker", 0},
                 {"level-navigation-cook-agents-off", false, nullptr, 0}};
    for (const auto& row : cases) {
        DescriptorLogs logs("has no data for agent 'Runner' that the map uses");
        REQUIRE(logs.started);
        RecordingNavigation navigation;
        DescriptorScene scene(row.name);
        REQUIRE(scene.ready);
        REQUIRE(scene.world->With<WorldSettings>(
            scene.world->LevelWorldSettings(scene.level), [&](WorldSettings& value) noexcept {
                value.navigation.enabled = row.enabled;
                if (row.agent != nullptr) {
                    auto name = scene.env.names.TryIntern(StringView(row.agent, strlen(row.agent)));
                    CHECK(name && value.navigation.supportedAgents.TryPushBack(name.Value()));
                }
            }));
        REQUIRE(SaveWith(scene, navigation, whole.View(), false));

        // 프로젝트의 첫 agent는 데이터의 것이고 Runner는 데이터에 없다.
        Result<NavLevelData> opened = NavLevelData::Open(whole.View());
        REQUIRE(opened);
        Array<NavAgentFingerprint> expected(scene.env.allocator);
        NavAgentFingerprint stored(scene.env.allocator);
        stored.fingerprint = opened.Value().Agents()[0].fingerprint;
        REQUIRE(expected.TryPushBack(Move(stored)));
        NavAgentFingerprint runner(scene.env.allocator);
        REQUIRE(runner.name.TryAssign("Runner"));
        REQUIRE(expected.TryPushBack(Move(runner)));
        LevelCookProcessor processor(scene.env.allocator);
        processor.SetNavigationFingerprints(Move(expected));
        CellCookOptions options;
        options.processor = &processor;
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, options));
        logs.Pump();
        CHECK(logs.counter.warnings == row.warnings);
    }
}

// tile 표면이 없는 데이터는 실행 중 modifier를 따르는 게임에서만 알린다.
TEST(LevelNavigationCook_WarnsDataWithoutSurfaces) {
    const struct {
        const char* name;
        bool surfaces;
        bool follows;
        bool strictlyStatic;
        uint32 warnings;
    } cases[] = {{"level-navigation-cook-surfaces-none", false, true, false, 1},
                 {"level-navigation-cook-surfaces-kept", true, true, false, 0},
                 {"level-navigation-cook-surfaces-static", false, false, false, 0},
                 {"level-navigation-cook-surfaces-fixed-map", false, true, true, 0}};
    for (const auto& row : cases) {
        const Array<uint8> whole = StripNavigation(0.0, row.surfaces);
        REQUIRE(!whole.IsEmpty());
        DescriptorLogs logs("has no tile surfaces");
        REQUIRE(logs.started);
        RecordingNavigation navigation;
        DescriptorScene scene(row.name);
        REQUIRE(scene.ready);
        REQUIRE(scene.world->With<WorldSettings>(
            scene.world->LevelWorldSettings(scene.level), [&](WorldSettings& value) noexcept {
                value.navigation.strictlyStatic = row.strictlyStatic;
            }));
        REQUIRE(SaveWith(scene, navigation, whole.View(), false));
        LevelCookProcessor processor(scene.env.allocator);
        processor.SetNavigationFollowsModifiers(row.follows);
        CellCookOptions options;
        options.processor = &processor;
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, options));
        logs.Pump();
        CHECK(logs.counter.warnings == row.warnings);
    }
}

// 묶음은 주 격자에 든다. 전용 서버가 그 격자를 읽지 않으면 서버에 navmesh가 없으므로 알린다.
TEST(LevelNavigationCook_WarnsClientOnlyGrid) {
    const Array<uint8> whole = StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    for (const bool clientOnly : {false, true}) {
        RecordingNavigation navigation;
        DescriptorLogs logs("servers of this level have no navmesh");
        REQUIRE(logs.started);
        DescriptorScene scene(clientOnly ? "level-navigation-cook-client"
                                         : "level-navigation-cook-server");
        REQUIRE(scene.ready);
        REQUIRE(scene.Settings([&](WorldStreamingSettings& value) noexcept {
            value.mainGrid.clientOnlyVisible = clientOnly;
        }));
        REQUIRE(SaveWith(scene, navigation, whole.View(), true));
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        logs.Pump();
        CHECK(logs.counter.warnings == (clientOnly ? 1u : 0u));
    }
}

} // namespace rocks::level_navigation_cook_tests_file
