// 지형에 높이를 넣고 꺼내는 계산의 시험이다(Docs/Design/Terrain 8.9.8절 TN7g2 — 에디터 데이터
// 빌드): 네 방식의 참조 계산, 걸친 자리와 닿지 않는 자리, 빈 칸, 그대로 두는 것, 거부, 왕복.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainHeightImport.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::height_transfer_tests_file {

namespace {

// 반올림한 값과 실수의 차이다.
constexpr double TransferTolerance = 0.500001;

uint16 TransferValue(int32 x, int32 y) noexcept {
    return static_cast<uint16>(20000 + x * 1311 + y * 977 + (x * y) % 5 * 555);
}

bool TransferImage(int32 width, int32 height, TerrainHeightImage& image) noexcept {
    image.size = {.width = width, .height = height};
    if (!image.heights.TryResize(image.size.Count())) {
        return false;
    }

    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            image.heights[static_cast<usize>(y) * static_cast<usize>(width) +
                          static_cast<usize>(x)] = TransferValue(x, y);
        }
    }

    return true;
}

TerrainImportPlacement TransferAt(TerrainImportTransform transform, int32 x, int32 y) noexcept {
    return TerrainImportPlacement{.transform = transform, .position = IntVec2(x, y)};
}

// 스펙의 테이블을 그대로 옮긴 참조 계산이다. first와 last는 지형의 끝 정점이고 own은 지금 값이다.
double TransferReference(const TerrainFileSize& size, const TerrainImportPlacement& placement,
                         IntVec2 first, IntVec2 last, int32 x, int32 y, uint16 own) noexcept {
    if (placement.transform == TerrainImportTransform::Resample) {
        const double atX = static_cast<double>(x - first.x) * (size.width - 1) / (last.x - first.x);
        const double atY =
            static_cast<double>(y - first.y) * (size.height - 1) / (last.y - first.y);
        const int32 lowX = math::Min(static_cast<int32>(atX), size.width - 1);
        const int32 lowY = math::Min(static_cast<int32>(atY), size.height - 1);
        const int32 highX = math::Min(lowX + 1, size.width - 1);
        const int32 highY = math::Min(lowY + 1, size.height - 1);
        const double mixX = atX - lowX;
        const double mixY = atY - lowY;
        return (TransferValue(lowX, lowY) * (1.0 - mixX) + TransferValue(highX, lowY) * mixX) *
                   (1.0 - mixY) +
               (TransferValue(lowX, highY) * (1.0 - mixX) + TransferValue(highX, highY) * mixX) *
                   mixY;
    }

    const int32 fileX = x - placement.position.x;
    const int32 fileY = y - placement.position.y;
    const int32 heldX = math::Clamp(fileX, 0, size.width - 1);
    const int32 heldY = math::Clamp(fileY, 0, size.height - 1);
    if ((heldX == fileX && heldY == fileY) ||
        placement.transform == TerrainImportTransform::Expand) {
        return TransferValue(heldX, heldY);
    }

    return placement.transform == TerrainImportTransform::Original
               ? own
               : static_cast<double>(TerrainHeightCodec::DefaultHeight);
}

struct TransferScene : SculptScene {
    using SculptScene::SculptScene;

    Result<IntRect> Import(const TerrainHeightImage& image,
                           const TerrainImportPlacement& placement) noexcept {
        return ImportTerrainHeights(GetWorld(), guid, base, image, placement, sink);
    }

    UndoSink sink;
};

} // namespace

