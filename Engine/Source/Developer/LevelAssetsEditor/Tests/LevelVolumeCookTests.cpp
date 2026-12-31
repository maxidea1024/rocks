#include "LevelEmbedTestSupport.h"
#include "LevelNavigationTestSupport.h"
#include "LevelVolumeTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>

// 스트리밍 레벨의 볼륨 라이트맵 쿠킹 시험이다(Docs/Design/Ignis 14.17.7절 IG13e1): 주 몫과 셀 몫을
// 합치면 나누기 전과 texel까지 같고, 셀이 없으면 부모가 보이고, 벽돌만 든 셀이 생기고, navigation
// 묶음과 섞이지 않고, 굽는 레벨 인스턴스의 벽돌도 셀에 가고, 색인이 손상되면 쿠킹이 멈춘다.
namespace rocks::level_volume_cook_tests_file {

using namespace level_embed_test;
using namespace level_volume_test;

namespace {

// 모든 칸이 고운 벽돌인 단계 1 벽돌이다. 셀 (0, 0)부터 (1, 1)까지 넷에 걸친다.
constexpr IntVec3 HiddenMiddle(0, 0, 0);
// 일부만 고운 단계 1 벽돌이다. 앞은 먼 Actor의 셀에, 뒤는 그 옆 셀에 걸친다.
constexpr IntVec3 FarMiddle(8, 0, 0);
// 고운 벽돌이 없는 단계 1 벽돌이다.
constexpr IntVec3 BareMiddle(20, 4, 8);
constexpr IntVec3 FarFine[] = {IntVec3(10, 0, 0), IntVec3(11, 1, 2), IntVec3(9, 3, 3)};
constexpr usize FineBricks = 64 + 3;
constexpr usize CoarseBricks = 2 + 3;
// 색인 하나와 하늘까지의 층 아홉이다.
constexpr usize VolumeBulks = 1 + PackedVolumeLayerCount;

void FillBase(VolumeSource& base) noexcept {
    base.Add(TopBrickCells, [](const IntVec3&) noexcept { return true; });
    base.Add(VolumeBrickSize, [](const IntVec3& cell) noexcept {
        return cell == HiddenMiddle || cell == FarMiddle || cell == BareMiddle;
    });
    base.Add(1, [](const IntVec3& cell) noexcept {
        bool isFine = InBlock(cell, HiddenMiddle, VolumeBrickSize);
        for (const IntVec3& fine : FarFine) {
            isFine = isFine || cell == fine;
        }

        return isFine;
    });
}

// 배치 없이 구운 레벨이다. 레벨을 다시 저장해도 고칠 행이 없다.
struct VolumeScene {
    explicit VolumeScene(const char* name, bool isStreaming = true) noexcept
        : scene(name), level(scene), base(scene.env.allocator) {
        FillBase(base);
        ready = scene.ready && level.Build(LitLevelOptions{isStreaming, false});
    }

    bool UseBase() noexcept {
        const VolumeSource* const sources[] = {&base};
        return SetVolumes(level, sources);
    }

    DescriptorScene scene;
    LitLevel level;
    VolumeSource base;
    bool ready = false;
};

usize FineCount(const CookedVolumes& cooked) noexcept {
    usize count = 0;
    for (const CookedVolume& volume : cooked.cells) {
        count += volume.entry.data.subLevelBrickPositions.Size();
    }

    return count;
}

Guid InstanceOf(DescriptorScene& scene, ObjectHandle actor) noexcept {
    return LevelInstanceSubsystem::DeriveLevelInstanceGuid(scene.world->GetEntityId(actor));
}

Transform MoveTo(double x) noexcept {
    Transform at;
    at.translation = Vec3d(x, 0.0, 0.0);
    return at;
}

// Actor 하나가 든 안쪽 레벨을 만들어 저장한다.
bool MakeInner(DescriptorScene& scene, InnerLevel& inner, uint64 id, const char* path) noexcept {
    inner = NewInner(scene, id, path);
    return !inner.level.IsNull() && !SpawnIn<Actor>(scene, inner.level).IsNull() &&
           SaveInner(scene, inner);
}

} // namespace

TEST(LevelVolumeCook_SplitsBricksIntoCells) {
    VolumeScene volume("level-volume-cook");
    REQUIRE((volume.ready && volume.UseBase()));
    DescriptorScene& scene = volume.scene;
    const VolumeSource* const sources[] = {&volume.base};
    CellCookOptions options[3];
    options[1].codec = CookBulkCodec::Zstd;
    options[2].sidecar = false;
    uint64 serial = 10;
    for (const CellCookOptions& option : options) {
        CellCook first(scene.env.allocator);
        CellCook second(scene.env.allocator);
        REQUIRE((CookMain(scene, first, option) && CookMain(scene, second, option)));
        CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));
        CHECK(SameBytes(first.sidecar.Bytes(), second.sidecar.Bytes()));

