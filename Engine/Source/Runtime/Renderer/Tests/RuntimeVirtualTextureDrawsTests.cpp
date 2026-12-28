#include "InstanceGroupBench.h"
#include "SplineMeshBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <Renderer/RuntimeVirtualTextureDraws.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 페이지마다 그릴 물체와 LOD, 순서를 고르는 시험이다(Docs/Design/VirtualTexture 6.1–6.2절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::renderer_test;

namespace runtime_virtual_texture_draws_tests_file {

constexpr RenderVirtualTextureId PaintedTexture{AssetId{Guid{0x5244, 1}}};
constexpr RenderVirtualTextureId OtherTexture{AssetId{Guid{0x5244, 2}}};
constexpr RenderMaterialId PaintedMaterial{SlotHandle{1, 1}};
constexpr RenderMaterialId PaintedMaterials[1] = {PaintedMaterial};
constexpr RenderMeshId LodMeshes[3] = {
    RenderMeshId{SlotHandle{1, 1}}, RenderMeshId{SlotHandle{2, 1}}, RenderMeshId{SlotHandle{3, 1}}};
constexpr usize NoLimit = 4096;

// 가상 텍스처에 색을 내는 머티리얼이다. 장면보다 오래 산다.
struct PaintedMaterialSource {
    explicit PaintedMaterialSource(bool twoSided) noexcept
        : material(materialAllocator, Options(twoSided)) {
    }

    static TestMaterialOptions Options(bool twoSided) noexcept {
        TestMaterialOptions options;
        options.virtualTextureOutputs =
            material::VirtualTextureOutputBit(material::MaterialVirtualTextureOutput::BaseColor);
        options.twoSided = twoSided;
        return options;
    }

    SystemAllocator materialAllocator;
    TestMaterial material;
};

// 볼륨은 X와 Y가 [0, 1600], Z가 [−100, 900] cm이고 level 0이 4 × 4 타일이다. level 0의 페이지는 한
// 변이 400 cm, 테두리가 12.5 cm다. 메시의 상자는 원점에서 (1, 2, 3)만큼 떨어지고 반 크기가 (10, 20,
// 30), 경계 구의 반지름이 37.4 cm다(상자의 대각선이 메시의 40보다 짧다).
struct DrawsBench : PaintedMaterialSource, GroupBench {
    explicit DrawsBench(bool twoSided = false, uint32 maxRows = 4096,
                        uint32 growthRows = 4096) noexcept
        : PaintedMaterialSource(twoSided), GroupBench(maxRows, growthRows), draws(allocator) {
        surface.texture = PaintedTexture;
        surface.shape.values.content = VirtualTextureContent::BaseColor;
        surface.shape.localToWorld.translation = Vec3d(0.0, 0.0, -100.0);
        surface.shape.localToWorld.scale = Vec3d(1600.0, 1600.0, 1000.0);
        surface.shape.layout.pool.tileSize = 128;
        surface.shape.layout.pool.border = 4;
        surface.shape.tiles = IntVec2(4, 4);
        surface.shape.maxLevel = 2;
        ready =
            ready && material.ready && materials.table.Add(PaintedMaterial, material.Desc()).IsOk();
        for (const RenderMeshId id : LodMeshes) {
            ready = ready && meshes.Add(id, mesh).IsOk();
        }
    }

    RenderInstanceAdd
    Painted(uint32 index, const Vec3d& position,
            RenderInstanceKind kind = RenderInstanceKind::StaticMesh) const noexcept {
        RenderInstanceAdd add{GroupId(index), Desc(Mat4d::Translation(position), kind)};
        add.desc.sectionMaterials = PaintedMaterials;
        add.desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&PaintedTexture, 1);
        return add;
    }

    bool AddAll(Span<const RenderInstanceAdd> adds) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool AddOne(const RenderInstanceAdd& add) noexcept {
        return AddAll(Span<const RenderInstanceAdd>(&add, 1));
    }

    // index 행에 lods 번호의 목록을 준다. 메시는 LodMeshes를 순서대로 쓴다.
    bool SendLods(uint32 index, Span<const uint32> lods) noexcept {
        RenderVirtualTextureLod entries[3];
        for (usize entry = 0; entry < lods.Size(); ++entry) {
            entries[entry] =
                RenderVirtualTextureLod{lods[entry], LodMeshes[entry], PaintedMaterials};
        }

        const RenderVirtualTextureLods list{
            GroupId(index), Span<const RenderVirtualTextureLod>(entries, lods.Size())};
        SceneChangeList changes;
        changes.virtualTextureLods = Span<const RenderVirtualTextureLods>(&list, 1);
        return Apply(changes);
    }

