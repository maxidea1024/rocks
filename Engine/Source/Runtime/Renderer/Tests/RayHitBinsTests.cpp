#include "RaySceneTestBench.h"

#include <Renderer/RayHitBins.h>
#include <Renderer/RendererRayScenes.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::ray_scene_test;

namespace ray_hit_bins_tests_file {

RayHitBinKey MeshKey(uint32 mesh, uint32 section, uint32 material) noexcept {
    RayHitBinKey key;
    key.mesh = BoxMeshId(mesh);
    key.section = section;
    key.material = MaterialId(material);
    return key;
}

// 고른 인스턴스의 section번째 기록에 적힌 묶음이다. 없으면 NoRayHitBin이다.
uint32 BinOf(const Bench& bench, usize candidate, uint32 section = 0) noexcept {
    const uint32 second = bench.instances.Records()[bench.FirstRecordOf(candidate) + section].y;
    const uint32 number = second >> RayGeometryBinShift;
    return number != 0 ? number - 1 : NoRayHitBin;
}

// 같은 열쇠는 번호 하나를 함께 쓰고, 열쇠의 어느 값이 달라도 번호가 다르다.
TEST(RayHitBins_NumbersFollowTheKey) {
    SystemAllocator allocator;
    RayHitBins bins(allocator);
    bins.BeginRequests(1);
    RayHitBinRef first;
    RayHitBinRef same;
    REQUIRE(bins.Request(first, MeshKey(0, 0, 0)) && bins.Request(same, MeshKey(0, 0, 0)));
    CHECK(bins.NumberOf(first) == 0 && bins.NumberOf(same) == 0 && bins.Count() == 1);

    RayHitBinKey row = MeshKey(0, 0, 0);
    row.scene = Scene;
    row.row = 3;
    RayHitBinKey otherRow = row;
    otherRow.row = 4;
    RayHitBinKey otherScene = row;
    otherScene.scene.index = 9;
    RayHitBinKey view = row;
    view.view = MainView;
    RayHitBinKey spline = MeshKey(0, 0, 0);
    spline.splineMesh = true;
    const RayHitBinKey keys[] = {MeshKey(1, 0, 0),
                                 MeshKey(0, 1, 0),
                                 MeshKey(0, 0, 1),
                                 row,
                                 otherRow,
                                 otherScene,
                                 view,
                                 spline};
    uint32 expected = 1;
    for (const RayHitBinKey& key : keys) {
        RayHitBinRef ref;
        REQUIRE(bins.Request(ref, key));
        CHECK(bins.NumberOf(ref) == expected && bins.Bin(expected).key == key);
        ++expected;
    }

    CHECK(bins.NumberOf(RayHitBinRef{}) == NoRayHitBin);
}

// 번호는 요청이 끊긴 뒤 정한 프레임 동안 남고, 놓은 번호는 새 묶음이 쓴다.
TEST(RayHitBins_ReleaseAfterTheKeepFrames) {
    SystemAllocator allocator;
    RayHitBins bins(allocator);
    RayHitBinRef kept;
    RayHitBinRef dropped;
    bins.BeginRequests(1);
    REQUIRE(bins.Request(dropped, MeshKey(0, 0, 0)) && bins.Request(kept, MeshKey(1, 0, 0)));
    for (uint64 frame = 2; frame <= 1 + RayHitBinKeepFrames; ++frame) {
        bins.BeginRequests(frame);
        REQUIRE(bins.Request(kept, MeshKey(1, 0, 0)));
    }

    CHECK(bins.NumberOf(dropped) == 0 && !bins.IsRequested(0) && bins.IsRequested(1));
    bins.BeginRequests(2 + RayHitBinKeepFrames);
    CHECK(bins.NumberOf(dropped) == NoRayHitBin && bins.NumberOf(kept) == 1);
    CHECK(!bins.IsRequested(1));
    RayHitBinRef added;
    REQUIRE(bins.Request(added, MeshKey(2, 0, 0)));
    CHECK(bins.NumberOf(added) == 0 && bins.NumberOf(dropped) == NoRayHitBin);
    CHECK(bins.Count() == 2);

    // 지운 메시의 묶음은 바로 놓는다.
    bins.RemoveMesh(BoxMeshId(1));
    CHECK(bins.NumberOf(kept) == NoRayHitBin && bins.NumberOf(added) == 0);
    bins.Clear();
    CHECK(bins.Count() == 0 && bins.NumberOf(added) == NoRayHitBin);
}

// 상한을 넘는 구획은 번호가 없고, 자리가 나면 받는다.
TEST(RayHitBins_StopsAtTheLimit) {
    SystemAllocator allocator;
    RayHitBins bins(allocator);
    bins.BeginRequests(1);
    bool numbered = true;
    for (uint32 section = 0; section < MaxRayHitBins; ++section) {
        RayHitBinRef ref;
        const uint32 mesh = section == 0 ? 1u : 0u;
        numbered = numbered && bins.Request(ref, MeshKey(mesh, section, 0)).IsOk() &&
                   bins.NumberOf(ref) == section;
    }

    REQUIRE(numbered);
    RayHitBinRef extra;
    REQUIRE(bins.Request(extra, MeshKey(2, 0, 0)));
    CHECK(bins.NumberOf(extra) == NoRayHitBin && bins.Count() == MaxRayHitBins);
    bins.RemoveMesh(BoxMeshId(1));
    REQUIRE(bins.Request(extra, MeshKey(2, 0, 0)));
    CHECK(bins.NumberOf(extra) == 0);
}

// 정적 메시의 인스턴스들은 묶음을 함께 쓰고 skinned 행은 따로 쓴다. 기록의 flag는 그대로다.
TEST(RayHitBins_RecordsCarryTheBin) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.shadesHits = true;
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.Add(InstanceAddOf(1, TranslationOf(200.0))));
    RenderInstanceAdd skins[2] = {InstanceAddOf(2, TranslationOf(400.0)),
                                  InstanceAddOf(3, TranslationOf(600.0))};
    for (RenderInstanceAdd& add : skins) {
        add.desc.kind = RenderInstanceKind::SkinnedMesh;
        add.desc.mesh = BoxMeshId(2);
        REQUIRE(bench.Add(add));
    }

    REQUIRE(bench.instances.Candidates().Size() == 4);
    CHECK(BinOf(bench, 0) != NoRayHitBin && BinOf(bench, 0) == BinOf(bench, 1));
    CHECK(BinOf(bench, 2) != BinOf(bench, 0) && BinOf(bench, 3) != BinOf(bench, 0));
    CHECK(BinOf(bench, 2) != BinOf(bench, 3));
    CHECK(bench.hits.Bin(BinOf(bench, 0)).key == MeshKey(0, 0, OpaqueMaterial));
    CHECK(bench.hits.Bin(BinOf(bench, 2)).key.scene == Scene);
    CHECK(bench.hits.Bin(BinOf(bench, 2)).key.row != NoRayHitRow);

    // 지난 프레임과 같은 장면은 기록을 다시 올리지 않는다.
    bench.instances.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(bench.instances.DirtyRecords().IsEmpty());

    // 평가하는 view가 없으면 요청하지 않는다.
    bench.shadesHits = false;
    const uint32 number = BinOf(bench, 0);
    REQUIRE(bench.Apply());
    CHECK(!bench.hits.IsRequested(number));
}

