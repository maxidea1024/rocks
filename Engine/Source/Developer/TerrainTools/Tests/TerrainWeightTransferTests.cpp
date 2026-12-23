// 지형에 칠 layer의 weight를 넣고 꺼내는 계산의 시험이다(Docs/Design/Terrain 8.10.6절 TN8e1 —
// 에디터 데이터 빌드): 네 방식의 참조 계산, 그대로 두는 것, 평면이 생기는 곳, 구멍, 빈 칸, 거부,
// 왕복, 새 지형의 weight.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <TerrainTools/World/TerrainWeightImport.h>
#include <TestSupport/Test.h>

#include "TerrainPaintWorldTestSupport.h"

namespace rocks::test::terrain_paint_world::weight_transfer_tests_file {

namespace {

// 반올림한 값과 실수의 차이다.
constexpr double WeightTolerance = 0.500001;

uint8 WeightValue(int32 x, int32 y) noexcept {
    return static_cast<uint8>(1 + (x * 53 + y * 29 + (x * y) % 5 * 11) % 255);
}

bool WeightPicture(int32 width, int32 height, TerrainWeightImage& image) noexcept {
    image.size = {.width = width, .height = height};
    if (!image.values.TryResize(image.size.Count())) {
        return false;
    }

    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            image.values[static_cast<usize>(y * width + x)] = WeightValue(x, y);
        }
    }

    return true;
}

TerrainImportPlacement WeightAt(TerrainImportTransform transform, int32 x, int32 y) noexcept {
    return TerrainImportPlacement{.transform = transform, .position = IntVec2(x, y)};
}

// 스펙의 테이블을 그대로 옮긴 참조 계산이다. 지형은 정점 (0, 0)–last이고 own은 지금 값이다.
double WeightReference(const TerrainFileSize& size, const TerrainImportPlacement& placement,
                       IntVec2 last, int32 x, int32 y, uint8 own) noexcept {
    if (placement.transform == TerrainImportTransform::Resample) {
        const double atX = static_cast<double>(x) * (size.width - 1) / last.x;
        const double atY = static_cast<double>(y) * (size.height - 1) / last.y;
        const int32 lowX = math::Min(static_cast<int32>(atX), size.width - 1);
        const int32 lowY = math::Min(static_cast<int32>(atY), size.height - 1);
        const int32 highX = math::Min(lowX + 1, size.width - 1);
        const int32 highY = math::Min(lowY + 1, size.height - 1);
        const double mixX = atX - lowX;
        const double mixY = atY - lowY;
        return (WeightValue(lowX, lowY) * (1.0 - mixX) + WeightValue(highX, lowY) * mixX) *
                   (1.0 - mixY) +
               (WeightValue(lowX, highY) * (1.0 - mixX) + WeightValue(highX, highY) * mixX) * mixY;
    }

    const int32 fileX = x - placement.position.x;
    const int32 fileY = y - placement.position.y;
    const int32 heldX = math::Clamp(fileX, 0, size.width - 1);
    const int32 heldY = math::Clamp(fileY, 0, size.height - 1);
    if ((heldX == fileX && heldY == fileY) ||
        placement.transform == TerrainImportTransform::Expand) {
        return WeightValue(heldX, heldY);
    }

    return placement.transform == TerrainImportTransform::Original ? own : 0.0;
}

struct WeightScene : PaintScene {
    using PaintScene::PaintScene;

    Result<IntRect> Import(const AssetId& layerInfo, const TerrainWeightImage& image,
                           const TerrainImportPlacement& placement) noexcept {
        return ImportTerrainWeights(GetWorld(), guid, base, layerInfo, image, placement, sink);
    }

    UndoSink sink;
};

} // namespace