    Result<void> Build(Span<const VirtualTexturePage> pages, usize maxIndices,
                       Allocator& scratch) noexcept {
        draws.Clear();
        const RuntimeVirtualTextureDrawSource source{scene, gpu, meshes, materials.table};
        return AppendRuntimeVirtualTextureDraws(source, surface, pages, maxIndices, scratch, draws);
    }

    // page 하나에 그리는 묶음이다.
    Span<const InstanceBatch> Page(const VirtualTexturePage& page,
                                   usize maxIndices = NoLimit) noexcept {
        if (!Build(Span<const VirtualTexturePage>(&page, 1), maxIndices, allocator) ||
            draws.pages.Size() != 1) {
            platform::Fatal("Test page draws could not be built");
        }

        return draws.batches.View().Slice(draws.pages[0].firstBatch, draws.pages[0].batchCount);
    }

    bool Draws(const VirtualTexturePage& page) noexcept {
        return !Page(page).IsEmpty();
    }

    // indices의 position번째가 장면 행 row인가다.
    bool IsRow(usize position, uint32 row) const noexcept {
        return position < draws.indices.Size() && draws.indices[position] == gpu.GpuRowOf(row);
    }

    RuntimeVirtualTextureSurface surface;
    RuntimeVirtualTextureDraws draws;
};

bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < 1e-6;
}

} // namespace runtime_virtual_texture_draws_tests_file

using namespace runtime_virtual_texture_draws_tests_file;

TEST(RuntimeVirtualTextureSpace_PageBoxes) {
    Transform volume;
    volume.translation = Vec3d(100.0, 200.0, 300.0);
    volume.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    volume.scale = Vec3d(800.0, 400.0, 50.0);
    const RuntimeVirtualTextureSpace space(volume);
    CHECK(!space.isMirrored);
    const Vec3d point(-7.0, 31.0, 5.0);
    CHECK(Near(space.ToWorld(space.ToLocal(point)), point));
    // U와 V가 1인 모서리는 볼륨의 크기다.
    CHECK(Near(space.ToLocal(volume.TransformPoint(Vec3d(1.0, 1.0, 1.0))), volume.scale));

    VirtualTexturePoolLayout layout;
    layout.tileSize = 128;
    layout.border = 4;
    // 타일이 2 × 1이면 level 0의 페이지는 400 cm다. level 1의 하나뿐인 페이지는 V 방향으로 볼륨
    // 밖까지 나간다.
    const Box<double> fine = space.PageBox(IntVec2(2, 1), layout, VirtualTexturePage{0, 1, 0});
    CHECK(Near(fine.min, Vec3d(387.5, -12.5, 0.0)));
    CHECK(Near(fine.max, Vec3d(812.5, 412.5, 50.0)));
    const Box<double> coarse = space.PageBox(IntVec2(2, 1), layout, VirtualTexturePage{1, 0, 0});
    CHECK(Near(coarse.min, Vec3d(-25.0, -25.0, 0.0)));
    CHECK(Near(coarse.max, Vec3d(825.0, 825.0, 50.0)));

    // 돌린 볼륨에서 세계 상자의 X와 Y가 바뀐다.
    BoxSphereBounds<double> bounds;
    bounds.origin = volume.translation;
    bounds.boxExtent = Vec3d(1.0, 2.0, 3.0);
    const Box<double> turned = space.ToLocal(bounds);
    CHECK(Near(turned.min, Vec3d(-2.0, -1.0, -3.0)) && Near(turned.max, Vec3d(2.0, 1.0, 3.0)));
}

TEST(RuntimeVirtualTextureSpace_NegativeScale) {
    for (const uint32 flips : {0u, 1u, 2u, 3u, 7u}) {
        Transform volume;
        volume.translation = Vec3d(10.0, 20.0, 30.0);
        volume.scale = Vec3d((flips & 1u) != 0 ? -100.0 : 100.0, (flips & 2u) != 0 ? -200.0 : 200.0,
                             (flips & 4u) != 0 ? -300.0 : 300.0);
        const RuntimeVirtualTextureSpace space(volume);
        CHECK(Near(space.size, Vec3d(100.0, 200.0, 300.0)));
        CHECK(Near(space.ToLocal(volume.TransformPoint(Vec3d(0.5, 0.25, 1.0))),
                   Vec3d(50.0, 50.0, 300.0)));
        // 축 하나나 셋을 뒤집으면 거울상이다.
        CHECK(space.isMirrored == (flips == 1 || flips == 2 || flips == 7));
    }
}