TEST(Terrain_HeightImportPlacesFile) {
    constexpr IntVec2 First(0, 0);
    constexpr IntVec2 Last(3 * PartsQuads, 2 * PartsQuads);
    TransferScene scene(3, 2, true, true);
    REQUIRE(scene.ready && scene.PaintRock(scene.base, 6));
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    World& world = scene.GetWorld();
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));

    struct Case {
        TerrainFileSize size;
        IntVec2 position;
    };

    // 안에 드는 것, 왼쪽 위로 걸친 것, 오른쪽 아래로 걸친 것, 지형보다 큰 것, 값 하나, 꼭 맞는 것.
    const Case cases[] = {{{5, 4}, IntVec2(6, 5)},   {{6, 5}, IntVec2(-2, -3)},
                          {{9, 9}, IntVec2(17, 11)}, {{40, 30}, IntVec2(-7, -4)},
                          {{1, 1}, IntVec2(7, 7)},   {{22, 15}, IntVec2(0, 0)},
                          {{22, 1}, IntVec2(0, 14)}};
    for (const Case& one : cases) {
        TerrainHeightImage image;
        REQUIRE(TransferImage(one.size.width, one.size.height, image));
        for (const auto transform :
             {TerrainImportTransform::Original, TerrainImportTransform::Expand,
              TerrainImportTransform::Resample, TerrainImportTransform::Subregion}) {
            const TerrainImportPlacement placement =
                TransferAt(transform, one.position.x, one.position.y);
            auto changed = scene.Import(image, placement);
            REQUIRE(changed);
            for (int32 y = First.y; y <= Last.y; ++y) {
                for (int32 x = First.x; x <= Last.x; ++x) {
                    const uint16 own = PartsHeight(static_cast<usize>(x), static_cast<usize>(y));
                    const uint16 now = scene.LayerHeight(scene.base, x, y);
                    const double expected =
                        TransferReference(one.size, placement, First, Last, x, y, own);
                    CHECK(math::Abs(static_cast<double>(now) - expected) <= TransferTolerance);
                    const bool isInside = x >= changed.Value().min.x && x < changed.Value().max.x &&
                                          y >= changed.Value().min.y && y < changed.Value().max.y;
                    CHECK(isInside || now == own);
                }
            }

            CHECK(!changed.Value().IsEmpty() && !scene.sink.records.IsEmpty());
            CHECK(scene.Subsystem().HasMergeRequests(scene.guid));
            // 위의 layer와 칠은 그대로다.
            CHECK(scene.LayerHeight(upper, 8, 8) == TerrainHeightCodec::DefaultHeight);
            CHECK(scene.LayerWeight(scene.base, OpsRock, 6, 6) == 255);
            CHECK(scene.LayerWeight(scene.base, OpsRock, 7, 6) == 0);

            // 같은 파일을 다시 넣으면 바뀌는 것이 없다.
            const usize records = scene.sink.records.Size();
            auto again = scene.Import(image, placement);
            REQUIRE(again);
            CHECK(again.Value().IsEmpty() && scene.sink.records.Size() == records);

            scene.sink.Undo(world);
            REQUIRE(PartsMerge(world, scene.guid));
            Array<PartsValues> after(TerrainAllocator());
            REQUIRE(PartsRead(world, scene.guid, after));
            CHECK(PartsSame(before, after, true));
        }
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

// 지형에 닿지 않는 파일은 Original이면 아무것도 바꾸지 않는다. 자리가 정수의 끝이어도 넘치지
// 않는다.
TEST(Terrain_HeightImportMisses) {
    TransferScene scene(2, 1, true);
    REQUIRE(scene.ready);
    TerrainHeightImage image;
    REQUIRE(TransferImage(4, 4, image));
    constexpr int32 Least = NumericLimits<int32>::Min();
    constexpr int32 Most = NumericLimits<int32>::Max();
    for (const IntVec2 position : {IntVec2(-4, 0), IntVec2(15, 0), IntVec2(0, 8), IntVec2(0, -4),
                                   IntVec2(Least, Least), IntVec2(Most, Most)}) {
        auto changed = scene.Import(
            image, TransferAt(TerrainImportTransform::Original, position.x, position.y));
        REQUIRE(changed);
        CHECK(changed.Value().IsEmpty() && scene.sink.records.IsEmpty());
        CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));
    }

    // 늘이면 가장 가까운 모서리의 값이 전체에 온다.
    REQUIRE(scene.Import(image, TransferAt(TerrainImportTransform::Expand, Most, Least)));
    for (int32 x = 0; x <= 2 * PartsQuads; ++x) {
        CHECK(scene.LayerHeight(scene.base, x, 3) == TransferValue(0, 3));
    }

    // 한 정점만 걸친다.
    scene.sink.Undo(scene.GetWorld());
    auto corner = scene.Import(image, TransferAt(TerrainImportTransform::Original, -3, 7));
    REQUIRE(corner);
    CHECK(corner.Value() == IntRect(IntVec2(0, 7), IntVec2(1, 8)));
    CHECK(scene.LayerHeight(scene.base, 0, 7) == TransferValue(3, 0));
}