TEST(Terrain_WeightImportPlacesFile) {
    constexpr IntVec2 Last(3 * PartsQuads, 2 * PartsQuads);
    WeightScene scene(3, 2);
    REQUIRE(scene.ready);
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    // 넣는 layer, 다른 칠 layer, 위의 edit layer에 모두 칠이 있다.
    REQUIRE(scene.Fill(scene.base, OpsGrass, {IntVec2(2, 2), IntVec2(9, 9)}, 90) &&
            scene.Fill(scene.base, OpsRock, scene.Whole(), 40) &&
            scene.Fill(upper, OpsGrass, scene.Whole(), 17));
    World& world = scene.GetWorld();
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));

    struct Case {
        TerrainFileSize size;
        IntVec2 position;
    };

    const Case cases[] = {{{5, 4}, IntVec2(6, 5)},
                          {{6, 5}, IntVec2(-2, -3)},
                          {{40, 30}, IntVec2(-7, -4)},
                          {{22, 15}, IntVec2(0, 0)}};
    for (const Case& one : cases) {
        TerrainWeightImage image;
        REQUIRE(WeightPicture(one.size.width, one.size.height, image));
        for (const auto transform :
             {TerrainImportTransform::Original, TerrainImportTransform::Expand,
              TerrainImportTransform::Resample, TerrainImportTransform::Subregion}) {
            const TerrainImportPlacement placement =
                WeightAt(transform, one.position.x, one.position.y);
            auto changed = scene.Import(OpsGrass, image, placement);
            REQUIRE(changed);
            for (int32 y = 0; y <= Last.y; ++y) {
                for (int32 x = 0; x <= Last.x; ++x) {
                    const uint8 own = x >= 2 && x <= 9 && y >= 2 && y <= 9 ? uint8{90} : uint8{0};
                    const uint8 now = scene.LayerWeight(scene.base, OpsGrass, x, y);
                    const double expected = WeightReference(one.size, placement, Last, x, y, own);
                    CHECK(math::Abs(static_cast<double>(now) - expected) <= WeightTolerance);
                    const bool isInside = x >= changed.Value().min.x && x < changed.Value().max.x &&
                                          y >= changed.Value().min.y && y < changed.Value().max.y;
                    CHECK(isInside || now == own);
                }
            }

            CHECK(!changed.Value().IsEmpty() && !scene.sink.records.IsEmpty());
            CHECK(scene.Subsystem().HasMergeRequests(scene.guid));
            // 고르지 않은 칠 layer와 다른 edit layer, 높이는 그대로다.
            for (const IntVec2 vertex : {IntVec2(0, 0), IntVec2(8, 7), Last}) {
                CHECK(scene.LayerWeight(scene.base, OpsRock, vertex.x, vertex.y) == 40);
                CHECK(scene.LayerWeight(upper, OpsGrass, vertex.x, vertex.y) == 17);
                CHECK(scene.LayerHeight(scene.base, vertex.x, vertex.y) ==
                      TerrainHeightCodec::DefaultHeight);
            }

            // 같은 파일을 다시 넣으면 바뀌는 것이 없다.
            const usize records = scene.sink.records.Size();
            auto again = scene.Import(OpsGrass, image, placement);
            REQUIRE(again);
            CHECK(again.Value().IsEmpty() && scene.sink.records.Size() == records);

            scene.sink.Undo(world);
            REQUIRE(scene.MergeWeights());
            Array<PartsValues> after(TerrainAllocator());
            REQUIRE(PartsRead(world, scene.guid, after));
            CHECK(PartsSame(before, after, true));
        }
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

// 칠한 적이 없는 component에는 0이 아닌 값이 있을 때만 평면이 생기고, 모두 0이 되면 사라진다.
// 칠 제한은 보지 않는다.
TEST(Terrain_WeightImportMakesPlanes) {
    WeightScene scene(3, 1);
    REQUIRE(scene.ready);
    REQUIRE(scene.GetWorld().With<TerrainProxy>(
        scene.owner, [](TerrainProxy& owner) noexcept { owner.maxPaintedLayersPerComponent = 1; }));
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 200));
    // 첫 칸과 마지막 칸은 안쪽이 255이고, 가운데 칸은 옆 칸과 함께 쓰는 줄까지 0인 파일이다.
    TerrainWeightImage image;
    image.size = {.width = 3 * PartsQuads + 1, .height = PartsQuads + 1};
    REQUIRE(image.values.TryResize(image.size.Count()));
    for (usize index = 0; index < image.values.Size(); ++index) {
        const int32 x = static_cast<int32>(index % static_cast<usize>(image.size.width));
        image.values[index] = x < PartsQuads || x > 2 * PartsQuads ? uint8{255} : uint8{0};
    }

    const TerrainImportPlacement placement = WeightAt(TerrainImportTransform::Original, 0, 0);
    REQUIRE(scene.Import(OpsGrass, image, placement));
    CHECK(!scene.HasPlane(IntVec2(1, 0), OpsGrass));
    CHECK(scene.PlaneAt(IntVec2(0, 0), OpsGrass, IntVec2(3, 3)) == 255);
    CHECK(scene.PlaneAt(IntVec2(2, 0), OpsGrass, IntVec2(3, 3)) == 255);
    CHECK(scene.PlaneAt(IntVec2(1, 0), OpsRock, IntVec2(3, 3)) == 200);

    // Subregion은 덮지 않는 곳을 0으로 만든다: 바위가 모두 지워진다.
    image.size = {.width = 1, .height = 1};
    REQUIRE(image.values.TryResize(1));
    image.values[0] = 0;
    REQUIRE(scene.Import(OpsRock, image, WeightAt(TerrainImportTransform::Subregion, 4, 4)));
    for (int32 cell = 0; cell < 3; ++cell) {
        CHECK(!scene.HasPlane(IntVec2(cell, 0), OpsRock));
    }

    // 구멍은 예약된 칠 layer이고 지형의 목록에 없다.
    image.values[0] = 255;
    REQUIRE(scene.Import(EngineTerrainHoleLayerId, image,
                         WeightAt(TerrainImportTransform::Original, 4, 4)));
    CHECK(scene.LayerWeight(scene.base, EngineTerrainHoleLayerId, 4, 4) == 255);
    CHECK(scene.LayerWeight(scene.base, EngineTerrainHoleLayerId, 5, 4) == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(Terrain_WeightImportRefuses) {
    WeightScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const TerrainImportPlacement placement = WeightAt(TerrainImportTransform::Expand, 0, 0);
    TerrainWeightImage image;
    REQUIRE(WeightPicture(3, 3, image));
    const auto failed = [&](const Guid& terrain, const Guid& layer, const AssetId& layerInfo,
                            ErrorCode expected) noexcept {
        auto imported =
            ImportTerrainWeights(world, terrain, layer, layerInfo, image, placement, scene.sink);
        return !imported && imported.Error() == expected && scene.sink.records.IsEmpty() &&
               !scene.HasPlane(IntVec2(0, 0), OpsGrass);
    };
    CHECK(failed(Guid{3, 4}, scene.base, OpsGrass, ErrorCode::NotFound));
    CHECK(failed(scene.guid, Guid{3, 4}, OpsGrass, ErrorCode::NotFound));
    CHECK(failed(scene.guid, scene.base, AssetId{}, ErrorCode::InvalidArgument));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(failed(scene.guid, scene.base, OpsGrass, ErrorCode::PermissionDenied));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, false));
    image.size.height = 4;
    CHECK(failed(scene.guid, scene.base, OpsGrass, ErrorCode::InvalidArgument));
    CHECK(scene.logs.ToolErrors() == 0);
}

