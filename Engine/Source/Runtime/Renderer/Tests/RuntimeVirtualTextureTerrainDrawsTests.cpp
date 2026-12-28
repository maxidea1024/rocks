#include "RuntimeVirtualTextureDrawsBench.h"
#include "TerrainDrawBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/RenderTerrainVirtualTextures.h>
#include <Renderer/TerrainVirtualTexture.h>
#include <Shared/TerrainRecordLayout.h>
#include <TestSupport/Test.h>

// 페이지에 그릴 지형 component와 LOD, 순서, 기다림을 고르는 시험이다(Docs/Design/VirtualTexture
// 6.4절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::renderer_test;

namespace runtime_virtual_texture_terrain_draws_tests_file {

using namespace virtual_texture_draws_bench;
using terrain_draw_bench::MaxLod;
using terrain_draw_bench::Terrain;

using TerrainHeight = RenderTerrainVirtualTextureHeight;

constexpr VirtualTexturePage NearPage{0, 0, 0};
constexpr VirtualTexturePage WholePage{2, 0, 0};

// DrawsBench의 볼륨에 지형을 더한다. component는 한 변이 126 cm다. 높이를 뺀 지름이 178 cm라 크기의
// 비가 level마다 0.84, 0.42, 0.21이고 원하는 LOD는 1, 2, 3이다.
struct TerrainBench : DrawsBench {
    explicit TerrainBench(bool twoSided = false, uint32 maxRows = 4096) noexcept
        : DrawsBench(twoSided, maxRows) {
        auto reserved = handles.Reserve(RenderResourceKind::Texture);
        ready = ready && reserved.IsOk();
        heightmap = reserved ? reserved.Value() : RenderHandle{};
    }

    // 왼쪽 앞 모서리가 (x, y)인 component다. heightmap은 아직 올라오지 않았다.
    TerrainRenderDesc PaintedAt(double x, double y) const noexcept {
        TerrainRenderDesc desc = terrain_draw_bench::TerrainAt(x, y);
        desc.heightmap = RenderTextureRef{heightmap.slot};
        desc.materials = PaintedMaterials;
        desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&PaintedTexture, 1);
        desc.virtualTextureNumLods = TerrainMaxVirtualTextureLods;
        return desc;
    }

    bool FinishHeightmap() noexcept {
        return handles.BindTexture(heightmap, graphics::TextureHandle{SlotHandle{1, 1}}).IsOk();
    }

    bool ApplyTerrains(const SceneChangeList& changes) noexcept {
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame)) {
            return false;
        }

        scene.ApplyTerrains(changes, materials, gpu);
        scene.CollectVirtualTextureDamage(materials.table);
        if (!gpu.Update(scene, meshes, frame)) {
            return false;
        }

        Upload();
        return true;
    }

    bool AddTerrain(uint32 index, const TerrainRenderDesc& desc) noexcept {
        const RenderTerrainAdd add{Terrain(index), desc};
        SceneChangeList changes;
        changes.terrainAdds = Span<const RenderTerrainAdd>(&add, 1);
        return ApplyTerrains(changes) && scene.Terrains().Find(add.id) != nullptr;
    }

    // page가 그리는 지형 하나의 묶음이다. 하나가 아니면 멈춘다.
    InstanceBatch OnlyBatch(const VirtualTexturePage& page) noexcept {
        const Span<const InstanceBatch> batches = Page(page);
        if (batches.Size() != 1 || draws.pages[0].waitCount != 0) {
            platform::Fatal("Test page does not draw exactly one batch");
        }

        return batches[0];
    }

    // page에 그리는 것이 없고 빠진 것이 expected 하나인가다.
    bool Waits(const VirtualTexturePage& page, const RuntimeVirtualTextureWait& expected) noexcept {
        return Page(page).IsEmpty() && draws.pages[0].waitCount == 1 &&
               draws.waits[draws.pages[0].firstWait] == expected;
    }

    // page에 그리는 것도 빠진 것도 없는가다.
    bool IsEmpty(const VirtualTexturePage& page) noexcept {
        return Page(page).IsEmpty() && draws.pages[0].waitCount == 0;
    }

    RenderHandle heightmap;
};

// 게임은 LOD를 고정하면 마지막 LOD도 그것으로 보낸다.
void ForceLod(TerrainRenderDesc& desc, int32 lod) noexcept {
    if (lod == NoTerrainForcedLod) {
        return;
    }

    desc.forcedLod = lod;
    desc.lastLodIndex = lod;
    desc.lodToMaterial = desc.lodToMaterial.Slice(0, static_cast<usize>(lod) + 1);
}