TEST(RuntimeVirtualTextureDraws_PicksTouchedPages) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    // X가 [381, 401]이라 두 페이지에 걸친다. 행 1은 (2, 0) 페이지의 가운데, 행 2는 볼륨 위다.
    RenderInstanceAdd adds[] = {bench.Painted(0, Vec3d(390.0, 100.0, 0.0)),
                                bench.Painted(1, Vec3d(1000.0, 100.0, 0.0)),
                                bench.Painted(2, Vec3d(1000.0, 100.0, 2000.0)),
                                bench.Painted(3, Vec3d(1000.0, 1000.0, 0.0)),
                                bench.Painted(4, Vec3d(1000.0, 1000.0, 0.0)),
                                bench.Painted(5, Vec3d(1000.0, 1000.0, 0.0))};
    // 숨긴 것, 다른 가상 텍스처에 그리는 것, 아무 데도 그리지 않는 것이다.
    adds[3].desc.flags = 0;
    adds[4].desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&OtherTexture, 1);
    adds[5].desc.virtualTexture.textures = Span<const RenderVirtualTextureId>();
    REQUIRE(bench.AddAll(adds));

    const VirtualTexturePage pages[] = {{0, 0, 0}, {0, 1, 0}, {0, 2, 0}, {0, 2, 2}, {2, 0, 0}};
    REQUIRE(bench.Build(pages, NoLimit, bench.allocator));
    REQUIRE(bench.draws.pages.Size() == 5 && bench.draws.undrawn == 0);
    const uint32 counts[] = {1, 1, 1, 0, 2};
    for (usize page = 0; page < 5; ++page) {
        uint32 instances = 0;
        const RuntimeVirtualTexturePageDraws& entry = bench.draws.pages[page];
        for (const InstanceBatch& batch :
             bench.draws.batches.View().Slice(entry.firstBatch, entry.batchCount)) {
            CHECK(batch.pass == MeshPass::RuntimeVirtualTexture);
            CHECK(batch.mesh == GroupBench::MeshId && batch.material == PaintedMaterial);
            CHECK(batch.cull == graphics::CullMode::Back && !batch.splineMesh);
            instances += batch.count;
        }

        CHECK(instances == counts[page]);
    }

    CHECK(bench.IsRow(0, 0) && bench.IsRow(1, 0) && bench.IsRow(2, 1));
}

TEST(RuntimeVirtualTextureDraws_BorderIsPainted) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    // 상자가 X 410에서 시작한다. 페이지 (0, 0)은 테두리까지 412.5를 그린다.
    REQUIRE(bench.AddOne(bench.Painted(0, Vec3d(419.0, 100.0, 0.0))));
    CHECK(bench.Draws(VirtualTexturePage{0, 0, 0}));
    REQUIRE(bench.AddOne(bench.Painted(1, Vec3d(422.0, 900.0, 0.0))));
    CHECK(!bench.Draws(VirtualTexturePage{0, 0, 2}) && bench.Draws(VirtualTexturePage{0, 1, 2}));
}

TEST(RuntimeVirtualTextureDraws_CullsSmallAndCoarse) {
    // 지름 74.8 cm는 level 0에서 47픽셀(74.8 ÷ 212.5 × 136), level 1에서 23픽셀, level 2에서
    // 11픽셀이다. UE의 식이라 페이지 폭의 절반으로 나눈다.
    struct Case {
        uint8 minCoverage;
        uint8 cullMips;
        bool drawn[3];
    };
    const Case cases[] = {{0, 0, {true, true, true}},    {4, 0, {true, true, false}},
                          {5, 0, {true, false, false}},  {6, 0, {false, false, false}},
                          {0, 1, {true, true, false}},   {0, 2, {true, false, false}},
                          {0, 3, {false, false, false}}, {3, 3, {true, true, true}}};
    for (const Case& expected : cases) {
        DrawsBench bench;
        REQUIRE(bench.ready);
        RenderInstanceAdd add = bench.Painted(0, Vec3d(200.0, 200.0, 0.0));
        add.desc.virtualTexture.minCoverage = expected.minCoverage;
        add.desc.virtualTexture.cullMips = expected.cullMips;
        REQUIRE(bench.AddOne(add));
        for (uint32 level = 0; level < 3; ++level) {
            CHECK(bench.Draws(VirtualTexturePage{level, 0, 0}) == expected.drawn[level]);
        }
    }
}

