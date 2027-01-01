#include "CookedStreamingLevelTestSupport.h"
#include "LevelHlodCookTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <string.h>

// 구운 HLOD를 레벨의 쿠킹이 셀로 옮기는 것의 시험이다(Docs/Design/Hlod 5장): HLOD 셀은 보통 셀 뒤에
// 붙고 주 본문과 보통 셀은 한 byte도 바뀌지 않으며, 서버와 클라이언트의 콘텐츠 해시가 같고, 대신할
// 셀이 없어진 Actor는 경고와 함께 빠지고, 굽기 결과와 HLOD 레벨이 어긋나면 CorruptData다.
namespace rocks::level_hlod_cook_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_hlod_test;
using world_fixture::CookedPayloadComponent;

namespace {

constexpr Guid StrayEntity{0x0e7e0000bb110000ull, 0x51};
constexpr Guid OtherLevelEntity{0x0e7e0000bb110000ull, 0x52};
constexpr Guid PlacedInstance{0x0e7e0000bb110000ull, 0x53};

// 0번과 5번 칸에 Actor가 하나씩 있는 Main이다.
struct TwoCells {
    explicit TwoCells(DescriptorScene& scene) noexcept
        : near(PointActor<SaveActor>(scene, Vec3d(100.0, 100.0, 0.0))),
          far(PointActor<SaveActor>(scene, Vec3d(5100.0, 100.0, 0.0))) {
        REQUIRE((!near.IsNull() && !far.IsNull()));
    }

    ObjectHandle near;
    ObjectHandle far;
};

// 쿠킹한 레벨의 본문 하나(cell이 null이면 주 본문)의 byte다.
bool BodyBytes(CookedStreamingLevel& level, const StreamingCellRecord* cell,
               Array<uint8>& out) noexcept {
    return CookedBulkBytes(
        level.env, *level.registry, level.loaded, level.cook.sink.Bytes(),
        level.cook.sidecar.Bytes(), cell != nullptr ? cell->body : level.asset->body,
        cell != nullptr ? cell->bodyCodec : level.asset->bodyCodec,
        cell != nullptr ? cell->bodyRawBytes : level.asset->bodyRawBytes, out, level.inPackage);
}

bool SameBody(CookedStreamingLevel& left, const StreamingCellRecord* leftCell,
              CookedStreamingLevel& right, const StreamingCellRecord* rightCell) noexcept {
    Array<uint8> first(left.env.allocator);
    Array<uint8> second(right.env.allocator);
    return BodyBytes(left, leftCell, first) && BodyBytes(right, rightCell, second) &&
           !first.IsEmpty() && first.Size() == second.Size() &&
           memcmp(first.Data(), second.Data(), first.Size()) == 0;
}

// 두 레벨의 주 본문과 앞 count개 셀이 같은지다.
bool SameOrdinaryCells(CookedStreamingLevel& left, CookedStreamingLevel& right,
                       usize count) noexcept {
    if (left.cells.Size() < count || right.cells.Size() < count ||
        !SameBody(left, nullptr, right, nullptr)) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        const StreamingCellRecord& a = left.cells[index];
        const StreamingCellRecord& b = right.cells[index];
        if (a.hlod || b.hlod || a.grid != b.grid || a.x != b.x || a.y != b.y ||
            !SameBody(left, &a, right, &b)) {
            return false;
        }
    }

    return true;
}

usize HlodCellCount(const CookedStreamingLevel& level) noexcept {
    usize count = 0;
    for (const StreamingCellRecord& cell : level.cells) {
        count += cell.hlod ? 1 : 0;
    }

    return count;
}

// 그리는 프로파일의 쿠킹이 이 오류로 끝나는지다.
bool CookFails(HlodCookScene& baked, ErrorCode error, AssetDiagnosticCode code) noexcept {
    if (!baked.SaveAll()) {
        return false;
    }

    CellCook cooked(baked.scene.env.allocator);
    auto result = CookMain(baked.scene, cooked, ClientOptions());
    return !result && result.Error() == error && cooked.failure.code == code;
}

} // namespace

