#include "TerrainDrawBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayOpacityCache.h>
#include <Renderer/RaySceneInstances.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/TerrainRayGrid.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

// 광선 추적 장면의 지형 시험이다(Docs/Design/RayScene 4.8절): LOD마다의 격자, view마다
// component마다의 BLAS 칸과 기록, 모양이 바뀔 때만의 갱신, 마스크와 설정, 격자의 index.
using namespace rocks;
using namespace rocks::render;

namespace ray_scene_terrain_tests_file {

using namespace terrain_draw_bench;

constexpr ViewId FirstView{SlotHandle{0, 1}};
constexpr ViewId SecondView{SlotHandle{1, 1}};
constexpr uint32 ShadowMask = RayMaskOpaqueShadow;
constexpr uint32 SeenMask =
    RayMaskOpaque | RayMaskOpaqueReflection | RayMaskCamera | RayMaskPathIndirect;

// 지형 둘을 나란히 놓은 장면이다. LOD는 view마다 칸마다 시험이 정한다.
//
// 사용 예:
//   Bench bench;
//   REQUIRE(bench.ready && bench.AddPair());
//   bench.lods[0][1] = 2.0f;
//   REQUIRE(bench.Apply());
struct Bench {
    Bench() noexcept
        : geometries(draw.allocator), opacity(draw.allocator, geometries), hits(draw.allocator),
          instances(draw.allocator), ready(draw.ready) {
        opacity.SetLimits(uint64{1} << 26, 1u << 30);
    }

    ~Bench() {
        draw.scene.Clear(draw.meshes, draw.materials.table);
    }

    bool Apply(const SceneChangeList& changes = {}) noexcept {
        ++draw.frame;
        RenderTerrainTable& table = draw.scene.Terrains();
        if (!draw.scene.Reserve(changes)) {
            return false;
        }

        draw.scene.ApplyTerrains(changes, draw.materials.table, draw.gpu);
        (void)draw.scene.UpdateVirtualTexturePrimitives(true, showsVirtualTexturePrimitives);
        if (!draw.gpu.Update(draw.scene, draw.meshes, draw.frame)) {
            return false;
        }

        draw.gpu.MarkUploaded();
        geometries.BeginRequests(draw.frame);
        opacity.BeginRequests(draw.frame);
        hits.BeginRequests(draw.frame);
        RaySceneViewDesc views[2];
        for (uint32 view = 0; view < 2; ++view) {
            views[view].view = view == 0 ? FirstView : SecondView;
            views[view].terrainLods = Span<const float>(lods[view], table.LodCellCount());
            views[view].terrainLodBlock = view + 3;
            views[view].showVirtualTexturePrimitives = showsVirtualTexturePrimitives && view == 0;
        }

        return table.LodCellCount() <= 2 &&
               instances
                   .Update(draw.scene, draw.gpu, draw.meshes, draw.materials.table, geometries,
                           opacity, Span<const RaySceneViewDesc>(views, viewCount), settings,
                           draw.frame, shadesHits ? &hits : nullptr)
                   .IsOk();
    }

    bool AddPair() noexcept {
        RenderTerrainAdd adds[2] = {{Terrain(0), TerrainAt(0.0)}, {Terrain(1), TerrainAt(200.0)}};
        for (RenderTerrainAdd& add : adds) {
            add.desc.materials = Span<const RenderMaterialId>(&material, 1);
        }

        SceneChangeList changes;
        changes.terrainAdds = adds;
        return Apply(changes);
    }

    bool Change(uint32 index, const TerrainRenderDesc& desc) noexcept {
        const RenderTerrainUpdate update{Terrain(index), desc};
        SceneChangeList changes;
        changes.terrainUpdates = Span<const RenderTerrainUpdate>(&update, 1);
        return Apply(changes);
    }

    void BuildAll() noexcept {
        // 두 목록은 다음 요청(Apply)이 비운다.
        for (const uint32 slot : geometries.Pending()) {
            geometries.MarkBuilt(slot);
        }

        for (const uint32 slot : geometries.Updates()) {
            geometries.MarkUpdated(slot);
        }
    }

