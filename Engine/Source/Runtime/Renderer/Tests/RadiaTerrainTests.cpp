#include "RadiaTestScene.h"
#include "RendererTestInstances.h"
#include "TerrainFieldTestBench.h"
#include "TerrainFieldTestDesc.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RadiaCaptureDraws.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RadiaSceneTables.h>
#include <Renderer/RadiaTerrain.h>
#include <Shared/RadiaSceneLayout.h>
#include <TestSupport/Test.h>

// 지형의 Radia 카드 시험이다(Docs/Design/Renderer 37.5s절 4): 거리장의 지형에서 카드 후보를 모으고,
// 위를 보는 카드 한 장을 놓고, 가장 고운 LOD로 찍는다.
using namespace rocks;
using namespace rocks::render;

namespace radia_terrain_tests_file {

using renderer_test::InstanceAddOf;
using renderer_test::RadiaBench;
using renderer_test::TranslationOf;
using terrain_field_test::DescAt;
using terrain_field_test::FieldBench;
using terrain_field_test::TerrainId;

constexpr double QuadSize = terrain_field_test::QuadSize;
constexpr double HalfSize = terrain_field_test::ComponentSize / 2.0;
constexpr double HeightExtent = terrain_field_test::HeightExtent;

// 거리장 목록을 거치지 않은 지형 후보다.
RadiaTerrain TerrainOf(uint32 row, int32 gridX) noexcept {
    const TerrainRenderDesc desc = DescAt(gridX, {});
    RadiaTerrain terrain;
    terrain.row = row;
    terrain.gpuRow = 40 + row;
    terrain.localToWorld = desc.localToWorld;
    terrain.localBounds = desc.localBounds;
    terrain.bounds = Box<double>(desc.bounds.origin - desc.bounds.boxExtent,
                                 desc.bounds.origin + desc.bounds.boxExtent);
    terrain.contentStamp = 7;
    return terrain;
}

bool Update(RadiaBench& bench, Span<const RadiaTerrain> terrains) noexcept {
    if (!bench.ApplyScene()) {
        return false;
    }

    RadiaSceneInput input = bench.Input();
    input.terrains = terrains;
    return bench.radia.Update(bench.scene, bench.table, input).IsOk();
}

bool Settle(RadiaBench& bench, Span<const RadiaTerrain> terrains) noexcept {
    for (uint32 step = 0; step < 64; ++step) {
        if (!Update(bench, terrains)) {
            return false;
        }

        if (bench.radia.SurfaceCache().Captures().IsEmpty()) {
            return true;
        }
    }

    return false;
}

bool IsNear(double value, double expected) noexcept {
    return math::Abs(value - expected) <= 0.01;
}

TEST(RadiaTerrain_FollowsTheDistanceFieldList) {
    FieldBench bench;
    REQUIRE(bench.ready);
    Array<RadiaTerrain> terrains(bench.allocator);
    REQUIRE(bench.Add(0, DescAt(0, bench.ReadyTexture())));
    REQUIRE(bench.Add(1, DescAt(1, bench.Texture())));
    // 준비를 아는 것은 다음 프레임이다.
    REQUIRE(bench.Frame() && bench.Frame());
    REQUIRE(BuildRadiaTerrains(bench.field, bench.table, bench.materials.table, terrains));
    REQUIRE(terrains.Size() == 1);
    CHECK(terrains[0].row == 0 && terrains[0].gpuRow == bench.table.GpuRow(0));
    CHECK(!terrains[0].mirrored && !terrains[0].waiting);
    CHECK(terrains[0].bounds.min.z == -HeightExtent && terrains[0].bounds.max.z == HeightExtent);
    CHECK(terrains[0].castShadow == bench.table.Desc(0).castShadow);

    // 내용이 바뀌면 값이 달라지고, 그대로면 같다.
    const uint64 stamp = terrains[0].contentStamp;
    REQUIRE(bench.Frame());
    REQUIRE(BuildRadiaTerrains(bench.field, bench.table, bench.materials.table, terrains));
    REQUIRE(terrains.Size() == 1 && terrains[0].contentStamp == stamp);
    REQUIRE(bench.Replace(0, DescAt(0, bench.ReadyTexture())));
    REQUIRE(bench.Frame() && bench.Frame());
    REQUIRE(BuildRadiaTerrains(bench.field, bench.table, bench.materials.table, terrains));
    REQUIRE(terrains.Size() == 1);
    CHECK(terrains[0].contentStamp != stamp);
}

// 카드는 간접 조명 설정만 따른다. 거리장에서 뺀 지형도 카드를 둔다(RDD168).
TEST(RadiaTerrain_CardFollowsTheIndirectLightingSetting) {
    FieldBench bench;
    REQUIRE(bench.ready);
    Array<RadiaTerrain> terrains(bench.allocator);
    const RenderTextureRef heightmap = bench.ReadyTexture();
    TerrainRenderDesc fieldOnly = DescAt(0, heightmap);
    fieldOnly.affectDynamicIndirectLighting = false;
    TerrainRenderDesc cardOnly = DescAt(1, heightmap);
    cardOnly.affectDistanceFieldLighting = false;
    REQUIRE(bench.Add(0, fieldOnly) && bench.Add(1, cardOnly));
    REQUIRE(bench.Frame() && bench.Frame());
    REQUIRE(bench.field.Entries().Size() == 2);
    REQUIRE(BuildRadiaTerrains(bench.field, bench.table, bench.materials.table, terrains));
    REQUIRE(terrains.Size() == 1);
    CHECK(terrains[0].row == 1);
}

TEST(RadiaTerrain_PlacesOneCardFromAbove) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    const RadiaTerrain terrains[] = {TerrainOf(3, 0)};
    REQUIRE(Update(bench, terrains));
    const uint32 index = bench.radia.MeshCardsOfTerrain(3);
    REQUIRE(index != NoRadiaMeshCards);
    // 장면 행과 지형 행은 따로 센다.
    CHECK(bench.radia.MeshCardsOf(3) == NoRadiaMeshCards);
    const RadiaMeshCards& placed = bench.radia.MeshCards(index);
    REQUIRE(placed.terrain && placed.cardCount == 1);
    CHECK(placed.instance.row == 3 && placed.terrainGpuRow == 43);
    const RadiaCard& card = bench.radia.Card(placed.firstCard);
    const double margin = static_cast<double>(bench.settings.terrainMargin);
    CHECK(IsNear(card.axisZ.x, 0.0) && IsNear(card.axisZ.y, 0.0) && IsNear(card.axisZ.z, 1.0));
    CHECK(IsNear(card.origin.x, HalfSize) && IsNear(card.origin.y, HalfSize));
    CHECK(IsNear(card.halfExtent.x, HalfSize + margin) &&
          IsNear(card.halfExtent.y, HalfSize + margin) &&
          IsNear(card.halfExtent.z, HeightExtent + margin));
    CHECK(bench.radia.CapturesTerrain());
    REQUIRE(Settle(bench, terrains));
    CHECK(!bench.radia.CapturesTerrain());
}