// 구획마다 묶음이 다르고, 하늘 구획에는 없다. 반투명 구획은 경로 추적 view가 있을 때만 있다.
TEST(RayHitBins_OnlyShadedSectionsHaveBins) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.shadesHits = true;
    const RenderMaterialId ids[] = {MaterialId(MaskedMaterial), MaterialId(OpaqueMaterial),
                                    MaterialId(TranslucentMaterial)};
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    add.desc.mesh = BoxMeshId(1);
    add.desc.sectionMaterials = ids;
    REQUIRE(bench.Add(add));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    const uint32 masked = BinOf(bench, 0, 0);
    REQUIRE(masked != NoRayHitBin);
    CHECK(bench.hits.Bin(masked).key == MeshKey(1, 0, MaskedMaterial));
    CHECK(BinOf(bench, 0, 1) == NoRayHitBin && bench.hits.Count() == 1);
    const uint32 record = bench.FirstRecordOf(0);
    CHECK((bench.instances.Records()[record].y & RayGeometryMasked) != 0);
    CHECK((bench.instances.Records()[record + 1].y & RayGeometryTranslucent) != 0);

    bench.pathTraced = true;
    REQUIRE(bench.Apply());
    const uint32 translucent = BinOf(bench, 0, 1);
    REQUIRE(translucent != NoRayHitBin && translucent != BinOf(bench, 0, 0));
    CHECK(bench.hits.Bin(translucent).key == MeshKey(1, 2, TranslucentMaterial));
    bench.pathTraced = false;
    REQUIRE(bench.Apply());
    CHECK(BinOf(bench, 0, 1) == NoRayHitBin);
}