// 대신은 소스 상자로 HLOD 격자의 셀에 들고, 그 셀은 보통 셀 뒤에 온다.
TEST(LevelHlodCook_AddsCellsAfterOrdinaryCells) {
    HlodCookScene baked("level-hlod-cook-cells");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    const TwoCells actors(scene);
    REQUIRE(!baked.Bake(0).IsNull() && !baked.Bake(5).IsNull());
    REQUIRE(baked.FinishBake() && baked.SaveAll());

    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, ClientOptions()));
    CHECK(cooked.warnings.IsEmpty());
    CookedStreamingLevel level(scene, cooked, 60);
    REQUIRE(level.asset != nullptr);
    const LevelAsset& asset = *level.asset;
    CHECK(asset.hlodData.IsNull());
    REQUIRE(level.cells.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(level.cells[index].hlod == (index >= 2));
    }

    REQUIRE(asset.hlodStreamingGrids.Size() == 1);
    CHECK(asset.hlodStreamingGrids[0].cellSize == HlodCellSize &&
          asset.hlodStreamingGrids[0].loadingRange == HlodLoadingRange);

    // HLOD 칸은 두 배 크기라 0번과 5번 칸의 대신은 0번과 2번 HLOD 칸에 든다.
    const int64 sources[] = {0, 5};
    const int64 cells[] = {0, 2};
    for (usize index = 0; index < 2; ++index) {
        const StreamingCellRecord* cell = level.Cell(1, true, cells[index], 0, 0);
        REQUIRE(cell != nullptr);
        CHECK(cell->hlod && cell->clientOnlyVisible && !cell->blockOnSlowStreaming &&
              cell->baseNavigation && cell->navigationData.IsEmpty());
        // 저장한 소스 번호가 그 대신의 보통 셀을 가리킨다.
        REQUIRE(cell->hlodSources.Size() == 1 && cell->hlodSources[0].sourceCell < 2);
        CHECK(cell->hlodSources[0].actor ==
              HlodCookScene::Entity(baked.SourceCell(sources[index])));
        CHECK(level.cells[cell->hlodSources[0].sourceCell].x == sources[index]);
        CellBody body(scene.env.allocator);
        REQUIRE(level.Body(*cell, body));
        // HLOD 레벨의 WorldSettings는 따라오지 않는다.
        CHECK(body.actors.Size() == 1 && !body.settings);
        CHECK(body.HasActor(HlodCookScene::Entity(baked.SourceCell(sources[index]))));
    }

    CHECK(level.BodiesWith(scene.world->GetEntityId(actors.near)) == 1);
    CHECK(level.BodiesWith(scene.world->GetEntityId(actors.far)) == 1);
}

// HLOD는 주 본문과 보통 셀을 바꾸지 않고 서버에는 없다. 셋의 콘텐츠 해시가 같아야 접속된다(5.6절).
TEST(LevelHlodCook_KeepsOrdinaryCellsAndContentHash) {
    HlodCookScene baked("level-hlod-cook-same");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    const TwoCells actors(scene);
    REQUIRE(!baked.Bake(0).IsNull() && !baked.Bake(5).IsNull());
    REQUIRE(baked.FinishBake() && baked.SaveAll());
    CellCook client(scene.env.allocator);
    REQUIRE(CookMain(scene, client, ClientOptions()));
    CellCook server(scene.env.allocator);
    REQUIRE(CookMain(scene, server, {}));
    CellCook again(scene.env.allocator);
    REQUIRE(CookMain(scene, again, ClientOptions()));
    CHECK(client.sink.Bytes().Size() == again.sink.Bytes().Size() &&
          memcmp(client.sink.Bytes().Data(), again.sink.Bytes().Data(),
                 client.sink.Bytes().Size()) == 0);

    REQUIRE(baked.PointMainAt(AssetId{}) && scene.Save());
    CellCook plain(scene.env.allocator);
    REQUIRE(CookMain(scene, plain, ClientOptions()));
    CHECK(client.contentHash == server.contentHash && client.contentHash == plain.contentHash);

    CookedStreamingLevel clientLevel(scene, client, 61);
    CookedStreamingLevel serverLevel(scene, server, 62);
    CookedStreamingLevel plainLevel(scene, plain, 63);
    REQUIRE(clientLevel.asset != nullptr && serverLevel.asset != nullptr &&
            plainLevel.asset != nullptr);
    CHECK(HlodCellCount(clientLevel) == 2);
    CHECK(serverLevel.cells.Size() == 2 && serverLevel.asset->hlodStreamingGrids.IsEmpty());
    CHECK(plainLevel.cells.Size() == 2 && plainLevel.asset->hlodStreamingGrids.IsEmpty());
    CHECK(SameOrdinaryCells(clientLevel, serverLevel, 2));
    CHECK(SameOrdinaryCells(clientLevel, plainLevel, 2));
}