TEST(RadiaTerrain_KeepsMovesAndRemovesTheCard) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    RadiaTerrain terrains[] = {TerrainOf(0, 0), TerrainOf(1, 1)};
    REQUIRE(Settle(bench, terrains));
    const uint32 first = bench.radia.MeshCardsOfTerrain(0);
    const uint32 second = bench.radia.MeshCardsOfTerrain(1);
    REQUIRE(first != NoRadiaMeshCards && second != NoRadiaMeshCards && first != second);

    // 옮기면 같은 카드가 따라간다.
    const Vec3d before = bench.radia.Card(bench.radia.MeshCards(second).firstCard).origin;
    const Vec3d offset(0.0, 300.0, 50.0);
    terrains[1].localToWorld = terrains[1].localToWorld * Mat4d::Translation(offset);
    terrains[1].bounds.min = terrains[1].bounds.min + offset;
    terrains[1].bounds.max = terrains[1].bounds.max + offset;
    REQUIRE(Update(bench, terrains));
    REQUIRE(bench.radia.MeshCardsOfTerrain(1) == second);
    const Vec3d after = bench.radia.Card(bench.radia.MeshCards(second).firstCard).origin;
    CHECK((after - before - offset).Length() < 0.01);
    CHECK(!bench.radia.CapturesTerrain());

    // 내용이 바뀌면 다시 찍는다.
    terrains[0].contentStamp = 8;
    bool captured = false;
    for (uint32 step = 0; step < 4 && !captured; ++step) {
        REQUIRE(Update(bench, terrains));
        captured = bench.radia.CapturesTerrain();
    }

    CHECK(captured);

    // 높이 범위가 바뀌면 카드의 상자가 달라진다.
    terrains[0].localBounds.extent.z *= 2.0;
    REQUIRE(Settle(bench, terrains));
    const uint32 grown = bench.radia.MeshCardsOfTerrain(0);
    REQUIRE(grown != NoRadiaMeshCards);
    CHECK(bench.radia.Card(bench.radia.MeshCards(grown).firstCard).halfExtent.z >
          1.9f * static_cast<float>(HeightExtent));

    // 목록에서 빠진 지형은 카드도 빠진다.
    REQUIRE(Update(bench, Span<const RadiaTerrain>(terrains + 1, 1)));
    CHECK(bench.radia.MeshCardsOfTerrain(0) == NoRadiaMeshCards);
    CHECK(bench.radia.MeshCardsOfTerrain(1) == second);
    REQUIRE(Update(bench, {}));
    CHECK(bench.radia.MeshCardsOfTerrain(1) == NoRadiaMeshCards);
}

TEST(RadiaTerrain_SkipsWhatHasNoUsableCard) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    RadiaTerrain tiny = TerrainOf(0, 0);
    Mat4d scaled = tiny.localToWorld;
    scaled.m[0] = scaled.m[5] = scaled.m[10] = 0.1;
    tiny.localToWorld = scaled;
    RadiaTerrain sheared = TerrainOf(1, 1);
    sheared.localToWorld.m[1] = QuadSize;
    const RadiaTerrain terrains[] = {tiny, sheared};
    REQUIRE(Update(bench, terrains));
    CHECK(bench.radia.MeshCardsOfTerrain(0) == NoRadiaMeshCards);
    CHECK(bench.radia.MeshCardsOfTerrain(1) == NoRadiaMeshCards);
}