TEST(RuntimeVirtualTextureDraws_TerrainDrawsOneFixedGrid) {
    TerrainBench bench;
    REQUIRE(bench.ready && bench.FinishHeightmap());
    REQUIRE(bench.AddTerrain(3, bench.PaintedAt(100.0, 100.0)));
    const InstanceBatch batch = bench.OnlyBatch(NearPage);
    CHECK(batch.pass == MeshPass::RuntimeVirtualTexture && batch.terrainRow == 3 &&
          batch.terrainLod == 1 && batch.terrainHeight == TerrainHeight::Mesh);
    CHECK(batch.material == PaintedMaterial && batch.cull == graphics::CullMode::Back &&
          batch.count == 1);
    // 인스턴스 목록은 쓰지 않는다.
    CHECK(bench.draws.indices.IsEmpty() && bench.draws.undrawn == 0);
    CHECK(bench.IsEmpty(VirtualTexturePage{0, 3, 3}));
    // 다른 가상 텍스처에는 그리지 않는다.
    bench.surface.texture = OtherTexture;
    CHECK(bench.IsEmpty(NearPage));
}

TEST(RuntimeVirtualTextureDraws_TerrainChoosesLodByPage) {
    struct Case {
        int8 lodBias;
        uint8 numLods;
        int32 forcedLod;
        uint32 lods[3];
    };
    const Case cases[] = {
        {0, 7, NoTerrainForcedLod, {1, 2, 3}}, {-2, 7, NoTerrainForcedLod, {0, 0, 1}},
        {3, 7, NoTerrainForcedLod, {4, 5, 5}}, {0, 3, NoTerrainForcedLod, {2, 2, 3}},
        {0, 0, NoTerrainForcedLod, {5, 5, 5}}, {0, 7, 4, {4, 4, 4}},
    };
    for (const Case& expected : cases) {
        TerrainBench bench;
        REQUIRE(bench.ready && bench.FinishHeightmap());
        TerrainRenderDesc desc = bench.PaintedAt(100.0, 100.0);
        desc.virtualTexture.lodBias = expected.lodBias;
        desc.virtualTextureNumLods = expected.numLods;
        ForceLod(desc, expected.forcedLod);
        REQUIRE(bench.AddTerrain(0, desc));
        for (uint32 level = 0; level < 3; ++level) {
            CHECK(bench.OnlyBatch(VirtualTexturePage{level, 0, 0}).terrainLod ==
                  expected.lods[level]);
        }
    }
}

// 높이를 고쳐 bounds가 커져도 LOD와 순서가 그대로다.
TEST(RuntimeVirtualTextureDraws_TerrainLodIgnoresHeight) {
    TerrainBench bench;
    REQUIRE(bench.ready && bench.FinishHeightmap());
    TerrainRenderDesc tall = bench.PaintedAt(0.0, 100.0);
    tall.localBounds.extent.z = 800.0;
    tall.bounds.boxExtent.z = 800.0;
    tall.localBounds.sphereRadius = 900.0;
    tall.bounds.sphereRadius = 900.0;
    tall.bounds.origin.z = 400.0;
    REQUIRE(bench.AddTerrain(0, bench.PaintedAt(200.0, 100.0)) && bench.AddTerrain(1, tall));
    const Span<const InstanceBatch> page = bench.Page(NearPage);
    REQUIRE(page.Size() == 2);
    CHECK(page[0].terrainRow == 1 && page[1].terrainRow == 0);
    CHECK(page[0].terrainLod == 1 && page[1].terrainLod == 1);
}

TEST(RuntimeVirtualTextureDraws_TerrainLiesUnderMeshes) {
    TerrainBench bench;
    REQUIRE(bench.ready && bench.FinishHeightmap());
    TerrainRenderDesc high = bench.PaintedAt(200.0, 100.0);
    high.translucencySortPriority = 1;
    REQUIRE(bench.AddTerrain(0, bench.PaintedAt(0.0, 100.0)) && bench.AddTerrain(1, high));
    // 지형보다 아래에 있는 물체와 우선순위가 지형보다 낮은 물체다.
    RenderInstanceAdd adds[] = {bench.Painted(0, Vec3d(100.0, 150.0, -50.0)),
                                bench.Painted(1, Vec3d(110.0, 150.0, 0.0))};
    adds[1].desc.translucencySortPriority = -1;
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.ApplyTerrains(changes));
    const Span<const InstanceBatch> page = bench.Page(NearPage);
    REQUIRE(page.Size() == 4);
    CHECK(page[0].terrainRow == NoTerrainRow && page[1].terrainRow == 0 &&
          page[2].terrainRow == NoTerrainRow && page[3].terrainRow == 1);
    CHECK(bench.draws.indices.Size() == 2 && bench.IsRow(0, 1) && bench.IsRow(1, 0));
    CHECK(page[0].offset == 0 && page[2].offset == 1);
}