// 대신하던 셀이 없어진 Actor는 숨길 때가 없어 뺀다. 남은 셀이 없는 격자는 적지 않는다.
TEST(LevelHlodCook_LeavesOutActorsWithoutTheirCell) {
    HlodCookScene baked("level-hlod-cook-dropped");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    const TwoCells actors(scene);
    REQUIRE(!baked.Bake(0).IsNull() && !baked.Bake(5).IsNull() && baked.FinishBake());
    REQUIRE(scene.world->DestroyActor(actors.far) && scene.world->Settle() && baked.SaveAll());
    CellCook one(scene.env.allocator);
    REQUIRE(CookMain(scene, one, ClientOptions()));
    CHECK(one.warnings.Size() == 1 && one.Warnings(AssetDiagnosticCode::HlodOutOfDate) == 1);
    CookedStreamingLevel level(scene, one, 64);
    REQUIRE(level.asset != nullptr);
    CHECK(level.cells.Size() == 2 && HlodCellCount(level) == 1);
    CHECK(level.BodiesWith(HlodCookScene::Entity(baked.SourceCell(0))) == 1);
    CHECK(level.BodiesWith(HlodCookScene::Entity(baked.SourceCell(5))) == 0);

    REQUIRE(scene.world->DestroyActor(actors.near) && scene.world->Settle() && baked.SaveAll());
    CellCook none(scene.env.allocator);
    REQUIRE(CookMain(scene, none, ClientOptions()));
    CHECK(none.warnings.Size() == 1 && none.Warnings(AssetDiagnosticCode::HlodOutOfDate) == 1);
    CookedStreamingLevel empty(scene, none, 65);
    REQUIRE(empty.asset != nullptr);
    CHECK(empty.cells.IsEmpty() && empty.asset->hlodStreamingGrids.IsEmpty());
}