        CookedStreamingLevel level(scene, first, serial++);
        CookedVolumes cooked(scene.env.allocator);
        REQUIRE(cooked.Read(level));
        CHECK(level.inPackage == !option.sidecar);
        CheckWhole(cooked, sources);
        CHECK(FineCount(cooked) == FineBricks);
        REQUIRE(cooked.main.Size() == 1);
        const VolumeLightmapData& main = cooked.main[0].entry.data;
        CHECK((main.brickDataDimensions == VolumeBrickAtlasSize(CoarseBricks) * PaddedBrickSize));
        CHECK(main.subLevelBrickPositions.IsEmpty());
        CHECK(level.asset->lightingBulk.Size() == VolumeBulks + 1);

        // 셀 하나를 올리지 않으면 그 벽돌의 자리만 부모를 가리킨다.
        for (const StreamingCellRecord* missing : cooked.records) {
            CheckMerged(cooked, sources, [&](const StreamingCellRecord& record) noexcept {
                return &record != missing;
            });
        }

        // 셀 여섯 가운데 넷에는 벽돌만 있다. 그 셀도 읽을 수 있는 본문을 갖는다.
        REQUIRE(cooked.records.Size() == 6);
        usize brickOnly = 0;
        for (const StreamingCellRecord* record : cooked.records) {
            CellBody body(scene.env.allocator);
            REQUIRE(level.Body(*record, body));
            CHECK(body.actors.Size() == record->actorCount);
            brickOnly += record->actorCount == 0 ? 1 : 0;
        }

        CHECK(brickOnly == 4);
        // 벽돌과 함께 든 라이트맵 결과는 그대로다.
        LightingPart part(scene.env.allocator);
        const StreamingCellRecord* nearCell = level.Cell(0, true, 0, 0, 0);
        REQUIRE(nearCell != nullptr);
        REQUIRE(CookedVolumes::ReadPart(
            level, nearCell->lightingPart, nearCell->lightingCodec, nearCell->lightingRawBytes,
            Span<const BulkDataRef>(&nearCell->lightingVolume, 1), part));
        CHECK((part.instances.Size() == 3 && part.atlases.Size() == 1 && part.lights.IsEmpty()));
        // 벽돌이 없는 셀에는 볼륨이 없다.
        const StreamingCellRecord* third = level.Cell(0, true, PlacedCellX, 0, 0);
        REQUIRE(third != nullptr);
        CHECK(third->lightingVolume.IsEmpty());
    }

    DescriptorLogs logs("put 67 bricks in streaming cells and kept 5 always loaded; 4 cells hold "
                        "only bricks");
    REQUIRE(logs.started);
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    logs.Pump();
    CHECK(logs.counter.infos == 1);
}

// 고운 벽돌이 없으면 셀에 갈 것이 없고, 하늘 층이 없으면 셀에도 없다.
TEST(LevelVolumeCook_KeepsMissingParts) {
    VolumeScene volume("level-volume-cook-missing");
    REQUIRE(volume.ready);
    DescriptorScene& scene = volume.scene;
    volume.base.hasSky = false;
    const VolumeSource* const sources[] = {&volume.base};
    for (const bool hasFine : {true, false}) {
        REQUIRE((hasFine || volume.base.bricks.TryResize(CoarseBricks)));
        REQUIRE(volume.UseBase());
        CellCook cook(scene.env.allocator);
        REQUIRE(CookMain(scene, cook, {}));
        CookedStreamingLevel level(scene, cook, hasFine ? 20 : 21);
        CookedVolumes cooked(scene.env.allocator);
        REQUIRE(cooked.Read(level));
        CheckWhole(cooked, sources);
        CHECK(FineCount(cooked) == (hasFine ? FineBricks : 0));
        CHECK(level.asset->lightingBulk.Size() == VolumeBulks);
        for (const CookedVolume& cell : cooked.cells) {
            CHECK(cell.entry.data.skyBentNormal.IsEmpty());
        }
    }
}