// component가 없는 정점은 건너뛰고, 나머지는 빈 칸이 없을 때와 같은 자리의 값이다.
TEST(Terrain_HeightImportSkipsGaps) {
    TransferScene scene(3, 3, true);
    REQUIRE(scene.ready && scene.RemoveComponent(IntVec2(1, 1)));
    TerrainHeightImage image;
    REQUIRE(TransferImage(22, 22, image));
    auto changed = scene.Import(image, TransferAt(TerrainImportTransform::Original, 0, 0));
    REQUIRE(changed);
    for (int32 y = 0; y <= 3 * PartsQuads; ++y) {
        for (int32 x = 0; x <= 3 * PartsQuads; ++x) {
            const bool isGap =
                x > PartsQuads && x < 2 * PartsQuads && y > PartsQuads && y < 2 * PartsQuads;
            CHECK(isGap || scene.LayerHeight(scene.base, x, y) == TransferValue(x, y));
        }
    }

    CHECK(PartsComponent(scene.GetWorld(), scene.guid, IntVec2(1, 1)).IsNull());
    // 빈 칸만 덮는 파일은 아무것도 바꾸지 않는다.
    REQUIRE(TransferImage(4, 4, image));
    auto none = scene.Import(image, TransferAt(TerrainImportTransform::Original, 9, 9));
    REQUIRE(none);
    CHECK(none.Value().IsEmpty() && scene.logs.ToolErrors() == 0);
}

TEST(Terrain_HeightImportRefuses) {
    TransferScene scene(1, 1, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const TerrainImportPlacement placement = TransferAt(TerrainImportTransform::Expand, 0, 0);
    TerrainHeightImage image;
    REQUIRE(TransferImage(3, 3, image));
    const auto failed = [&](const Guid& terrain, const Guid& layer, ErrorCode expected) noexcept {
        auto imported = ImportTerrainHeights(world, terrain, layer, image, placement, scene.sink);
        return !imported && imported.Error() == expected && scene.sink.records.IsEmpty() &&
               !scene.Subsystem().HasMergeRequests(scene.guid);
    };
    CHECK(failed(Guid{3, 4}, scene.base, ErrorCode::NotFound));
    CHECK(failed(scene.guid, Guid{3, 4}, ErrorCode::NotFound));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(failed(scene.guid, scene.base, ErrorCode::PermissionDenied));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, false));
    image.size.height = 4;
    CHECK(failed(scene.guid, scene.base, ErrorCode::InvalidArgument));
    image.size = {};
    image.heights.Clear();
    CHECK(failed(scene.guid, scene.base, ErrorCode::InvalidArgument));
    CHECK(scene.logs.ToolErrors() == 0);
}