// 구운 뒤에 바뀐 레벨은 결과를 그대로 쓰고 레벨마다 경고 하나를 낸다. failOnStaleHlod면 실패한다.
TEST(LevelHlodCook_WarnsAboutStaleBakes) {
    HlodCookScene baked("level-hlod-cook-stale");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    const TwoCells actors(scene);
    REQUIRE(!baked.Bake(0).IsNull() && !baked.Bake(5).IsNull());
    LevelCookProcessor strict(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    CookSettings settings(scene.env.allocator);
    settings.failOnStaleHlod = true;
    table.SetSettings(&settings);
    REQUIRE(RegisterLevelCookProcessor(&strict, table));
    const auto isStale = [&](bool expected) noexcept {
        if (!baked.SaveAll()) {
            return false;
        }

        CellCook cooked(scene.env.allocator);
        const uint32 count = expected ? 1 : 0;
        if (!CookMain(scene, cooked, ClientOptions()) || cooked.warnings.Size() != count ||
            cooked.Warnings(AssetDiagnosticCode::HlodOutOfDate) != count) {
            return false;
        }

        CellCookOptions failing = ClientOptions();
        failing.processor = &strict;
        CellCook refused(scene.env.allocator);
        auto result = CookMain(scene, refused, failing);
        // 서버는 HLOD를 보지 않으므로 이 설정과 무관하다.
        CellCookOptions server;
        server.processor = &strict;
        CellCook plain(scene.env.allocator);
        return result.IsOk() != expected &&
               (!expected || (result.Error() == ErrorCode::InvalidArgument &&
                              refused.failure.code == AssetDiagnosticCode::HlodOutOfDate)) &&
               CookMain(scene, plain, server).IsOk();
    };
    REQUIRE(baked.FinishBake());
    CHECK(isStale(false));

    // 대신이 있는 칸에 Actor가 하나 늘었다.
    const ObjectHandle neighbor = PointActor<SaveActor>(scene, Vec3d(200.0, 100.0, 0.0));
    REQUIRE(!neighbor.IsNull());
    CHECK(isStale(true));
    REQUIRE(baked.FinishBake());
    CHECK(isStale(false));

    // 굽기가 보지 못한 칸이 생겼다.
    REQUIRE(!PointActor<SaveActor>(scene, Vec3d(9100.0, 100.0, 0.0)).IsNull());
    CHECK(isStale(true));
    REQUIRE(baked.FinishBake());
    CHECK(isStale(false));

    // 소스 격자의 범위만 바뀌어도 대신이 나타나는 거리가 어긋난다.
    REQUIRE(scene.Settings([](WorldStreamingSettings& streaming) noexcept {
        streaming.mainGrid.loadingRange += CellSize;
    }));
    CHECK(isStale(true));
}

// 낡음은 쿠킹할 때만 보므로 설정을 켜면 구운 레벨의 키가 바뀌어야 한다. 굽지 않은 레벨은 그대로다.
TEST(LevelHlodCook_StaleSettingIsInTheKey) {
    HlodCookScene baked("level-hlod-cook-setting");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    REQUIRE(baked.SaveAll());
    const auto key = [&](bool fail) noexcept {
        LevelCookProcessor processor(scene.env.allocator);
        processor.SetFailOnStaleHlod(fail);
        auto entry = scene.project.index.FindById(FixedId(MainId));
        NuggetKeyWriter writer;
        if (entry) {
            processor.WriteSettingsKey(writer, *entry.Value());
        }

        auto made = writer.Finish();
        CHECK((entry && made));
        return made ? made.Value() : ContentHash{};
    };
    CHECK(!(key(true) == key(false)));
    REQUIRE(baked.PointMainAt(AssetId{}) && scene.Save());
    CHECK(key(true) == key(false));
}

// 쓸 수 없는 굽기 결과는 경고이고 레벨은 HLOD 없이 쿠킹된다. 없는 파일을 가리키면 실패다.
TEST(LevelHlodCook_UnusableData) {
    HlodCookScene baked("level-hlod-cook-unusable");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    const TwoCells actors(scene);
    REQUIRE(!baked.Bake(0).IsNull() && baked.FinishBake() && baked.SaveAll());
    const auto cooksWithout = [&](const CellCookOptions& options, AssetDiagnosticCode code,
                                  uint64 serial) noexcept {
        CellCook cooked(scene.env.allocator);
        if (!CookMain(scene, cooked, options)) {
            return false;
        }

        CookedStreamingLevel level(scene, cooked, serial);
        return cooked.warnings.Size() == 1 && cooked.Warnings(code) == 1 &&
               level.asset != nullptr && level.cells.Size() == 2 && HlodCellCount(level) == 0;
    };

    for (const AssetId asset : {HlodCookScene::DataId(), FixedId(HlodLevelId)}) {
        CellCookOptions excluding = ClientOptions();
        excluding.excluded = Span<const AssetId>(&asset, 1);
        CHECK(cooksWithout(excluding, AssetDiagnosticCode::NeverCookReferenced, 66));
    }

    // 다른 레벨의 자료는 파일이 있는지도 보지 않는다.
    REQUIRE(baked.PointMainAt(LevelHlodDataId(FixedId(HlodLevelId))) && scene.Save());
    CHECK(cooksWithout(ClientOptions(), AssetDiagnosticCode::HlodOutOfDate, 67));

    // 확정하지 않은 자료는 굽지 않은 것과 같다.
    LevelHlodData* data = baked.Data();
    REQUIRE(data != nullptr && data->hlodLevel.TryAssign(AssetId{}, ""));
    data->publishId = Guid{};
    data->grids.Clear();
    data->cells.Clear();
    data->actors.Clear();
    REQUIRE(baked.PointMainAt(HlodCookScene::DataId()) && baked.SaveAll());
    CellCook unpublished(scene.env.allocator);
    REQUIRE(CookMain(scene, unpublished, ClientOptions()));
    CHECK(unpublished.warnings.IsEmpty());
}

TEST(LevelHlodCook_MissingData) {
    DescriptorScene scene("level-hlod-cook-missing");
    REQUIRE(scene.ready && EnableStreaming(scene));
    LevelAsset* main = EditAsset(scene);
    REQUIRE(main != nullptr && main->hlodData.TryAssign(LevelHlodDataId(FixedId(MainId)), ""));
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    auto result = CookMain(scene, cooked, ClientOptions());
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::NotFound &&
          cooked.failure.code == AssetDiagnosticCode::MissingDependency);
    // 서버는 자료를 보지 않는다.
    CellCook server(scene.env.allocator);
    CHECK(CookMain(scene, server, {}));
}