    uint32 SlotOf(usize candidate) const noexcept {
        return instances.Candidates()[candidate].geometry;
    }

    uint32 MaskOf(usize candidate) const noexcept {
        return instances.Candidates()[candidate].idAndMask >> 24;
    }

    uint32 RecordOf(usize candidate) const noexcept {
        return instances.Candidates()[candidate].hitGroupOffsetAndFlags &
               graphics::MaxRayInstanceValue;
    }

    DrawBench draw;
    RenderMaterialId material = renderer_test::DrawMaterialId;
    RayGeometryCache geometries;
    RayOpacityCache opacity;
    RayHitBins hits;
    RaySceneInstances instances;
    RaySceneSettings settings;
    float lods[2][2] = {};
    uint32 viewCount = 1;
    bool shadesHits = false;
    // 첫 view만 가상 텍스처에만 그리는 지형을 보인다.
    bool showsVirtualTexturePrimitives = false;
    bool ready = false;
};

// component마다 그 LOD의 격자 크기인 칸 하나와 기록 하나다. LOD는 bias를 더하고 마지막 LOD에서
// 멈춘다.
TEST(RaySceneTerrain_UsesTheLodGridOfTheView) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddPair());
    REQUIRE(bench.instances.Candidates().Size() == 2);
    CHECK(bench.SlotOf(0) != bench.SlotOf(1));
    for (uint32 row = 0; row < 2; ++row) {
        const RayGeometry& geometry = bench.geometries.Slot(bench.SlotOf(row));
        CHECK(geometry.deformed && geometry.terrain.IsTerrain());
        CHECK(geometry.terrain.sideVertices == SubsectionQuads + 1);
        CHECK(geometry.terrain.subsections == Subsections && geometry.terrain.lodBlock == 3);
        CHECK(geometry.terrain.material == renderer_test::DrawMaterialId);
        CHECK(geometry.row == row && geometry.sectionCount == 1);
        CHECK(geometry.gpuRow == bench.draw.scene.Terrains().GpuRow(row));
        CHECK(geometry.triangleCount == Subsections * Subsections * 2 * 63 * 63);
        const shader::ShaderUint4 record = bench.instances.Records()[bench.RecordOf(row)];
        CHECK(record.x == geometry.firstTriangle && record.y == RayGeometryCastShadow);
        CHECK((bench.instances.Candidates()[row].idAndMask & graphics::MaxRayInstanceValue) ==
              geometry.gpuRow);
    }

    bench.lods[0][0] = 1.75f;
    bench.lods[0][1] = 40.0f;
    REQUIRE(bench.Apply());
    CHECK(bench.geometries.Slot(bench.SlotOf(0)).terrain.sideVertices == 32);
    CHECK(bench.geometries.Slot(bench.SlotOf(1)).terrain.sideVertices == 2);
    bench.settings.terrainLodBias = 2;
    REQUIRE(bench.Apply());
    CHECK(bench.geometries.Slot(bench.SlotOf(0)).terrain.sideVertices == 8);
    CHECK(bench.geometries.Slot(bench.SlotOf(0)).terrain.lodBias == 2);
    CHECK(bench.geometries.Slot(bench.SlotOf(1)).terrain.sideVertices == 2);
}

// 데칼을 받지 않는 지형은 기록의 flag로 안다(10.15.1절).
TEST(RaySceneTerrain_DecalFlagReachesTheRecords) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddPair());
    TerrainRenderDesc desc = TerrainAt(200.0);
    desc.materials = Span<const RenderMaterialId>(&bench.material, 1);
    desc.receivesDecals = false;
    REQUIRE(bench.Change(1, desc));
    const Span<const shader::ShaderUint4> records = bench.instances.Records();
    CHECK(records[bench.RecordOf(0)].y == RayGeometryCastShadow);
    CHECK(records[bench.RecordOf(1)].y == (RayGeometryCastShadow | RayGeometryNoDecals));
}