TEST(RuntimeVirtualTextureDraws_ChoosesLodByPage) {
    // 크기의 비가 level마다 0.352, 0.176, 0.088이라 원하는 LOD는 2, 3, 4에 lodBias를 더한 것이다.
    struct Case {
        int8 lodBias;
        uint32 lods[3];
        uint32 chosen[3];
    };
    const Case cases[] = {{0, {0, 1, 2}, {2, 2, 2}},
                          {-1, {0, 1, 2}, {1, 2, 2}},
                          {-2, {0, 1, 2}, {0, 1, 2}},
                          {-7, {0, 1, 2}, {0, 0, 0}},
                          {8, {0, 1, 2}, {2, 2, 2}},
                          // 올리지 못한 LOD 1 대신 더 거친 것을 쓴다. 목록의 첫 LOD는 0이 아닐 수
                          // 있다.
                          {-1, {0, 2, 3}, {1, 1, 2}},
                          {-4, {1, 2, 3}, {0, 0, 0}}};
    for (const Case& expected : cases) {
        DrawsBench bench;
        REQUIRE(bench.ready);
        RenderInstanceAdd add = bench.Painted(0, Vec3d(200.0, 200.0, 0.0));
        add.desc.virtualTexture.lodBias = expected.lodBias;
        REQUIRE(bench.AddOne(add) && bench.SendLods(0, expected.lods));
        for (uint32 level = 0; level < 3; ++level) {
            const Span<const InstanceBatch> page = bench.Page(VirtualTexturePage{level, 0, 0});
            REQUIRE(page.Size() == 1);
            CHECK(page[0].mesh == LodMeshes[expected.chosen[level]]);
        }
    }
}

TEST(RuntimeVirtualTextureDraws_CoversByPriorityThenHeight) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd adds[] = {
        bench.Painted(0, Vec3d(200.0, 200.0, 50.0)), bench.Painted(1, Vec3d(210.0, 200.0, 0.0)),
        bench.Painted(2, Vec3d(190.0, 200.0, 0.0)), bench.Painted(3, Vec3d(200.0, 200.0, -50.0)),
        bench.Painted(4, Vec3d(200.0, 200.0, 80.0))};
    adds[3].desc.translucencySortPriority = 1;
    adds[4].desc.translucencySortPriority = -1;
    REQUIRE(bench.AddAll(adds));
    // 우선순위가 가장 앞이고, 같으면 낮은 것부터, 높이도 같으면 X가 작은 것부터다. 모두 같은 메시와
    // 머티리얼이라 묶음은 하나다.
    const Span<const InstanceBatch> page = bench.Page(VirtualTexturePage{0, 0, 0});
    REQUIRE(page.Size() == 1 && page[0].count == 5 && page[0].offset == 0);
    const uint32 order[] = {4, 2, 1, 0, 3};
    for (usize index = 0; index < 5; ++index) {
        CHECK(bench.IsRow(index, order[index]));
    }
}

TEST(RuntimeVirtualTextureDraws_KeepsOrderBetweenMeshes) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd adds[] = {bench.Painted(0, Vec3d(200.0, 200.0, 0.0)),
                                bench.Painted(1, Vec3d(200.0, 200.0, 10.0)),
                                bench.Painted(2, Vec3d(200.0, 200.0, 20.0))};
    adds[1].desc.mesh = LodMeshes[0];
    REQUIRE(bench.AddAll(adds));
    // 가운데 것이 다른 메시라 앞뒤의 같은 메시를 합치지 않는다.
    const Span<const InstanceBatch> page = bench.Page(VirtualTexturePage{0, 0, 0});
    REQUIRE(page.Size() == 3);
    CHECK(page[0].mesh == GroupBench::MeshId && page[1].mesh == LodMeshes[0] &&
          page[2].mesh == GroupBench::MeshId);
    CHECK(bench.IsRow(0, 0) && bench.IsRow(1, 1) && bench.IsRow(2, 2));
    // 다음 페이지의 묶음은 앞 페이지의 것을 늘리지 않는다.
    const VirtualTexturePage twice[] = {{1, 0, 0}, {1, 0, 0}};
    REQUIRE(bench.Build(twice, NoLimit, bench.allocator));
    CHECK(bench.draws.pages[0].batchCount == 3 && bench.draws.pages[1].firstBatch == 3 &&
          bench.draws.pages[1].batchCount == 3 && bench.draws.indices.Size() == 6);
}

TEST(RuntimeVirtualTextureDraws_SkipsMaterialWithoutOutput) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd add = bench.Painted(0, Vec3d(200.0, 200.0, 0.0));
    add.desc.sectionMaterials = DrawSectionMaterials;
    REQUIRE(bench.AddOne(add));
    CHECK(!bench.Draws(VirtualTexturePage{0, 0, 0}));

    // 색만 내는 머티리얼은 높이의 가상 텍스처에 그릴 것이 없다.
    REQUIRE(bench.AddOne(bench.Painted(1, Vec3d(200.0, 200.0, 0.0))));
    CHECK(bench.Draws(VirtualTexturePage{0, 0, 0}));
    bench.surface.shape.values.content = VirtualTextureContent::BaseColorNormalSpecular;
    CHECK(bench.Draws(VirtualTexturePage{0, 0, 0}));
    bench.surface.shape.values.content = VirtualTextureContent::WorldHeight;
    CHECK(!bench.Draws(VirtualTexturePage{0, 0, 0}));
}