// HLOD 레벨의 Actor와 기록은 하나씩 맞아야 하고 다른 것이 섞이면 안 된다(5.1절 5).
TEST(LevelHlodCook_RefusesMismatchedLevels) {
    {
        HlodCookScene baked("level-hlod-cook-stray");
        REQUIRE(baked.ready);
        const TwoCells actors(baked.scene);
        REQUIRE(!baked.Bake(0).IsNull() && !baked.AddActor(StrayEntity).IsNull());
        CHECK(CookFails(baked, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
    }

    {
        HlodCookScene baked("level-hlod-cook-lost");
        REQUIRE(baked.ready);
        const TwoCells actors(baked.scene);
        REQUIRE(!baked.Bake(0).IsNull() && baked.AddRecord(5));
        CHECK(CookFails(baked, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
    }

    {
        HlodCookScene baked("level-hlod-cook-placement");
        REQUIRE(baked.ready);
        const TwoCells actors(baked.scene);
        REQUIRE(!baked.Bake(0).IsNull());
        InstancedStruct<> element;
        REQUIRE(element.Emplace<SavePlacement>(baked.scene.env.types, baked.scene.env.allocator));
        element.Get<SavePlacement>()->instance = PlacedInstance;
        Array<InstancedStruct<>> placements(baked.scene.env.allocator);
        REQUIRE(placements.TryPushBack(Move(element)));
        REQUIRE(baked.scene.world->SetLevelPlacements(baked.hlod.level, Move(placements)));
        CHECK(CookFails(baked, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
    }

    {
        // 표가 규칙에 어긋난다.
        HlodCookScene baked("level-hlod-cook-table");
        REQUIRE(baked.ready);
        const TwoCells actors(baked.scene);
        REQUIRE(!baked.Bake(0).IsNull());
        baked.Data()->cells.Clear();
        CHECK(CookFails(baked, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
    }
}

// 다른 레벨의 entity를 가리키는 행은 콘텐츠 해시에 들어가 서버와 갈리므로 거절한다(5.1절 8).
TEST(LevelHlodCook_RefusesReferencesToOtherLevels) {
    HlodCookScene baked("level-hlod-cook-cross");
    REQUIRE(baked.ready);
    const TwoCells actors(baked.scene);
    const ObjectHandle actor = baked.Bake(0);
    REQUIRE(!actor.IsNull());
    REQUIRE(baked.scene.world->With<SaveActor>(
        actor, [](SaveActor& value) noexcept { value.target.entity = OtherLevelEntity; }));
    CHECK(CookFails(baked, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
}

// 서버에는 HLOD 셀이 없으므로 복제하는 Actor는 거절한다(7.5절).
TEST(LevelHlodCook_RefusesReplicatedActors) {
    HlodCookScene baked("level-hlod-cook-replicated");
    REQUIRE(baked.ready);
    const TwoCells actors(baked.scene);
    const ObjectHandle actor = baked.Bake(0);
    REQUIRE(!actor.IsNull());
    bool set = false;
    REQUIRE(baked.scene.world->With<SaveActor>(
        actor, [&](SaveActor& value) noexcept { set = value.SetReplicated(true).IsOk(); }));
    REQUIRE(set);
    CHECK(CookFails(baked, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
}

// 리플렉션 밖 데이터 행은 HLOD 셀을 따라가고 뺀 Actor의 행은 남지 않는다.
TEST(LevelHlodCook_MovesComponentRows) {
    HlodCookScene baked("level-hlod-cook-rows");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    const TwoCells actors(scene);
    const ObjectHandle kept = baked.Bake(0);
    const ObjectHandle dropped = baked.Bake(5);
    REQUIRE(!kept.IsNull() && !dropped.IsNull());
    REQUIRE(AddPayload(scene, kept, CellPayload) && AddPayload(scene, dropped, CellPayload) &&
            AddPayload(scene, actors.near, CellPayload));
    REQUIRE(scene.world->DestroyActor(actors.far) && scene.world->Settle() && baked.SaveAll());

    const CellPayloadCooker cooker;
    LevelCookProcessor processor(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    CellCookOptions options = ClientOptions();
    options.processor = &processor;
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, options));
    CookedStreamingLevel level(scene, cooked, 68);
    REQUIRE(level.asset != nullptr);
    CHECK(level.asset->componentData.IsEmpty());
    usize ordinaryRows = 0;
    usize hlodRows = 0;
    for (const StreamingCellRecord& cell : level.cells) {
        for (const LevelComponentData& row : cell.componentData) {
            CHECK(level.RowBytesAre(row, CellPayload));
            CHECK(row.entity == scene.world->GetEntityId(cell.hlod ? kept : actors.near));
            ++(cell.hlod ? hlodRows : ordinaryRows);
        }
    }

    CHECK(ordinaryRows == 1 && hlodRows == 1);
}

// 다시 구우면 레벨이 다시 쿠킹되고, 가리키지 않는 레벨의 키는 굽기와 무관하다(5.5절).
TEST(LevelHlodCook_KeyFollowsTheBake) {
    HlodCookScene baked("level-hlod-cook-key");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    const TwoCells actors(scene);
    const ObjectHandle actor = baked.Bake(0);
    REQUIRE(!actor.IsNull() && baked.SaveAll());
    LevelCookProcessor processor(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    const auto derive = [&]() noexcept {
        auto entry = scene.project.index.FindById(FixedId(MainId));
        NuggetKeyWriter writer;
        const bool wrote =
            entry && processor.WriteDerivedKey(writer, *entry.Value(), scene.project.index);
        auto key = writer.Finish();
        CHECK((wrote && key));
        return wrote && key ? key.Value() : ContentHash{};
    };

    const ContentHash first = derive();
    CHECK(derive() == first);
    LevelHlodData* data = baked.Data();
    REQUIRE(data != nullptr);
    data->publishId = Guid{0x5055424cull, 2};
    REQUIRE(baked.SaveData());
    const ContentHash published = derive();
    CHECK(!(published == first));

    REQUIRE(
        scene.world->With<SaveActor>(actor, [](SaveActor& value) noexcept { value.score += 1; }));
    REQUIRE(SaveInner(scene, baked.hlod));
    CHECK(!(derive() == published));

    REQUIRE(baked.PointMainAt(AssetId{}) && scene.Save());
    const ContentHash plain = derive();
    data = baked.Data();
    REQUIRE(data != nullptr);
    data->publishId = Guid{0x5055424cull, 3};
    REQUIRE(baked.SaveData());
    CHECK(derive() == plain);
}

// 자료는 HLOD 레벨만 거쳐 가게 하고, 규칙만으로 뿌리가 되지 않고, 직접 쿠킹하면 거절한다(5.5절).
TEST(LevelHlodCook_DataProcessor) {
    HlodCookScene baked("level-hlod-cook-data");
    REQUIRE(baked.ready);
    DescriptorScene& scene = baked.scene;
    REQUIRE(!baked.Bake(0).IsNull() && baked.SaveAll());
    auto entry = scene.project.index.FindById(HlodCookScene::DataId());
    REQUIRE(entry);
    const LevelHlodDataCookProcessor processor;
    const TargetProfile profile(scene.env.allocator);
    const auto rule = [&](AssetId asset) noexcept {
        return processor.ClassifyCookDependency(
            *entry.Value(), profile, PackageDependencyEntry{asset, PackageDependencyKind::Soft});
    };
    CHECK(rule(FixedId(HlodLevelId)) == CookDependencyRule::Through);
    CHECK(rule(HlodLayerId) == CookDependencyRule::Skip);
    CHECK(!processor.CanBeRuleRoot());

    AssetDiagnostic failure;
    CookContext context;
    context.allocator = &scene.env.allocator;
    context.entry = entry.Value();
    context.failure = &failure;
    CHECK(processor.Cook(context).Error() == ErrorCode::InvalidArgument);

    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    CHECK(RegisterLevelHlodDataCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::level_hlod_cook_tests_file