// 광선 추적에서 뺀 지형은 장면에 없다(4.11절).
TEST(RaySceneTerrain_HiddenFromRayTracing) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddPair());
    TerrainRenderDesc desc = TerrainAt(200.0);
    desc.materials = Span<const RenderMaterialId>(&bench.material, 1);
    desc.visibleInRayTracing = false;
    REQUIRE(bench.Change(1, desc));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    CHECK(bench.geometries.Slot(bench.SlotOf(0)).row == 0);
    desc.visibleInRayTracing = true;
    REQUIRE(bench.Change(1, desc));
    CHECK(bench.instances.Candidates().Size() == 2);
}

// holdout인 지형도 기록의 flag로 안다(13.12절).
TEST(RaySceneTerrain_HoldoutFlagReachesTheRecords) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddPair());
    TerrainRenderDesc desc = TerrainAt(200.0);
    desc.materials = Span<const RenderMaterialId>(&bench.material, 1);
    desc.holdout = true;
    REQUIRE(bench.Change(1, desc));
    const Span<const shader::ShaderUint4> records = bench.instances.Records();
    CHECK(records[bench.RecordOf(0)].y == RayGeometryCastShadow);
    CHECK(records[bench.RecordOf(1)].y == (RayGeometryCastShadow | RayGeometryHoldout));
}

// 바뀐 것이 없으면 갱신하지 않고도 장면에 있다. 자기 LOD나 더 거친 이웃의 LOD가 바뀌면 고친다.
TEST(RaySceneTerrain_UpdatesOnlyWhenTheShapeChanges) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddPair());
    RayGeometryCache& cache = bench.geometries;
    bench.BuildAll();
    const uint32 first = bench.SlotOf(0);
    const uint32 second = bench.SlotOf(1);
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().IsEmpty() && cache.Pending().IsEmpty());
    CHECK(cache.IsCurrent(first) && cache.IsCurrent(second));

    // 둘째가 거칠어지면 첫째의 경계도 바뀐다.
    bench.lods[0][1] = 0.5f;
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().Size() == 2 && !cache.IsCurrent(first));
    bench.BuildAll();
    CHECK(cache.IsCurrent(first) && cache.IsCurrent(second));

    // 첫째가 둘째보다 고운 채로 바뀌면 둘째는 그대로다.
    bench.lods[0][0] = 0.25f;
    REQUIRE(bench.Apply());
    REQUIRE(cache.Updates().Size() == 1);
    CHECK(cache.Updates()[0] == first && cache.IsCurrent(second));
    bench.BuildAll();

    // 정수 LOD가 바뀌면 격자의 크기가 달라져 옛 칸을 바로 놓는다.
    bench.lods[0][0] = 1.0f;
    REQUIRE(bench.Apply());
    CHECK(bench.geometries.Slot(bench.SlotOf(0)).terrain.sideVertices == 32);
    CHECK(cache.Pending().Size() == 1 && cache.Pending()[0] == bench.SlotOf(0));
    CHECK(bench.SlotOf(1) == second);
}

// 높이나 배치가 바뀌면 고친다. 고치지 못한 칸은 다음 프레임에 다시 시도한다.
TEST(RaySceneTerrain_UpdatesWhenTheTerrainChanges) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddPair());
    RayGeometryCache& cache = bench.geometries;
    bench.BuildAll();
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.materials = Span<const RenderMaterialId>(&bench.material, 1);
    desc.heightmapRevision = 7;
    REQUIRE(bench.Change(0, desc));
    REQUIRE(cache.Updates().Size() == 1 && cache.Updates()[0] == bench.SlotOf(0));
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().Size() == 1);
    bench.BuildAll();
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().IsEmpty());

    // 잃어버린 BLAS는 모양이 그대로여도 다시 빌드한다. 목록에 없던 칸은 다음 요청 때 오른다.
    cache.MarkLost(bench.SlotOf(0));
    CHECK(!cache.IsCurrent(bench.SlotOf(0)) && cache.Pending().IsEmpty());
    REQUIRE(bench.Apply());
    CHECK(cache.Pending().Size() == 1 && cache.Pending()[0] == bench.SlotOf(0));
}