TEST(RuntimeVirtualTextureDraws_TerrainReadsHeightPerPixel) {
    for (const TerrainHeight height :
         {TerrainHeight::PixelBilinear, TerrainHeight::PixelTriangle}) {
        TerrainBench bench;
        REQUIRE(bench.ready && bench.FinishHeightmap());
        TerrainRenderDesc desc = bench.PaintedAt(100.0, 100.0);
        desc.virtualTextureHeight = height;
        REQUIRE(bench.AddTerrain(0, desc));
        const InstanceBatch flat = bench.OnlyBatch(NearPage);
        CHECK(flat.terrainHeight == height && flat.terrainLod == uint32{MaxLod});
        // 기울인 볼륨에서는 높이에 따라 화면의 자리가 달라 메시로 그린다.
        bench.surface.shape.localToWorld.rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.01);
        const InstanceBatch tilted = bench.OnlyBatch(NearPage);
        CHECK(tilted.terrainHeight == TerrainHeight::Mesh && tilted.terrainLod == 1);
    }
}

TEST(RuntimeVirtualTextureDraws_TerrainFixedLodWord) {
    CHECK(PackTerrainFixedLod(0, TerrainHeight::Mesh) == 0 &&
          PackTerrainFixedLod(TerrainFixedLodMask, TerrainHeight::Mesh) == TerrainFixedLodMask);
    CHECK(PackTerrainFixedLod(5, TerrainHeight::PixelBilinear) ==
          (5u | TerrainFixedLodPixelBilinear));
    CHECK(PackTerrainFixedLod(5, TerrainHeight::PixelTriangle) ==
          (5u | TerrainFixedLodPixelTriangle));
    CHECK((TerrainFixedLodMask & TerrainFixedLodPixelBilinear) == 0 &&
          (TerrainFixedLodMask & TerrainFixedLodPixelTriangle) == 0 &&
          (TerrainFixedLodPixelBilinear & TerrainFixedLodPixelTriangle) == 0);
}

TEST(RuntimeVirtualTextureDraws_TerrainFacesFollowMirrors) {
    for (const bool isTwoSided : {false, true}) {
        for (const bool isMirrored : {false, true}) {
            TerrainBench bench(isTwoSided);
            REQUIRE(bench.ready && bench.FinishHeightmap());
            TerrainRenderDesc desc = bench.PaintedAt(100.0, 100.0);
            if (isMirrored) {
                desc.localToWorld = Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) *
                                    Mat4d::Translation(Vec3d(226.0, 100.0, 0.0));
            }

            REQUIRE(bench.AddTerrain(0, desc));
            const auto cull = [&](bool isFront) noexcept {
                const graphics::CullMode expected = isTwoSided ? graphics::CullMode::None
                                                    : isFront  ? graphics::CullMode::Front
                                                               : graphics::CullMode::Back;
                return bench.OnlyBatch(WholePage).cull == expected;
            };
            CHECK(cull(isMirrored));
            bench.surface.shape.localToWorld.translation.x = 1600.0;
            bench.surface.shape.localToWorld.scale.x = -1600.0;
            CHECK(cull(!isMirrored));
        }
    }
}

// 화면은 heightmap이 오기 전에 검은 heightmap으로 그리지만 페이지는 기다린다.
TEST(RuntimeVirtualTextureDraws_TerrainWaitsForItsHeightmap) {
    for (const bool isLoaded : {true, false}) {
        TerrainBench bench;
        REQUIRE(bench.ready && bench.AddTerrain(0, bench.PaintedAt(100.0, 100.0)));
        CHECK(bench.Waits(NearPage, RuntimeVirtualTextureWait::ForTexture(
                                        RenderTextureRef{bench.heightmap.slot})));
        if (isLoaded) {
            REQUIRE(bench.FinishHeightmap());
            CHECK(bench.OnlyBatch(NearPage).terrainRow == 0);
        } else {
            REQUIRE(bench.handles.MarkFailed(bench.heightmap, ErrorCode::NotFound));
            CHECK(bench.IsEmpty(NearPage));
        }
    }
}

TEST(RuntimeVirtualTextureDraws_TerrainWaitsForAGpuRow) {
    TerrainBench bench(false, 1);
    REQUIRE(bench.ready && bench.FinishHeightmap());
    REQUIRE(bench.AddTerrain(0, bench.PaintedAt(0.0, 100.0)) &&
            bench.AddTerrain(1, bench.PaintedAt(200.0, 100.0)));
    REQUIRE(bench.scene.Terrains().GpuRow(1) == NoTerrainGpuRow);
    const Span<const InstanceBatch> page = bench.Page(NearPage);
    REQUIRE(page.Size() == 1);
    CHECK(page[0].terrainRow == 0 && bench.draws.pages[0].waitCount == 1 &&
          bench.draws.waits[0] == RuntimeVirtualTextureWait{});
}