// 꺼낸 높이는 정점의 값이고, 제자리에 다시 넣으면 바뀌는 정점이 없다.
TEST(Terrain_HeightExportReads) {
    TransferScene scene(3, 2, true);
    REQUIRE(scene.ready);
    // 첫 칸 줄을 지워 지형이 정점 (7, 0)에서 시작하게 한다.
    REQUIRE(scene.RemoveComponent(IntVec2(0, 0)) && scene.RemoveComponent(IntVec2(0, 1)));
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    World& world = scene.GetWorld();
    TerrainHeightImage raised;
    REQUIRE(TransferImage(4, 4, raised));
    {
        TerrainDiscardChangeSink discard;
        REQUIRE(ImportTerrainHeights(world, scene.guid, upper, raised,
                                     TransferAt(TerrainImportTransform::Original, 9, 2), discard));
    }

    REQUIRE(PartsMerge(world, scene.guid));
    TerrainHeightImage lower;
    TerrainHeightImage merged;
    REQUIRE(ReadTerrainLayerHeights(world, scene.guid, scene.base, lower));
    REQUIRE(ReadTerrainMergedHeights(world, scene.guid, merged));
    CHECK(lower.size == (TerrainFileSize{15, 15}) && lower.IsValid());
    CHECK(merged.size == lower.size && merged.IsValid());
    usize different = 0;
    for (int32 y = 0; y < 15; ++y) {
        for (int32 x = 0; x < 15; ++x) {
            const usize at = static_cast<usize>(y * 15 + x);
            CHECK(lower.heights[at] == scene.LayerHeight(scene.base, x + PartsQuads, y));
            CHECK(merged.heights[at] == scene.MergedHeight(x + PartsQuads, y));
            different += lower.heights[at] != merged.heights[at] ? 1 : 0;
        }
    }

    CHECK(different > 0 && different <= 16);
    for (const auto transform : {TerrainImportTransform::Original, TerrainImportTransform::Expand,
                                 TerrainImportTransform::Resample}) {
        auto again = scene.Import(lower, TransferAt(transform, PartsQuads, 0));
        REQUIRE(again);
        CHECK(again.Value().IsEmpty() && scene.sink.records.IsEmpty());
    }
}

// 빈 칸은 가장 가까운 component의 끝 값이다. 거리가 같으면 행 우선으로 앞선 칸이다.
TEST(Terrain_HeightExportFillsGaps) {
    TransferScene scene(3, 3, true);
    REQUIRE(scene.ready && scene.RemoveComponent(IntVec2(1, 1)));
    TerrainHeightImage image;
    for (const bool isMerged : {false, true}) {
        REQUIRE(isMerged
                    ? ReadTerrainMergedHeights(scene.GetWorld(), scene.guid, image)
                    : ReadTerrainLayerHeights(scene.GetWorld(), scene.guid, scene.base, image));
        REQUIRE((image.size == TerrainFileSize{22, 22}) && image.IsValid());
        for (int32 y = 0; y < 22; ++y) {
            for (int32 x = 0; x < 22; ++x) {
                const bool isGap =
                    x > PartsQuads && x < 2 * PartsQuads && y > PartsQuads && y < 2 * PartsQuads;
                // 네 이웃 가운데 위 칸 (1, 0)이고 그 마지막 줄이 y 7이다.
                CHECK(
                    image.heights[static_cast<usize>(y * 22 + x)] ==
                    PartsHeight(static_cast<usize>(x), static_cast<usize>(isGap ? PartsQuads : y)));
            }
        }
    }
}

TEST(Terrain_HeightExportRefuses) {
    TransferScene scene(1, 1, true);
    REQUIRE(scene.ready);
    TerrainHeightImage image;
    REQUIRE(TransferImage(2, 2, image));
    const auto terrain = ReadTerrainMergedHeights(scene.GetWorld(), Guid{3, 4}, image);
    CHECK(!terrain && terrain.Error() == ErrorCode::NotFound);
    CHECK(image.heights.IsEmpty() && image.size == TerrainFileSize{});
    REQUIRE(TransferImage(2, 2, image));
    const auto layer = ReadTerrainLayerHeights(scene.GetWorld(), scene.guid, Guid{3, 4}, image);
    CHECK(!layer && layer.Error() == ErrorCode::NotFound);
    CHECK(image.heights.IsEmpty() && image.size == TerrainFileSize{});
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_sculpt_world::height_transfer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