// WPO가 있는 지형은 정한 LOD까지만 프레임마다 고친다.
TEST(RaySceneTerrain_MovingMaterialUpdatesNearLods) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.material = WpoMaterialId;
    bench.lods[0][1] = 1.0f;
    REQUIRE(bench.AddPair());
    RayGeometryCache& cache = bench.geometries;
    bench.BuildAll();
    REQUIRE(bench.Apply());
    REQUIRE(cache.Updates().Size() == 1 && cache.Updates()[0] == bench.SlotOf(0));
    bench.BuildAll();
    bench.settings.terrainWpoLastLod = 1;
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().Size() == 2);
    bench.BuildAll();

    // 매 프레임 고치던 칸은 모양을 모르므로 한 번 더 고친 뒤에 멈춘다.
    bench.settings.terrainWpoLastLod = -1;
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().Size() == 2);
    bench.BuildAll();
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().IsEmpty());

    // 멈춘 칸도 정점을 미는 값이 바뀌면 한 번 고친다.
    const float values[] = {0.5f};
    const RenderTerrainCustomPrimitiveDataUpdate updates[] = {{Terrain(1), values}};
    SceneChangeList changes;
    changes.terrainCustomPrimitiveDataUpdates = updates;
    REQUIRE(bench.Apply(changes));
    REQUIRE(cache.Updates().Size() == 1 && cache.Updates()[0] == bench.SlotOf(1));
    bench.BuildAll();
    REQUIRE(bench.Apply());
    CHECK(cache.Updates().IsEmpty());
}

// view마다 칸과 기록이 다르다. view가 없어지면 칸과 기록 모두 RayGeometryKeepFrames 뒤에 놓인다.
TEST(RaySceneTerrain_ViewsOwnTheirGeometry) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.viewCount = 2;
    bench.lods[1][0] = 2.0f;
    REQUIRE(bench.AddPair());
    REQUIRE(bench.instances.Candidates().Size() == 4 && bench.instances.Views().Size() == 2);
    for (usize index = 0; index < 4; ++index) {
        for (usize other = 0; other < index; ++other) {
            CHECK(bench.SlotOf(index) != bench.SlotOf(other));
            CHECK(bench.RecordOf(index) != bench.RecordOf(other));
        }
    }

    CHECK(bench.geometries.Slot(bench.SlotOf(2)).terrain.lodBlock == 4);
    CHECK(bench.geometries.Slot(bench.SlotOf(2)).terrain.sideVertices == 16);
    bench.BuildAll();
    const uint32 old = bench.SlotOf(2);
    const usize records = bench.instances.Records().Size();
    bench.viewCount = 1;
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 2);
    for (uint64 frame = 0; frame < RayGeometryKeepFrames; ++frame) {
        REQUIRE(bench.Apply());
    }

    CHECK(bench.geometries.Slot(old).state == RayGeometryState::Free);
    bench.viewCount = 2;
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 4);
    CHECK(bench.instances.Records().Size() == records);
}

// 잠깐 광선을 쏘지 않은 view는 있던 칸을 이어 쓴다. 쉬는 동안 바뀐 모양은 갱신이고, 상한까지 쉬면
// 새로 빌드한다.
TEST(RaySceneTerrain_KeepsTheGeometryOfAPausedView) {
    Bench bench;
    REQUIRE(bench.ready && bench.AddPair());
    RayGeometryCache& cache = bench.geometries;
    bench.BuildAll();
    const uint32 first = bench.SlotOf(0);
    const uint32 second = bench.SlotOf(1);
    const uint32 record = bench.RecordOf(0);
    bench.viewCount = 0;
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.materials = Span<const RenderMaterialId>(&bench.material, 1);
    desc.heightmapRevision = 7;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.instances.Candidates().IsEmpty() && cache.Pending().IsEmpty());
    for (uint64 frame = 1; frame + 1 < RayGeometryKeepFrames; ++frame) {
        REQUIRE(bench.Apply());
    }

    bench.viewCount = 1;
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.Candidates().Size() == 2);
    CHECK(bench.SlotOf(0) == first && bench.SlotOf(1) == second && bench.RecordOf(0) == record);
    CHECK(cache.Pending().IsEmpty() && cache.Updates().Size() == 1 && cache.Updates()[0] == first);
    bench.BuildAll();

    const usize records = bench.instances.Records().Size();
    bench.viewCount = 0;
    for (uint64 frame = 0; frame <= RayGeometryKeepFrames; ++frame) {
        REQUIRE(bench.Apply());
    }

    CHECK(cache.Slot(first).state == RayGeometryState::Free);
    CHECK(cache.Slot(second).state == RayGeometryState::Free);
    bench.viewCount = 1;
    REQUIRE(bench.Apply());
    CHECK(cache.Pending().Size() == 2 && cache.Updates().IsEmpty());
    CHECK(bench.instances.Records().Size() == records);
}