// 꺼낸 weight는 정점의 값이고 빈 칸과 칠하지 않은 곳은 0이다. 다시 넣으면 바뀌는 것이 없다.
TEST(Terrain_WeightExportReads) {
    constexpr int32 Side = 3 * PartsQuads + 1;
    WeightScene scene(3, 3);
    REQUIRE(scene.ready && scene.RemoveComponent(IntVec2(1, 1)));
    // 위의 edit layer도 풀을 칠해 병합한 값이 layer 하나의 값과 다르다.
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{} && scene.Fill(upper, OpsGrass, scene.Cell(IntVec2(0, 0)), 9));
    TerrainWeightImage picture;
    REQUIRE(WeightPicture(Side, Side, picture));
    REQUIRE(scene.Import(OpsGrass, picture, WeightAt(TerrainImportTransform::Original, 0, 0)));
    scene.sink.records.Clear();
    REQUIRE(scene.MergeWeights());
    World& world = scene.GetWorld();
    TerrainWeightImage layer;
    TerrainWeightImage merged;
    REQUIRE(ReadTerrainLayerWeights(world, scene.guid, scene.base, OpsGrass, layer));
    REQUIRE(ReadTerrainMergedWeights(world, scene.guid, OpsGrass, merged));
    REQUIRE(layer.IsValid() && merged.IsValid());
    REQUIRE((layer.size == TerrainFileSize{Side, Side}) && merged.size == layer.size);
    usize different = 0;
    for (int32 y = 0; y < Side; ++y) {
        for (int32 x = 0; x < Side; ++x) {
            const bool isGap =
                x > PartsQuads && x < 2 * PartsQuads && y > PartsQuads && y < 2 * PartsQuads;
            const usize at = static_cast<usize>(y * Side + x);
            CHECK(layer.values[at] == (isGap ? uint8{0} : WeightValue(x, y)));
            CHECK(merged.values[at] == (isGap ? uint8{0} : scene.MergedWeight(OpsGrass, x, y)));
            different += layer.values[at] != merged.values[at] ? 1u : 0u;
        }
    }

    CHECK(different > 0);

    auto again = scene.Import(OpsGrass, layer, WeightAt(TerrainImportTransform::Original, 0, 0));
    REQUIRE(again);
    CHECK(again.Value().IsEmpty() && scene.sink.records.IsEmpty());

    // 칠한 적이 없는 layer는 모두 0이다.
    REQUIRE(ReadTerrainLayerWeights(world, scene.guid, scene.base, OpsRock, layer));
    REQUIRE(layer.IsValid());
    usize painted = 0;
    for (const uint8 value : layer.values) {
        painted += value != 0 ? 1u : 0u;
    }

    CHECK(painted == 0);
}