TEST(RuntimeVirtualTextureDraws_MirroredVolumeFlipsFaces) {
    for (const bool isTwoSided : {false, true}) {
        DrawsBench bench(isTwoSided);
        REQUIRE(bench.ready);
        RenderInstanceAdd adds[] = {bench.Painted(0, Vec3d(200.0, 200.0, 0.0)),
                                    bench.Painted(1, Vec3d(200.0, 200.0, 40.0))};
        adds[1].desc.localToWorld =
            Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) * Mat4d::Translation(Vec3d(200.0, 200.0, 40.0));
        REQUIRE(bench.AddAll(adds));
        const auto culls = [&](graphics::CullMode first, graphics::CullMode second) noexcept {
            const Span<const InstanceBatch> page = bench.Page(VirtualTexturePage{2, 0, 0});
            return isTwoSided ? page.Size() == 1 && page[0].cull == graphics::CullMode::None
                              : page.Size() == 2 && page[0].cull == first && page[1].cull == second;
        };
        CHECK(culls(graphics::CullMode::Back, graphics::CullMode::Front));
        // X를 뒤집고 그만큼 옮기면 같은 자리를 덮는다.
        bench.surface.shape.localToWorld.translation.x = 1600.0;
        bench.surface.shape.localToWorld.scale.x = -1600.0;
        CHECK(culls(graphics::CullMode::Front, graphics::CullMode::Back));
    }
}

TEST(RuntimeVirtualTextureDraws_GroupDrawsTouchedChunks) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    // 자리 0, 2는 페이지 (0, 0)이고 자리 2는 뒤집혔다. 자리 64, 65는 페이지 (3, 0)이다.
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(70));
    update.Spawn(0, GroupLocalAt(100.0, 200.0, 0.0));
    update.Spawn(2, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) *
                               Mat4d::Translation(Vec3d(200.0, 200.0, 0.0))));
    update.Spawn(64, GroupLocalAt(1300.0, 200.0, 0.0));
    update.Spawn(65, GroupLocalAt(1400.0, 200.0, 0.0));
    const RenderInstanceAdd add =
        bench.Painted(0, Vec3d::Zero(), RenderInstanceKind::InstancedStaticMesh);
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    changes.instanceGroupUpdates = Span<const RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(bench.Apply(changes));
    const uint32 first = bench.gpu.GroupRowsOf(0).first;

    const Span<const InstanceBatch> nearPage = bench.Page(VirtualTexturePage{0, 0, 0});
    REQUIRE(nearPage.Size() == 2 && bench.draws.indices.Size() == 2);
    CHECK(nearPage[0].cull == graphics::CullMode::Back &&
          nearPage[1].cull == graphics::CullMode::Front);
    CHECK(bench.draws.indices[0] == first && bench.draws.indices[1] == first + 2);

    const Span<const InstanceBatch> farPage = bench.Page(VirtualTexturePage{0, 3, 0});
    REQUIRE(farPage.Size() == 1 && farPage[0].count == 2);
    CHECK(bench.draws.indices[0] == first + 64 && bench.draws.indices[1] == first + 65);
    CHECK(!bench.Draws(VirtualTexturePage{0, 1, 0}) && !bench.Draws(VirtualTexturePage{0, 3, 1}));
    CHECK(bench.Page(VirtualTexturePage{2, 0, 0}).Size() == 2 && bench.draws.indices.Size() == 4);
}

TEST(RuntimeVirtualTextureDraws_CountsWhatTheLimitDrops) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {bench.Painted(0, Vec3d(200.0, 200.0, 0.0)),
                                      bench.Painted(1, Vec3d(200.0, 200.0, 10.0)),
                                      bench.Painted(2, Vec3d(200.0, 200.0, 20.0))};
    REQUIRE(bench.AddAll(adds));
    const Span<const InstanceBatch> page = bench.Page(VirtualTexturePage{0, 0, 0}, 2);
    REQUIRE(page.Size() == 1);
    CHECK(page[0].count == 2 && bench.draws.indices.Size() == 2 && bench.draws.undrawn == 1);
    CHECK(bench.draws.pages[0].waitCount == 1);
    CHECK(!bench.Page(VirtualTexturePage{0, 0, 0}, 3).IsEmpty() &&
          bench.draws.pages[0].waitCount == 0);
}