// 히트의 묶음은 view와 component마다 따로이고, 요청할 때마다 그 LOD의 격자를 갖는다.
TEST(RaySceneTerrain_HitBinsBelongToTheView) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.viewCount = 2;
    bench.shadesHits = true;
    bench.lods[1][0] = 2.0f;
    REQUIRE(bench.AddPair());
    REQUIRE(bench.instances.Candidates().Size() == 4);
    CHECK(bench.hits.Count() == 4);
    for (usize index = 0; index < 4; ++index) {
        const uint32 second = bench.instances.Records()[bench.RecordOf(index)].y;
        CHECK((second & RayGeometryFlagMask) == RayGeometryCastShadow);
        const uint32 number = (second >> RayGeometryBinShift) - 1;
        REQUIRE(number < bench.hits.Count() && bench.hits.IsRequested(number));
        const RayHitBin& bin = bench.hits.Bin(number);
        CHECK(bin.key.view == (index < 2 ? FirstView : SecondView));
        CHECK(bin.key.row == index % 2 && bin.key.mesh.IsNull());
        CHECK(bin.key.material == renderer_test::DrawMaterialId);
        CHECK(bin.key.scene == bench.draw.scene.Id());
        CHECK(bin.terrain == bench.geometries.Slot(bench.SlotOf(index)).terrain);
    }

    const uint32 number =
        (bench.instances.Records()[bench.RecordOf(2)].y >> RayGeometryBinShift) - 1;
    CHECK(bench.hits.Bin(number).terrain.sideVertices == 16);
    bench.lods[1][0] = 1.0f;
    REQUIRE(bench.Apply());
    CHECK((bench.instances.Records()[bench.RecordOf(2)].y >> RayGeometryBinShift) - 1 == number);
    CHECK(bench.hits.Bin(number).terrain.sideVertices == 32);
}

// 마스크 component는 view마다 테이블을 받고, 다 구한 뒤 자기 기록에 자리가 적힌다.
TEST(RaySceneTerrain_MaskedRecordsPointToTheirTables) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.viewCount = 2;
    bench.material = MaskedMaterialId;
    REQUIRE(bench.AddPair());
    REQUIRE(bench.instances.Candidates().Size() == 4);
    CHECK(bench.opacity.TableCount() == 4);
    const auto placeOf = [&bench](usize candidate) noexcept {
        return bench.instances.Records()[bench.RecordOf(candidate)].w;
    };
    const auto evaluate = [&bench]() noexcept {
        uint32 count = 0;
        RayOpacityJob job;
        while (bench.opacity.NextJob(MaxRayTriangles, job)) {
            count += job.terrain.IsTerrain() && job.key.mesh.IsNull() ? 1u : 0u;
            bench.opacity.Accept(job);
        }

        return count;
    };
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(0) == 0 && placeOf(3) == 0);
    CHECK(evaluate() == 4);
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    for (usize index = 0; index < 4; ++index) {
        CHECK(placeOf(index) != 0);
        for (usize other = 0; other < index; ++other) {
            CHECK(placeOf(index) != placeOf(other));
        }
    }

    // 자기 LOD가 바뀌면 다 구할 때까지 막힌 면이고, 이웃의 LOD가 바뀌면 옛 테이블을 계속 쓴다.
    bench.lods[0][1] = 1.0f;
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(0) != 0 && placeOf(1) == 0);
    CHECK(bench.opacity.WaitingCount() == 1);
    CHECK(evaluate() == 4);
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(1) != 0);

    // 불투명 머티리얼로 바꾸면 자리가 없다.
    bench.material = renderer_test::DrawMaterialId;
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.materials = Span<const RenderMaterialId>(&bench.material, 1);
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(0) == 0 && placeOf(1) != 0);

    // 끄면 남은 자리도 지운다.
    bench.settings.opacity = false;
    bench.opacity.SetLimits(0, 1);
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(1) == 0 && bench.opacity.TableCount() == 0);
}

