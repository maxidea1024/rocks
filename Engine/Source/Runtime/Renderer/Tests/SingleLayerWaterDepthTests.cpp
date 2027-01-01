#include "RendererTestMaterials.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/SingleLayerWaterDepth.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 물 묶음을 깊이 묶음으로 바꾸는 규칙의 시험이다(Docs/Design/VirtualShadows 8.5절).
using namespace rocks;

namespace single_layer_water_depth_tests_file {

using namespace rocks::render;

constexpr RenderMaterialId Id(uint32 index) noexcept {
    return RenderMaterialId{SlotHandle{index, 1}};
}

constexpr RenderMaterialId Plain = Id(0);
constexpr RenderMaterialId Waves = Id(1);
constexpr RenderMaterialId Masked = Id(2);
constexpr RenderMaterialId Pushed = Id(3);
constexpr RenderMaterialId Missing = Id(9);

renderer_test::TestMaterialOptions Water() noexcept {
    renderer_test::TestMaterialOptions options;
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    return options;
}

// 물 머티리얼 넷이다: 그냥 물, 물결(WPO), 마스크, 화소 깊이 이동.
struct Bench {
    Bench() noexcept
        : plain(allocator, Water()), waves(allocator, With(true, false, false)),
          masked(allocator, With(false, true, false)), pushed(allocator, With(false, false, true)),
          table(allocator) {
        table.SetContext(&context.context);
        ready = plain.ready && waves.ready && masked.ready && pushed.ready &&
                table.Add(Plain, plain.Desc()) && table.Add(Waves, waves.Desc()) &&
                table.Add(Masked, masked.Desc()) && table.Add(Pushed, pushed.Desc());
    }

    static renderer_test::TestMaterialOptions With(bool wpo, bool mask, bool pdo) noexcept {
        renderer_test::TestMaterialOptions options = Water();
        options.usesWpo = wpo;
        options.usesOpacityMask = mask;
        options.blendMode = mask ? BlendMode::Masked : BlendMode::Opaque;
        options.usesPdo = pdo;
        return options;
    }

    SystemAllocator allocator;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial plain;
    renderer_test::TestMaterial waves;
    renderer_test::TestMaterial masked;
    renderer_test::TestMaterial pushed;
    RenderMaterialTable table;
    bool ready = false;
};

InstanceBatch Batch(RenderMaterialId material, uint32 offset) noexcept {
    InstanceBatch batch;
    batch.pass = MeshPass::SingleLayerWater;
    batch.mesh = RenderMeshId{SlotHandle{5, 1}};
    batch.cull = graphics::CullMode::None;
    batch.material = material;
    batch.section = 2;
    batch.offset = offset;
    batch.count = 3;
    batch.alphaHoldout = true;
    batch.lightmapAtlas = RenderLightmapAtlasId{SlotHandle{1, 1}};
    batch.lightmapTexCoordPair = 1;
    return batch;
}

TEST(WaterDepthBatches_ChooseTheShader) {
    Bench bench;
    REQUIRE(bench.ready);
    InstanceBatch skinned = Batch(Plain, 40);
    skinned.skinRow = 7;
    InstanceBatch spline = Batch(Plain, 50);
    spline.splineMesh = true;
    const InstanceBatch water[] = {Batch(Plain, 0),   Batch(Waves, 10), Batch(Masked, 20),
                                   Batch(Pushed, 30), skinned,          spline,
                                   Batch(Missing, 60)};
    Array<InstanceBatch> engine(bench.allocator);
    Array<InstanceBatch> material(bench.allocator);
    // 이미 든 것 뒤에 더한다.
    REQUIRE(engine.TryPushBack(InstanceBatch{}));
    REQUIRE(AppendWaterDepthBatches(bench.table, water, engine, material));

    // 정점과 구멍을 머티리얼이 정하지 않는 물은 위치만 읽는다.
    REQUIRE(engine.Size() == 4);
    CHECK(engine[1].offset == 0 && engine[2].offset == 40 && engine[3].offset == 50);
    CHECK(engine[2].skinRow == 7 && engine[3].splineMesh);
    for (usize index = 1; index < engine.Size(); ++index) {
        CHECK(engine[index].material.IsNull());
    }

    REQUIRE(material.Size() == 3);
    CHECK(material[0].material == Waves && material[0].offset == 10);
    CHECK(material[1].material == Masked && material[1].offset == 20);
    CHECK(material[2].material == Pushed && material[2].offset == 30);

    // 그리는 메시와 인스턴스는 물 묶음의 것이다.
    for (const InstanceBatch& batch : material) {
        CHECK(batch.pass == MeshPass::CustomDepth && batch.mesh == water[0].mesh);
        CHECK(batch.cull == graphics::CullMode::None && batch.section == 2 && batch.count == 3);
        CHECK(!batch.alphaHoldout && batch.lightmapAtlas.IsNull());
        CHECK(batch.lightmapTexCoordPair == 0);
        CHECK(batch.customStencilValue == 0);
    }
}

TEST(WaterDepthBatches_TerrainAndParticles) {
    Bench bench;
    REQUIRE(bench.ready);
    InstanceBatch terrain = Batch(Plain, 0);
    terrain.mesh = {};
    terrain.terrainRow = 4;
    terrain.terrainLod = 2;
    terrain.terrainLodBlock = 1;
    InstanceBatch wavyTerrain = terrain;
    wavyTerrain.material = Waves;
    InstanceBatch particles = Batch(Plain, 0);
    particles.mesh = {};
    particles.section = NoBatchSection;
    particles.particleDraw = 6;
    const InstanceBatch water[] = {terrain, wavyTerrain, particles};
    Array<InstanceBatch> engine(bench.allocator);
    Array<InstanceBatch> material(bench.allocator);
    REQUIRE(AppendWaterDepthBatches(bench.table, water, engine, material));
    CHECK(engine.IsEmpty());
    REQUIRE(material.Size() == 3);
    // 지형은 엔진 셰이더로 그려도 머티리얼 목록에 있다(지형 기록이 만든다).
    CHECK(material[0].terrainRow == 4 && material[0].material.IsNull());
    CHECK(material[0].terrainLod == 2 && material[0].terrainLodBlock == 1);
    CHECK(material[1].terrainRow == 4 && material[1].material == Waves);
    // 입자의 정점은 머티리얼의 셰이더가 만든다.
    CHECK(material[2].particleDraw == 6 && material[2].material == Plain);
}

TEST(WaterDepthBatches_ReportsFailedAllocations) {
    Bench bench;
    REQUIRE(bench.ready);
    const InstanceBatch water[] = {Batch(Plain, 0), Batch(Waves, 10)};
    for (uint32 attempt = 1; attempt <= 2; ++attempt) {
        test::NFailAllocator failing(bench.allocator);
        Array<InstanceBatch> engine(failing);
        Array<InstanceBatch> material(failing);
        failing.FailOnAttempt(attempt);
        const auto failed = AppendWaterDepthBatches(bench.table, water, engine, material);
        failing.DisableFailure();
        CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
        engine.Clear();
        material.Clear();
        CHECK(AppendWaterDepthBatches(bench.table, water, engine, material));
        CHECK(engine.Size() == 1 && material.Size() == 1);
    }
}

} // namespace single_layer_water_depth_tests_file