// navigation 묶음과 벽돌이 한 입력에 이어져도 서로의 번호를 읽지 않는다. 읽을 수 없는 navigation은
// 빠지고 벽돌은 그대로다.
TEST(LevelVolumeCook_SharesCellsWithNavigation) {
    constexpr uint8 Junk[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const Array<uint8> whole = level_navigation_test::StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    for (const bool isJunk : {false, true}) {
        level_navigation_test::RecordingNavigation navigation;
        VolumeScene volume(isJunk ? "level-volume-cook-junk" : "level-volume-cook-navigation");
        REQUIRE((volume.ready && volume.UseBase()));
        DescriptorScene& scene = volume.scene;
        REQUIRE(level_navigation_test::UseSmallChunks(scene));
        REQUIRE(level_navigation_test::ExportBytes(navigation, isJunk ? Span<const uint8>(Junk)
                                                                      : whole.View()));
        REQUIRE((scene.world->SetNavigationSystem(&navigation) && scene.Save()));
        CellCook cook(scene.env.allocator);
        REQUIRE(CookMain(scene, cook, {}));
        CookedStreamingLevel level(scene, cook, isJunk ? 30 : 31);
        CookedVolumes cooked(scene.env.allocator);
        REQUIRE(cooked.Read(level));
        const VolumeSource* const sources[] = {&volume.base};
        CheckWhole(cooked, sources);
        CHECK(FineCount(cooked) == FineBricks);
        usize withTiles = 0;
        for (const StreamingCellRecord& cell : level.asset->streamingCells) {
            if (cell.navigationData.IsEmpty()) {
                continue;
            }

            ++withTiles;
            Array<uint8> bytes(scene.env.allocator);
            REQUIRE(CookedBulkBytes(scene.env, *level.registry, level.loaded, cook.sink.Bytes(),
                                    cook.sidecar.Bytes(), cell.navigationData, cell.navigationCodec,
                                    cell.navigationRawBytes, bytes, level.inPackage));
            const Array<uint8> expected = level_navigation_test::ExpectedCell(whole.View(), cell.x);
            CHECK(level_navigation_test::SameNavigation(bytes.View(), expected.View()));
        }

        CHECK(withTiles == (isJunk ? 0 : level_navigation_test::StripChunks));
        REQUIRE(scene.world->SetNavigationSystem(nullptr));
    }
}

// 레벨에 굽는 인스턴스(중첩 포함)의 벽돌은 셀에 가고, 따로 읽는 인스턴스의 것은 주 몫에 남고,
// 격자가 다른 것은 알리고 버린다.
TEST(LevelVolumeCook_PlacesEmbeddedInstances) {
    VolumeScene volume("level-volume-cook-embed");
    REQUIRE(volume.ready);
    DescriptorScene& scene = volume.scene;
    InnerLevel nested;
    InnerLevel inner;
    REQUIRE((MakeInner(scene, nested, NestedId, "/Game/Maps/Nested") &&
             MakeInner(scene, inner, InnerId, "/Game/Maps/Inner")));
    const ObjectHandle middle = EmbedAt(scene, inner.level, NestedId, MoveTo(100.0));
    REQUIRE((!middle.IsNull() && SaveInner(scene, inner)));
    const ObjectHandle outer = EmbedAt(scene, scene.level, InnerId, MoveTo(300.0));
    const ObjectHandle direct = EmbedAt(scene, scene.level, NestedId, MoveTo(600.0));
    const ObjectHandle apart = StandaloneAt(scene, scene.level, NestedId, MoveTo(900.0));
    REQUIRE((!outer.IsNull() && !direct.IsNull() && !apart.IsNull() && scene.Save()));

    // 바탕과 겹치는 칸, 다른 인스턴스와 겹치는 칸, 자기만의 칸이다.
    const IntVec3 shared(14, 6, 1);
    VolumeSource outerBricks(scene.env.allocator);
    outerBricks.instance = InstanceOf(scene, outer);
    outerBricks.seed = 2;
    outerBricks.hasSky = false;
    outerBricks.color = graphics::PixelFormat::RGBA8Unorm;
    outerBricks.Add(1, [&](const IntVec3& cell) noexcept {
        return cell == FarFine[0] || cell == shared || cell == IntVec3(30, 15, 15);
    });
    VolumeSource nestedBricks(scene.env.allocator);
    nestedBricks.instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(DeriveGuid(
        World::LevelInstanceEntityDomain, outerBricks.instance, scene.world->GetEntityId(middle)));
    nestedBricks.seed = 3;
    nestedBricks.Add(1, [&](const IntVec3& cell) noexcept {
        return cell == shared || cell == IntVec3(21, 5, 9);
    });
    VolumeSource otherGrid(scene.env.allocator);
    otherGrid.instance = InstanceOf(scene, direct);
    otherGrid.seed = 4;
    otherGrid.cellSize = VolumeCellSize * 2.0;
    otherGrid.Add(1, [&](const IntVec3& cell) noexcept { return cell == shared; });
    VolumeSource standalone(scene.env.allocator);
    standalone.instance = InstanceOf(scene, apart);
    standalone.seed = 5;
    standalone.Add(
        1, [&](const IntVec3& cell) noexcept { return cell == shared || cell == FarFine[1]; });

    const VolumeSource* all[] = {&volume.base, &outerBricks, &nestedBricks, &otherGrid,
                                 &standalone};
    const auto isBefore = [](const VolumeSource* left, const VolumeSource* right) noexcept {
        return GuidLess(left->instance, right->instance);
    };
    algo::Sort(Span<const VolumeSource*>(all), isBefore);
    REQUIRE(all[0] == &volume.base);
    REQUIRE(SetVolumes(volume.level, all));
    const VolumeSource* placed[] = {&volume.base, &outerBricks, &nestedBricks};
    algo::Sort(Span<const VolumeSource*>(placed), isBefore);

    DescriptorLogs logs("was baked with another grid than the level");
    REQUIRE(logs.started);
    CellCook cook(scene.env.allocator);
    CellCook again(scene.env.allocator);
    REQUIRE(CookMain(scene, cook, {}));
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    REQUIRE(CookMain(scene, again, {}));
    CHECK((SameBytes(cook.sink.Bytes(), again.sink.Bytes()) &&
           SameBytes(cook.sidecar.Bytes(), again.sidecar.Bytes())));
    CookedStreamingLevel level(scene, cook, 40);
    CookedVolumes cooked(scene.env.allocator);
    REQUIRE(cooked.Read(level));
    CheckWhole(cooked, placed);
    CHECK(FineCount(cooked) == FineBricks + 3);

    REQUIRE(cooked.main.Size() == 2);
    const CookedVolume& kept = cooked.main[1];
    CHECK(kept.entry.levelInstance == standalone.instance);
    REQUIRE(kept.entry.data.subLevelBrickPositions.Size() == standalone.bricks.Size());
    for (uint32 brick = 0; brick < standalone.bricks.Size(); ++brick) {
        CHECK(kept.entry.data.subLevelBrickPositions[brick] == standalone.bricks[brick].cell);
        CHECK(kept.HasBrick(
            VolumeBrickAtlasSlot(kept.entry.data.brickDataDimensions / PaddedBrickSize, brick),
            standalone, brick));
    }
}

// 색인이 없는 자료(다른 주 Level과 함께 구운 레벨)는 나누지 않고 주 몫에 둔다. 인스턴스의 항목뿐인
// 자료도, 레벨 자신의 항목에 색인이 없는 자료도 그렇다.
TEST(LevelVolumeCook_KeepsVolumesWithoutIndirection) {
    VolumeScene volume("level-volume-cook-no-index");
    REQUIRE(volume.ready);
    DescriptorScene& scene = volume.scene;
    uint64 serial = 50;
    for (const Guid& instance : {Guid{0x564f4c55ull, 1}, Guid{}}) {
        VolumeSource source(scene.env.allocator);
        source.instance = instance;
        source.hasIndex = false;
        source.Add(1, [](const IntVec3& cell) noexcept { return cell.x == 3 && cell.y == 1; });
        const VolumeSource* const sources[] = {&source};
        REQUIRE(SetVolumes(volume.level, sources));
        CellCook cook(scene.env.allocator);
        REQUIRE(CookMain(scene, cook, {}));
        CookedStreamingLevel level(scene, cook, serial++);
        CookedVolumes cooked(scene.env.allocator);
        REQUIRE(cooked.Read(level));
        REQUIRE((cooked.main.Size() == 1 && cooked.cells.IsEmpty()));
        const CookedVolume& kept = cooked.main[0];
        CHECK((kept.entry.levelInstance == instance && kept.indirection.IsEmpty()));
        REQUIRE(kept.entry.data.subLevelBrickPositions.Size() == source.bricks.Size());
        for (uint32 brick = 0; brick < source.bricks.Size(); ++brick) {
            CHECK(kept.entry.data.subLevelBrickPositions[brick] == source.bricks[brick].cell);
            CHECK(kept.HasBrick(
                VolumeBrickAtlasSlot(kept.entry.data.brickDataDimensions / PaddedBrickSize, brick),
                source, brick));
        }

        CHECK(level.asset->streamingCells.Size() == 3);
    }
}

// 색인이 벽돌의 순서와 어긋나면 쿠킹이 멈춘다. 스트리밍하지 않는 레벨은 자료를 나누지 않으므로 보지
// 않는다.
TEST(LevelVolumeCook_RefusesDamagedIndirection) {
    for (const bool isStreaming : {true, false}) {
        VolumeScene volume(isStreaming ? "level-volume-damage" : "level-volume-damage-whole",
                           isStreaming);
        REQUIRE(volume.ready);
        DescriptorScene& scene = volume.scene;
        // 두 고운 벽돌의 순서를 바꾼다. 표의 규칙으로는 알 수 없다.
        VolumeBrick& last = volume.base.bricks[volume.base.bricks.Size() - 1];
        VolumeBrick& other = volume.base.bricks[CoarseBricks];
        const VolumeBrick kept = last;
        last = other;
        other = kept;
        REQUIRE(volume.UseBase());
        CellCook cook(scene.env.allocator);
        const auto cooked = CookMain(scene, cook, {});
        CHECK(cooked.Error() == (isStreaming ? ErrorCode::CorruptData : ErrorCode::None));
        if (isStreaming) {
            CHECK((cook.failure.code == AssetDiagnosticCode::CorruptPackage &&
                   cook.failure.asset == FixedId(MainId) &&
                   cook.failure.related == FixedId(LightingId)));
        } else {
            CookedStreamingLevel level(scene, cook, 55);
            REQUIRE(level.asset != nullptr);
            CHECK(level.asset->lightingData.asset == FixedId(LightingId));
            CHECK((level.asset->streamingCells.IsEmpty() && level.asset->lightingPart.IsEmpty() &&
                   level.asset->lightingBulk.IsEmpty()));
        }
    }
}

// 벽돌만 든 셀이 앞에 끼어 번호가 밀려도, 굽기가 나눈 Actor의 셀은 쿠킹과 열쇠로 같다.
TEST(LevelVolumeCook_ActorCellsMatchTheBake) {
    VolumeScene volume("level-volume-owners");
    REQUIRE(volume.ready);
    DescriptorScene& scene = volume.scene;
    LevelStreamingOwners owners(scene.env.allocator);
    REQUIRE(ListLevelStreamingOwners(scene.env.allocator, *scene.world, scene.level, scene.set,
                                     LevelStreamingRowSource::World, owners));
    // 벽돌이 없는 쿠킹의 번호가 굽기의 번호다.
    CellCook before(scene.env.allocator);
    REQUIRE(CookMain(scene, before, {}));
    CookedStreamingLevel plain(scene, before, 60);
    REQUIRE((plain.asset != nullptr && volume.UseBase()));
    CellCook after(scene.env.allocator);
    REQUIRE(CookMain(scene, after, {}));
    CookedStreamingLevel split(scene, after, 61);
    REQUIRE(split.asset != nullptr);
    usize found = 0;
    usize moved = 0;
    const Array<StreamingCellRecord>& cells = split.asset->streamingCells;
    for (uint32 index = 0; index < cells.Size(); ++index) {
        CellBody body(scene.env.allocator);
        REQUIRE(split.Body(cells[index], body));
        for (const Guid& actor : body.actors) {
            const uint32* owner = owners.actors.Find(actor);
            REQUIRE((owner != nullptr && *owner < plain.asset->streamingCells.Size()));
            const StreamingCellRecord& expected = plain.asset->streamingCells[*owner];
            CHECK((expected.grid == cells[index].grid && expected.x == cells[index].x &&
                   expected.y == cells[index].y && expected.z == cells[index].z &&
                   expected.hierarchyLevel == cells[index].hierarchyLevel &&
                   expected.spatial == cells[index].spatial));
            ++found;
            moved += *owner != index ? 1 : 0;
        }
    }

    CHECK((found == owners.actors.Count() && found == 3));
    CHECK(moved > 0);
}

} // namespace rocks::level_volume_cook_tests_file