// 지형 테이블의 내용은 그 view의 지문에만 든다. 이웃의 LOD나 텍스처가 바뀌어 다시 구한 것이
// 드러나고, 다른 view가 움직여도 멈춘 view의 지문은 그대로다.
TEST(RaySceneTerrain_OpacityContentsBelongToTheView) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.viewCount = 2;
    bench.material = MaskedMaterialId;
    REQUIRE(bench.AddPair());
    uint64 textures = 1;
    uint64 contents[2] = {};
    const auto evaluate = [&]() noexcept {
        bench.opacity.RefreshTextures([&](RenderMaterialId) noexcept { return textures; });
        RayOpacityJob job;
        while (bench.opacity.NextJob(MaxRayTriangles, job)) {
            bench.opacity.Accept(job);
        }

        const bool applied = bench.instances.ApplyOpacity(bench.opacity).IsOk();
        const Span<const RaySceneViewInstances> views = bench.instances.Views();
        for (usize index = 0; index < 2 && applied && views.Size() == 2; ++index) {
            contents[index] = views[index].opacityContents;
        }

        return applied && views.Size() == 2;
    };
    REQUIRE(evaluate());
    const uint64 first[2] = {contents[0], contents[1]};
    REQUIRE(bench.Apply() && evaluate());
    CHECK(contents[0] == first[0] && contents[1] == first[1]);

    // 첫 view의 카메라만 움직였다.
    bench.lods[0][1] = 1.0f;
    REQUIRE(bench.Apply() && evaluate());
    CHECK(contents[0] != first[0] && contents[1] == first[1]);

    const uint64 moved = contents[0];
    textures = 2;
    REQUIRE(bench.Apply() && evaluate());
    CHECK(contents[0] != moved && contents[1] != first[1]);
}

// 숨긴 component와 그림자 설정이 마스크를 정하고, 끈 설정과 LOD가 없는 view에는 지형이 없다.
TEST(RaySceneTerrain_MasksFollowTheTerrainFlags) {
    Bench bench;
    REQUIRE(bench.ready);
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.castShadow = true;
    const RenderTerrainAdd add{Terrain(0), desc};
    SceneChangeList changes;
    changes.terrainAdds = Span<const RenderTerrainAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    CHECK(bench.MaskOf(0) == (SeenMask | ShadowMask));
    desc.visibleInMainPass = false;
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    CHECK(bench.MaskOf(0) == ShadowMask);
    desc.castShadow = false;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.instances.Candidates().IsEmpty());
    desc.visibleInMainPass = true;
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    CHECK(bench.MaskOf(0) == SeenMask);

    // 간접 조명에서 뺀 지형은 경로 추적의 간접 광선에만 보이지 않는다(Renderer 37.5s절 RDD168).
    desc.affectDynamicIndirectLighting = false;
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    CHECK(bench.MaskOf(0) == (SeenMask & ~uint32{RayMaskPathIndirect}));
    desc.visibleInMainPass = false;
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.instances.Candidates().IsEmpty());
    desc.visibleInMainPass = true;
    desc.affectDynamicIndirectLighting = true;

    // 거리 상한을 넘은 component는 뺀 수에 든다.
    desc.bounds.origin = Vec3d(1.0e6, 0.0, 0.0);
    REQUIRE(bench.Change(0, desc));
    CHECK(bench.instances.Candidates().IsEmpty() && bench.instances.Views()[0].culled == 1);
    bench.settings.cullingRadius = 1.0e7;
    bench.settings.cullingAngleDegrees = 0.0;
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 1);

    bench.settings.terrain = false;
    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().IsEmpty());
    bench.settings.terrain = true;
    const RenderTerrainId id = Terrain(0);
    SceneChangeList removal;
    removal.terrainRemoves = Span<const RenderTerrainId>(&id, 1);
    REQUIRE(bench.Apply(removal));
    CHECK(bench.instances.Candidates().IsEmpty());
}