TEST(RuntimeVirtualTextureDraws_ReportsAllocationFailure) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(1));
    update.Spawn(0, GroupLocalAt(200.0, 200.0, 0.0));
    const RenderInstanceAdd add =
        bench.Painted(0, Vec3d::Zero(), RenderInstanceKind::InstancedStaticMesh);
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    changes.instanceGroupUpdates = Span<const RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(bench.Apply(changes));

    const VirtualTexturePage page{0, 0, 0};
    const RuntimeVirtualTextureDrawSource source{bench.scene, bench.gpu, bench.meshes,
                                                 bench.materials.table};
    test::NFailAllocator failing(bench.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt < 64; ++attempt) {
        RuntimeVirtualTextureDraws draws(failing);
        failing.FailOnAttempt(attempt);
        auto built = AppendRuntimeVirtualTextureDraws(source, bench.surface,
                                                      Span<const VirtualTexturePage>(&page, 1),
                                                      NoLimit, failing, draws);
        failing.DisableFailure();
        if (built) {
            CHECK(draws.pages.Size() == 1 && draws.batches.Size() == 1);
            break;
        }

        CHECK(built.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    // 페이지의 범위, 행, chunk, 묶음 구간, 색인, 그리기 묶음, 페이지의 목록이 하나씩 할당한다.
    CHECK(failures == 7);
}

// 화면이 엔진 기본 머티리얼로 대신하는 동안에도 페이지에는 그 무늬를 굳히지 않는다. 컴파일에 실패한
// 것만 기본 머티리얼로 그린다.
TEST(RuntimeVirtualTextureDraws_WaitsForCompilingMaterial) {
    SystemAllocator materialAllocator;
    TestMaterialOptions options;
    options.engineDefaultMaterial = true;
    options.shaderSet = 0x5B;
    const TestMaterial engineDefault(materialAllocator, options);
    constexpr RenderMaterialId DefaultId{SlotHandle{2, 1}};
    DrawsBench bench;
    REQUIRE(bench.ready && engineDefault.ready);
    RenderMaterialTable& table = bench.materials.table;
    REQUIRE(table.Add(DefaultId, engineDefault.Desc()) && table.SetEngineDefault(DefaultId));
    REQUIRE(bench.AddOne(bench.Painted(0, Vec3d(200.0, 200.0, 0.0))));

    TestMaterialContext& context = bench.materials.context;
    context.completeBundle = table.Find(DefaultId)->bundleId;
    const auto judge = [&](MaterialBundleState bundle, MaterialBundleProvision provision) noexcept {
        context.bundle = bundle;
        context.provision = provision;
        table.SetContext(&context.context);
        return bench.Page(VirtualTexturePage{0, 0, 0});
    };
    CHECK(judge(MaterialBundleState::Incomplete, MaterialBundleProvision::Pending).IsEmpty() &&
          bench.draws.pages[0].waitCount == 1);
    const Span<const InstanceBatch> failed =
        judge(MaterialBundleState::Incomplete, MaterialBundleProvision::Failed);
    REQUIRE(failed.Size() == 1);
    CHECK(failed[0].material == DefaultId && bench.draws.pages[0].waitCount == 0);

    // 높이를 내지 않는 머티리얼이면 기다리지도 대신하지도 않는다.
    bench.surface.shape.values.content = VirtualTextureContent::WorldHeight;
    for (const MaterialBundleProvision provision :
         {MaterialBundleProvision::Pending, MaterialBundleProvision::Failed}) {
        CHECK(judge(MaterialBundleState::Incomplete, provision).IsEmpty() &&
              bench.draws.pages[0].waitCount == 0);
    }

    bench.surface.shape.values.content = VirtualTextureContent::BaseColor;
    const Span<const InstanceBatch> compiled =
        judge(MaterialBundleState::Complete, MaterialBundleProvision::Ready);
    REQUIRE(compiled.Size() == 1);
    CHECK(compiled[0].material == PaintedMaterial && bench.draws.pages[0].waitCount == 0);
}

// GPU Scene의 버퍼가 느는 동안 행을 받지 못한 인스턴스가 있으면 그 페이지를 다시 그려야 한다.
TEST(RuntimeVirtualTextureDraws_WaitsForGpuRows) {
    DrawsBench bench(false, 100000, 128);
    REQUIRE(bench.ready);
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(4));
    update.Spawn(0, GroupLocalAt(200.0, 200.0, 0.0));
    const RenderInstanceAdd add =
        bench.Painted(0, Vec3d::Zero(), RenderInstanceKind::InstancedStaticMesh);
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    changes.instanceGroupUpdates = Span<const RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.Apply(SceneChangeList{}) && bench.Apply(SceneChangeList{}));
    CHECK(bench.Draws(VirtualTexturePage{0, 0, 0}) && bench.draws.pages[0].waitCount == 0);

    GroupUpdate grow(bench.allocator, GroupId(0), GroupValues(1000));
    grow.Spawn(999, GroupLocalAt(210.0, 200.0, 0.0));
    REQUIRE(bench.ApplyUpdate(grow.View()) && bench.gpu.GroupRowsOf(0).count < 1000);
    CHECK(bench.Draws(VirtualTexturePage{0, 0, 0}) && bench.draws.indices.Size() == 1);
    CHECK(bench.draws.pages[0].waitCount == 1);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.Draws(VirtualTexturePage{0, 0, 0}) && bench.draws.indices.Size() == 2);
    CHECK(bench.draws.pages[0].waitCount == 0);
}