TEST(RuntimeVirtualTextureDraws_TerrainUsesOneMaterial) {
    static const RenderMaterialId Materials[2] = {DrawMaterialId, PaintedMaterial};
    static const uint8 FirstIsPlain[MaxLod + 1] = {0, 1, 1, 1, 1, 1};
    static const uint8 FirstIsPainted[MaxLod + 1] = {1, 0, 0, 0, 0, 0};
    for (const int32 forcedLod : {NoTerrainForcedLod, 2}) {
        TerrainBench bench;
        REQUIRE(bench.ready);
        TerrainRenderDesc plain = bench.PaintedAt(0.0, 100.0);
        plain.materials = Materials;
        plain.lodToMaterial = FirstIsPlain;
        TerrainRenderDesc painted = plain;
        painted.localToWorld = Mat4d::Translation(Vec3d(200.0, 100.0, 0.0));
        painted.bounds.origin.x += 200.0;
        painted.gridCoord.x += 1;
        painted.lodToMaterial = FirstIsPainted;
        ForceLod(plain, forcedLod);
        ForceLod(painted, forcedLod);
        REQUIRE(bench.AddTerrain(0, plain) && bench.AddTerrain(1, painted));
        // 낼 값이 없는 머티리얼의 지형은 heightmap도 기다리지 않는다.
        CHECK(bench.Page(NearPage).IsEmpty() && bench.draws.pages[0].waitCount == 1);
        REQUIRE(bench.FinishHeightmap());
        const InstanceBatch batch = bench.OnlyBatch(NearPage);
        CHECK(batch.terrainRow == (forcedLod == NoTerrainForcedLod ? 1u : 0u) &&
              batch.material == PaintedMaterial);
        bench.surface.shape.values.content = VirtualTextureContent::WorldHeight;
        CHECK(bench.IsEmpty(NearPage));
    }
}

TEST(RuntimeVirtualTextureDraws_TerrainWaitsForCompilingMaterial) {
    SystemAllocator materialAllocator;
    TestMaterialOptions options;
    options.engineDefaultMaterial = true;
    options.shaderSet = 0x5B;
    const TestMaterial engineDefault(materialAllocator, options);
    constexpr RenderMaterialId DefaultId{SlotHandle{2, 1}};
    TerrainBench bench;
    REQUIRE(bench.ready && engineDefault.ready && bench.FinishHeightmap());
    RenderMaterialTable& table = bench.materials.table;
    REQUIRE(table.Add(DefaultId, engineDefault.Desc()) && table.SetEngineDefault(DefaultId));
    REQUIRE(bench.AddTerrain(0, bench.PaintedAt(100.0, 100.0)));
    TestMaterialContext& context = bench.materials.context;
    context.completeBundle = table.Find(DefaultId)->bundleId;
    const auto judge = [&](MaterialBundleState bundle, MaterialBundleProvision provision) noexcept {
        context.bundle = bundle;
        context.provision = provision;
        table.SetContext(&context.context);
    };
    judge(MaterialBundleState::Incomplete, MaterialBundleProvision::Pending);
    CHECK(bench.Waits(NearPage, RuntimeVirtualTextureWait::ForMaterial(PaintedMaterial)));
    judge(MaterialBundleState::Incomplete, MaterialBundleProvision::Failed);
    CHECK(bench.OnlyBatch(NearPage).material == DefaultId);
    judge(MaterialBundleState::Complete, MaterialBundleProvision::Ready);
    CHECK(bench.OnlyBatch(NearPage).material == PaintedMaterial);
}

TEST(RuntimeVirtualTextureDraws_TerrainSkipsWhatIsNotDrawn) {
    TerrainBench bench;
    REQUIRE(bench.ready && bench.FinishHeightmap());
    TerrainRenderDesc desc = bench.PaintedAt(100.0, 100.0);
    desc.virtualTexture.cullMips = 1;
    REQUIRE(bench.AddTerrain(0, desc));
    CHECK(bench.OnlyBatch(NearPage).terrainRow == 0);
    // 가장 거친 level에서는 뺀다.
    CHECK(bench.IsEmpty(WholePage));
    // 지형 자료가 장치의 상한을 넘은 프레임이다.
    bench.scene.TerrainVirtualTextures().SetOverLimit(true);
    CHECK(bench.IsEmpty(NearPage));
    bench.scene.TerrainVirtualTextures().SetOverLimit(false);
    CHECK(bench.OnlyBatch(NearPage).terrainRow == 0);
}

} // namespace runtime_virtual_texture_terrain_draws_tests_file