// 가상 텍스처에만 그리는 component는 장면에서 빠진다. 다른 view가 보이라고 해서 남으면 이
// view에서는 화면에서 나간 광선에만 보이지 않는다(메시와 같다).
TEST(RaySceneTerrain_VirtualTextureOnlyTerrainLeavesCameraRays) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.viewCount = 2;
    const RenderVirtualTextureId texture{AssetId{Guid{0x5254, 7}}};
    TerrainRenderDesc desc = TerrainAt(0.0);
    desc.castShadow = true;
    desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&texture, 1);
    desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::Never;
    const RenderTerrainAdd add{Terrain(0), desc};
    SceneChangeList changes;
    changes.terrainAdds = Span<const RenderTerrainAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.instances.Candidates().IsEmpty());

    bench.showsVirtualTexturePrimitives = true;
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.Candidates().Size() == 2);
    CHECK(bench.MaskOf(0) == (SeenMask | ShadowMask));
    CHECK(bench.MaskOf(1) == ((SeenMask | ShadowMask) & ~uint32{RayMaskCamera}));

    // 숨은 그림자만 드리운다.
    bench.showsVirtualTexturePrimitives = false;
    desc.virtualTexture.castHiddenShadow = true;
    REQUIRE(bench.Change(0, desc));
    REQUIRE(bench.instances.Candidates().Size() == 2);
    CHECK(bench.MaskOf(0) == ShadowMask && bench.MaskOf(1) == ShadowMask);
}

uint32 IndexAt(const Array<uint8>& bytes, usize index, uint32 indexBytes) noexcept {
    uint32 value = 0;
    for (uint32 byte = 0; byte < indexBytes; ++byte) {
        value |= static_cast<uint32>(bytes[index * indexBytes + byte]) << (byte * 8);
    }

    return value;
}

// 격자의 삼각형은 위(+Z)를 앞면으로 하고 사각형을 빠짐없이 한 번 덮는다. subsection은 정점을
// 나누지 않는다.
TEST(TerrainRayGrid_CoversEverySubsection) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    for (const uint32 side : {2u, 4u, 128u}) {
        constexpr uint32 Sides = 2;
        REQUIRE(BuildTerrainRayGrid(side, Sides, bytes));
        const uint32 vertices = TerrainRayGridVertices(side, Sides);
        const uint32 triangles = TerrainRayGridTriangles(side, Sides);
        // 정점 65536개부터 32 bit다.
        const uint32 indexBytes = side == 128 ? 4u : 2u;
        REQUIRE(bytes.Size() == usize{triangles} * 3 * indexBytes);
        int64 doubleArea = 0;
        bool inside = true;
        bool upward = true;
        for (uint32 triangle = 0; triangle < triangles; ++triangle) {
            int64 x[3];
            int64 y[3];
            uint32 subsection[3];
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 index = IndexAt(bytes, usize{triangle} * 3 + corner, indexBytes);
                inside = inside && index < vertices;
                subsection[corner] = index / (side * side);
                x[corner] = index % side;
                y[corner] = index / side % side;
            }

            inside = inside && subsection[0] == subsection[1] && subsection[1] == subsection[2];
            // cross(p2 - p0, p1 - p0)의 z다.
            const int64 area = (x[2] - x[0]) * (y[1] - y[0]) - (y[2] - y[0]) * (x[1] - x[0]);
            upward = upward && area == 1;
            doubleArea += area;
        }

        CHECK(inside && upward);
        CHECK(doubleArea == int64{triangles});
        CHECK(triangles == Sides * Sides * 2 * (side - 1) * (side - 1));
    }

    CHECK(!BuildTerrainRayGrid(1, 1, bytes) && bytes.IsEmpty());
    CHECK(!BuildTerrainRayGrid(8, 0, bytes));
}

} // namespace ray_scene_terrain_tests_file