// 섹션이 둘인 메시는 물체마다 섹션 순서로 그린다. 인스턴스 묶음은 섹션마다 바로 선 자리, 뒤집힌
// 자리의 순서다. 메시가 끈 섹션은 빠진다.
TEST(RuntimeVirtualTextureDraws_OrdersSectionsAndFacings) {
    constexpr RenderMeshId TwoSections{SlotHandle{4, 1}};
    constexpr RenderMeshId FirstDisabled{SlotHandle{5, 1}};
    const RenderMaterialId materials[] = {PaintedMaterial, PaintedMaterial};
    DrawsBench bench;
    REQUIRE(bench.ready);
    RenderMeshSection sections[] = {{0, 18}, {18, 18}};
    RenderMeshDesc mesh = bench.mesh;
    mesh.sections = Span<const RenderMeshSection>(sections, 2);
    REQUIRE(bench.meshes.Add(TwoSections, mesh));
    sections[0].disabled = true;
    REQUIRE(bench.meshes.Add(FirstDisabled, mesh));

    RenderInstanceAdd adds[] = {
        bench.Painted(0, Vec3d(200.0, 200.0, 0.0)), bench.Painted(1, Vec3d(200.0, 200.0, 10.0)),
        bench.Painted(2, Vec3d(1000.0, 200.0, 0.0)),
        bench.Painted(3, Vec3d::Zero(), RenderInstanceKind::InstancedStaticMesh)};
    for (RenderInstanceAdd& add : adds) {
        add.desc.mesh = TwoSections;
        add.desc.sectionMaterials = Span<const RenderMaterialId>(materials, 2);
    }

    adds[2].desc.mesh = FirstDisabled;
    // 자리 0이 뒤집혔다.
    GroupUpdate update(bench.allocator, GroupId(3), GroupValues(2));
    update.Spawn(0, GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) *
                               Mat4d::Translation(Vec3d(200.0, 1000.0, 0.0))));
    update.Spawn(1, GroupLocalAt(200.0, 1000.0, 0.0));
    SceneChangeList changes;
    changes.adds = adds;
    changes.instanceGroupUpdates = Span<const RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(bench.Apply(changes));

    const Span<const InstanceBatch> singles = bench.Page(VirtualTexturePage{0, 0, 0});
    REQUIRE(singles.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(singles[index].section == index % 2 && bench.IsRow(index, index < 2 ? 0 : 1));
    }

    const uint32 first = bench.gpu.GroupRowsOf(3).first;
    const Span<const InstanceBatch> group = bench.Page(VirtualTexturePage{0, 0, 2});
    REQUIRE(group.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        const bool isUpright = index % 2 == 0;
        CHECK(group[index].section == index / 2);
        CHECK(group[index].cull ==
              (isUpright ? graphics::CullMode::Back : graphics::CullMode::Front));
        CHECK(bench.draws.indices[index] == (isUpright ? first + 1 : first));
    }

    // 메시가 끈 섹션은 LOD의 목록이 있어도 없어도 그리지 않는다.
    for (const bool hasLods : {false, true}) {
        if (hasLods) {
            const RenderVirtualTextureLod lod{0, FirstDisabled,
                                              Span<const RenderMaterialId>(materials, 2)};
            const RenderVirtualTextureLods list{GroupId(2),
                                                Span<const RenderVirtualTextureLod>(&lod, 1)};
            SceneChangeList lodChanges;
            lodChanges.virtualTextureLods = Span<const RenderVirtualTextureLods>(&list, 1);
            REQUIRE(bench.Apply(lodChanges));
        }

        const Span<const InstanceBatch> page = bench.Page(VirtualTexturePage{0, 2, 0});
        REQUIRE(page.Size() == 1);
        CHECK(page[0].section == 1 && page[0].mesh == FirstDisabled);
    }
}