// 프로젝트가 셰이더를 쿠킹했을 때만, 히트의 표면을 보는 view가 있을 때만 묶음을 요청한다.
TEST(RendererRayScenes_HitMaterialsNeedCookedShaders) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    RendererRayScenes scenes(bench.allocator);
    ViewDesc view;
    view.id = MainView;
    view.cameraLocation = bench.origin;
    const auto update = [&]() noexcept {
        ++bench.frame;
        return scenes
            .Update(bench.scene, bench.gpu, bench.meshes, bench.materials,
                    Span<const ViewDesc>(&view, 1), {}, bench.frame)
            .IsOk();
    };

    RaySceneCaps caps;
    caps.supported = true;
    scenes.SetCaps(caps);
    view.raySceneVisualization = RaySceneVisualization::SurfaceNormal;
    REQUIRE(update());
    CHECK(!scenes.ViewShadesRayHits(view) && scenes.ViewTracesRays(view));
    CHECK(scenes.HitBins().Count() == 0);

    caps.hitMaterials = true;
    scenes.SetCaps(caps);
    view.raySceneVisualization = RaySceneVisualization::Masks;
    REQUIRE(update());
    CHECK(!scenes.ViewShadesRayHits(view) && scenes.HitBins().Count() == 0);
    for (uint8 mode = static_cast<uint8>(RaySceneVisualization::SurfaceDiffuse);
         mode <= LastRaySceneVisualization; ++mode) {
        view.raySceneVisualization = static_cast<RaySceneVisualization>(mode);
        REQUIRE(update());
        REQUIRE(scenes.ViewShadesRayHits(view) && scenes.HitBins().Count() == 1);
        CHECK(scenes.HitBins().IsRequested(0));
    }

    scenes.RemoveMesh(BoxMeshId(0));
    CHECK(!scenes.HitBins().IsRequested(0));
}

// 히트를 비추는 Radia view도 머티리얼의 묶음을 요청한다(8.4.5절). 쿠킹한 셰이더가 없으면 surface
// cache로 돌아가고 광선은 그대로 쏜다.
TEST(RendererRayScenes_HitLitRadiaViewsRequestMaterials) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    RendererRayScenes scenes(bench.allocator);
    IndirectLightingCaps lighting;
    lighting.radiaImplemented = lighting.radiaDevice = lighting.meshDistanceFields = true;
    lighting.radiaReflectionsImplemented = true;
    scenes.SetIndirectLightingCaps(lighting);
    ViewDesc view;
    view.id = MainView;
    view.cameraLocation = bench.origin;
    view.renderPath = RenderPath::Deferred;
    view.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::Radia;
    view.post.reflectionMethod = ReflectionMethod::Radia;
    const IndirectLightingResolution methods =
        ResolveIndirectLightingMethods(view.post, view.renderPath, lighting);
    const auto update = [&]() noexcept {
        ++bench.frame;
        return scenes
            .Update(bench.scene, bench.gpu, bench.meshes, bench.materials,
                    Span<const ViewDesc>(&view, 1), {}, bench.frame)
            .IsOk();
    };

    RaySceneCaps caps;
    caps.supported = true;
    scenes.SetCaps(caps);
    RadiaRayTracingSettings settings;
    settings.lighting = RadiaRayLighting::HitLightingForReflections;
    scenes.SetRadia(settings);
    REQUIRE(update());
    CHECK(scenes.ViewTracesRays(view));
    CHECK(!scenes.ViewShadesRayHits(view) && !scenes.ShadesIndirectHits(methods, view.post.radia));
    CHECK(scenes.HitBins().Count() == 0);

    caps.hitMaterials = true;
    scenes.SetCaps(caps);
    scenes.SetRadia(RadiaRayTracingSettings{});
    REQUIRE(update());
    CHECK(!scenes.ViewShadesRayHits(view) && scenes.HitBins().Count() == 0);

    scenes.SetRadia(settings);
    REQUIRE(update());
    CHECK(scenes.ViewShadesRayHits(view) && scenes.ShadesIndirectHits(methods, view.post.radia));
    REQUIRE(scenes.HitBins().Count() == 1);
    CHECK(scenes.HitBins().IsRequested(0));
}

} // namespace ray_hit_bins_tests_file