TEST(Terrain_WeightExportRefuses) {
    WeightScene scene(1, 1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainWeightImage image;
    const auto isCleared = [&](const Result<void>& read, ErrorCode expected) noexcept {
        return !read && read.Error() == expected && image.values.IsEmpty() &&
               image.size == TerrainFileSize{};
    };
    REQUIRE(WeightPicture(2, 2, image));
    CHECK(isCleared(ReadTerrainMergedWeights(world, Guid{3, 4}, OpsGrass, image),
                    ErrorCode::NotFound));
    REQUIRE(WeightPicture(2, 2, image));
    CHECK(isCleared(ReadTerrainMergedWeights(world, scene.guid, AssetId{}, image),
                    ErrorCode::InvalidArgument));
    REQUIRE(WeightPicture(2, 2, image));
    CHECK(isCleared(ReadTerrainLayerWeights(world, scene.guid, Guid{3, 4}, OpsGrass, image),
                    ErrorCode::NotFound));
    REQUIRE(WeightPicture(2, 2, image));
    CHECK(isCleared(ReadTerrainLayerWeights(world, scene.guid, scene.base, AssetId{}, image),
                    ErrorCode::InvalidArgument));
    CHECK(scene.logs.ToolErrors() == 0);
}

// 만든 지형의 처음 edit layer에 weight가 있다. 모두 0인 칸에는 평면이 없다.
TEST(Terrain_CreateTerrainWithWeights) {
    WeightScene scene(1, 1);
    REQUIRE(scene.ready);
    TerrainCreateParams params = PartsParams(2, 1);
    const int32 width = params.sizing.VertexCountX();
    TerrainWeightImage grass;
    REQUIRE(WeightPicture(width, params.sizing.VertexCountY(), grass));
    TerrainWeightImage rock;
    REQUIRE(WeightPicture(width, params.sizing.VertexCountY(), rock));
    for (usize index = 0; index < rock.values.Size(); ++index) {
        // 두 칸이 함께 쓰는 줄까지 0이라 왼쪽 칸은 모두 0이다.
        if (static_cast<int32>(index % static_cast<usize>(width)) <= PartsQuads) {
            rock.values[index] = 0;
        }
    }

    const TerrainCreateTargetLayer layers[] = {
        {.name = scene.fixture.Intern("Grass"),
         .layerInfo = OpsGrass,
         .weights = grass.values.View()},
        {.name = scene.fixture.Intern("Sand"), .layerInfo = OpsSand},
        {.name = scene.fixture.Intern("Rock"),
         .layerInfo = OpsRock,
         .weights = rock.values.View()}};
    params.targetLayers = Span<const TerrainCreateTargetLayer>(layers);
    TerrainDiscardChangeSink discard;
    auto created = CreateTerrain(scene.GetWorld(), params, {}, discard);
    REQUIRE(created);
    auto guid = scene.GetWorld().With<Terrain>(
        created.Value(), [](Terrain& owner) noexcept { return owner.terrainGuid; });
    REQUIRE(guid);
    // 읽는 함수가 보는 지형을 새것으로 바꾼다.
    scene.guid = guid.Value();
    REQUIRE(scene.MergeWeights());
    Array<PartsValues> values(TerrainAllocator());
    REQUIRE(PartsRead(scene.GetWorld(), scene.guid, values));
    scene.base = values[0].layers[0].layerGuid;
    for (int32 y = 0; y < params.sizing.VertexCountY(); ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize at = static_cast<usize>(y * width + x);
            CHECK(scene.LayerWeight(scene.base, OpsGrass, x, y) == grass.values[at]);
            CHECK(scene.LayerWeight(scene.base, OpsRock, x, y) == rock.values[at]);
        }
    }

    for (const int32 cell : {0, 1}) {
        CHECK(scene.HasPlane(IntVec2(cell, 0), OpsGrass));
        CHECK(!scene.HasPlane(IntVec2(cell, 0), OpsSand));
        CHECK(scene.HasPlane(IntVec2(cell, 0), OpsRock) == (cell == 1));
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(Terrain_CreateTerrainRefusesWeights) {
    WeightScene scene(1, 1);
    REQUIRE(scene.ready);
    TerrainCreateParams params = PartsParams(1, 1);
    TerrainWeightImage image;
    REQUIRE(WeightPicture(PartsQuads + 1, PartsQuads + 1, image));
    const Span<const uint8> weights = image.values.View();
    TerrainDiscardChangeSink discard;
    const auto refused = [&](const TerrainCreateTargetLayer& first,
                             const TerrainCreateTargetLayer& second, const char* reason) noexcept {
        const TerrainCreateTargetLayer layers[] = {first, second};
        params.targetLayers = Span<const TerrainCreateTargetLayer>(layers);
        const usize terrains = scene.Subsystem().InfoCount();
        auto created = CreateTerrain(scene.GetWorld(), params, {}, discard);
        return !created && created.Error() == ErrorCode::InvalidArgument &&
               scene.Subsystem().InfoCount() == terrains && OpsWarned(scene.logs, reason);
    };
    const Name grass = scene.fixture.Intern("Grass");
    const Name rock = scene.fixture.Intern("Rock");
    CHECK(refused({.name = grass, .layerInfo = OpsGrass},
                  {.name = rock, .layerInfo = OpsRock, .weights = weights.Mid(1)},
                  "Cannot create a terrain: paint layer 1 has 63 weights"));
    CHECK(refused({.name = grass, .weights = weights}, {.name = rock, .layerInfo = OpsRock},
                  "Cannot create a terrain: a paint layer has weights but no layer info"));
    CHECK(refused({.name = grass, .layerInfo = OpsRock, .weights = weights},
                  {.name = rock, .layerInfo = OpsRock, .weights = weights},
                  "Cannot create a terrain: two paint layers with weights share a layer info"));
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_paint_world::weight_transfer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