// 표의 비트와 GPU 행, 메시 뒤에 오는 그리기 묶음이다.
TEST(RadiaTerrain_WritesTheTablesAndTheDraws) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    GpuSceneDesc gpuDesc;
    gpuDesc.capacity = 64;
    gpuDesc.frameSlots = 2;
    GpuScene gpuScene(bench.allocator, gpuDesc);
    // 지형 표는 heightmap이 없는 지형을 받지 않는다. 이 시험은 표본하지 않으므로 아무 handle이나
    // 준다.
    const RenderTextureRef heightmap{SlotHandle{9, 1}};
    const RenderTerrainAdd adds[] = {{TerrainId(0), DescAt(0, heightmap)}};
    SceneChangeList changes;
    changes.terrainAdds = adds;
    REQUIRE(bench.scene.Terrains().Reserve(changes));
    bench.scene.Terrains().Apply(changes, bench.materials.table, gpuScene);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(100.0))));
    REQUIRE(gpuScene.Update(bench.scene, bench.meshes, bench.frame));
    RadiaTerrain terrains[] = {TerrainOf(0, 0)};
    terrains[0].gpuRow = bench.scene.Terrains().GpuRow(0);
    REQUIRE(Update(bench, terrains));
    const uint32 index = bench.radia.MeshCardsOfTerrain(0);
    REQUIRE(index != NoRadiaMeshCards && bench.radia.CapturesTerrain());

    RadiaSceneTables tables(bench.allocator);
    REQUIRE(tables.Update(bench.radia, gpuScene));
    const RadiaMeshCards& placed = bench.radia.MeshCards(index);
    const RadiaMeshCards& mesh = bench.radia.MeshCards(bench.radia.MeshCardsOf(0));
    const auto hasBit = [&](Span<const shader::ShaderUint4> rows, usize first, usize count,
                            uint32 bit) noexcept {
        bool found = false;
        for (usize word = first; word < first + count; ++word) {
            const shader::ShaderUint4& value = rows[word];
            found = found || ((value.x | value.y | value.z | value.w) & bit) == bit;
        }

        return found;
    };
    CHECK(hasBit(tables.MeshCards(), usize{index} * RadiaMeshCardsUint4Count,
                 RadiaMeshCardsUint4Count, RadiaMeshCardsHeightfield));
    CHECK(tables.Instances()[terrains[0].gpuRow] == index);

    // 지형 목록에는 메시가 들지 않는다.
    REQUIRE(tables.Heightfields().Size() == RadiaHeightfieldUints);
    CHECK(tables.Heightfields()[RadiaHeightfieldCard] ==
          (RadiaHeightfieldEntry | RadiaHeightfieldCastShadow | placed.firstCard));
    CHECK(tables.Heightfields()[RadiaHeightfieldRow] == terrains[0].gpuRow);

    // 재질 표나 LOD 블록이 없으면 다음 프레임에 다시 찍는다.
    RadiaCaptureDraws draws(bench.allocator);
    REQUIRE(BuildRadiaCaptureDraws(bench.radia, bench.scene, gpuScene, nullptr, bench.allocator,
                                   draws));
    REQUIRE(draws.rows.Size() >= 1 && draws.rows.Last().terrain);
    CHECK(draws.rows.Last().pending && draws.rows.Last().batchCount == 0);

    const RadiaCaptureTerrain terrain{&bench.materials.table, 5};
    REQUIRE(BuildRadiaCaptureDraws(bench.radia, bench.scene, gpuScene, nullptr, bench.allocator,
                                   draws, RadiaMaxPolytePages, terrain));
    const RadiaCaptureRow& row = draws.rows.Last();
    REQUIRE(row.terrain && !row.pending && row.batchCount == 1);
    const InstanceBatch& batch = draws.batches[row.firstBatch];
    CHECK(batch.pass == MeshPass::RadiaCardCapture && batch.terrainRow == 0 &&
          batch.terrainLod == 0 && batch.terrainLodBlock == 5);
    CHECK(draws.indices[batch.offset] == terrains[0].gpuRow);
    for (usize number = 0; number + 1 < draws.rows.Size(); ++number) {
        CHECK(!draws.rows[number].terrain);
    }

    CHECK(!mesh.terrain && placed.terrain);

    // 그림자를 끄면 다음 갱신에 따라온다. 그 갱신은 찍은 카드를 다시 찍지 않는다.
    terrains[0].castShadow = false;
    REQUIRE(Update(bench, terrains));
    REQUIRE(tables.Update(bench.radia, gpuScene));
    REQUIRE(tables.Heightfields().Size() == RadiaHeightfieldUints);
    CHECK(tables.Heightfields()[RadiaHeightfieldCard] ==
          (RadiaHeightfieldEntry | placed.firstCard));
    CHECK(!bench.radia.CapturesTerrain());
    bench.scene.Terrains().Clear(bench.materials.table);
}

} // namespace radia_terrain_tests_file