// 가장자리 페이지의 테두리에는 볼륨 바로 밖의 물체도 그린다.
TEST(RuntimeVirtualTextureDraws_DrawsPastTheVolumeIntoTheBorder) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    // X가 [-21, -1]이다. level 0의 테두리는 12.5 cm, level 2는 50 cm다.
    REQUIRE(bench.AddOne(bench.Painted(0, Vec3d(-12.0, 200.0, 0.0))));
    CHECK(bench.Draws(VirtualTexturePage{0, 0, 0}) && bench.Draws(VirtualTexturePage{2, 0, 0}));
    // X가 [-39, -19]다.
    REQUIRE(bench.AddOne(bench.Painted(1, Vec3d(-30.0, 1000.0, 0.0))));
    CHECK(!bench.Draws(VirtualTexturePage{0, 0, 2}));
    CHECK(bench.Draws(VirtualTexturePage{2, 0, 0}) && bench.draws.indices.Size() == 2);
}

// 자리와 우선순위가 같은 두 물체의 순서는 화면의 LOD가 바뀌어 행이 옮겨도 그대로다.
TEST(RuntimeVirtualTextureDraws_KeepsOrderWhenRowsMove) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd adds[] = {bench.Painted(0, Vec3d(200.0, 200.0, 0.0)),
                                bench.Painted(1, Vec3d(200.0, 200.0, 0.0))};
    adds[0].desc.mesh = LodMeshes[0];
    adds[1].desc.mesh = LodMeshes[1];
    REQUIRE(bench.AddAll(adds));
    // 그림의 해시는 변경을 적용한 뒤에 정한다.
    bench.scene.CollectVirtualTextureDamage(bench.materials.table);
    const Span<const InstanceBatch> before = bench.Page(VirtualTexturePage{0, 0, 0});
    REQUIRE(before.Size() == 2);
    const RenderMeshId first = before[0].mesh;

    // 앞의 것을 빼고 뒤의 행에 같은 그림을 넣는다.
    adds[0].id = GroupId(5);
    const RenderInstanceId removed = GroupId(0);
    SceneChangeList changes;
    changes.removes = Span<const RenderInstanceId>(&removed, 1);
    changes.adds = Span<const RenderInstanceAdd>(adds, 1);
    REQUIRE(bench.Apply(changes));
    bench.scene.CollectVirtualTextureDamage(bench.materials.table);
    const Span<const InstanceBatch> after = bench.Page(VirtualTexturePage{0, 0, 0});
    REQUIRE(after.Size() == 2);
    CHECK(after[0].mesh == first && after[1].mesh != first);
}

// 돌린 볼륨에서는 세계의 Y가 U이고 −X가 V다.
TEST(RuntimeVirtualTextureDraws_PicksPagesOfATurnedVolume) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    Transform& volume = bench.surface.shape.localToWorld;
    volume.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    volume.translation.x = 1600.0;
    REQUIRE(bench.AddOne(bench.Painted(0, Vec3d(1000.0, 200.0, 0.0))));
    for (uint32 y = 0; y < 4; ++y) {
        for (uint32 x = 0; x < 4; ++x) {
            CHECK(bench.Draws(VirtualTexturePage{0, x, y}) == (x == 0 && y == 1));
        }
    }
}

TEST(RuntimeVirtualTextureDraws_SplineMesh) {
    DrawsBench bench;
    REQUIRE(bench.ready);
    RenderSplineMeshDesc spline = BentSpline(200.0f);
    RenderInstanceAdd adds[] = {
        bench.Painted(0, Vec3d(100.0, 200.0, 0.0), RenderInstanceKind::SplineMesh),
        bench.Painted(1, Vec3d(100.0, 1000.0, 0.0), RenderInstanceKind::SplineMesh)};
    for (RenderInstanceAdd& add : adds) {
        add.desc.splineMesh = spline;
        add.desc.localBounds = BentBounds(200.0f);
    }

    // 단면의 한 축을 뒤집으면 면의 앞뒤가 바뀐다.
    adds[1].desc.splineMesh.startScale.x = -1.0f;
    adds[1].desc.splineMesh.endScale.x = -1.0f;
    REQUIRE(bench.AddAll(adds));
    const Span<const InstanceBatch> upright = bench.Page(VirtualTexturePage{0, 0, 0});
    REQUIRE(upright.Size() == 1);
    CHECK(upright[0].splineMesh && upright[0].cull == graphics::CullMode::Back);
    const Span<const InstanceBatch> mirrored = bench.Page(VirtualTexturePage{0, 0, 2});
    REQUIRE(mirrored.Size() == 1);
    CHECK(mirrored[0].splineMesh && mirrored[0].cull == graphics::CullMode::Front);
}
