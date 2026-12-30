#include "RaySceneTestBench.h"

#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/RayVertexDeformer.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

// 광선 추적 장면의 움직이는 표면 시험이다(Docs/Design/RayScene 4.7절): 표면의 갈래, 인스턴스마다의
// BLAS 칸, 갱신 목록과 다시 빌드, 정점 stream의 레코드, 설정.
using namespace rocks;
using namespace rocks::render;

namespace ray_scene_deform_tests_file {

using namespace ray_scene_test;

RenderInstanceAdd SkinnedAddOf(uint32 index, const Mat4d& localToWorld,
                               uint32 generation = 1) noexcept {
    RenderInstanceAdd add = InstanceAddOf(index, localToWorld, PlainInstanceFlags, BoxMeshId(2));
    add.id = InstanceId(index, generation);
    add.desc.kind = RenderInstanceKind::SkinnedMesh;
    return add;
}

RenderInstanceAdd WavingAddOf(uint32 index, const Mat4d& localToWorld) noexcept {
    static constexpr RenderMaterialId Waving = MaterialId(WavingMaterial);
    RenderInstanceAdd add = InstanceAddOf(index, localToWorld);
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&Waving, 1);
    return add;
}

// 표면의 갈래: skinned는 설정이 켜져 있을 때만 들어가고, WPO 메시는 설정과 가까운 view까지의
// 거리로 갈린다.
TEST(RaySceneInstances_SurfaceFollowsTheSettings) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.settings.worldOffsetRadius = 1000.0;
    RenderInstanceAdd still = WavingAddOf(3, TranslationOf(0.0));
    still.desc.evaluateWorldPositionOffset = false;
    // 카메라는 x = -500에 있고 경계 구의 반지름은 86.6이다.
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.Add(SkinnedAddOf(1, TranslationOf(0.0))));
    REQUIRE(bench.Add(WavingAddOf(2, TranslationOf(580.0))));
    REQUIRE(bench.Add(still));
    REQUIRE(bench.Add(WavingAddOf(4, TranslationOf(590.0))));
    const RaySceneViewDesc view = ViewAt(bench.origin);
    const RaySceneViewDesc views[] = {ViewAt(Vec3d(-5000.0, 0.0, 0.0)), view};
    const auto kindOf = [&](uint32 row) noexcept {
        return RaySurfaceOf(bench.scene, row, Span<const RaySceneViewDesc>(&view, 1),
                            bench.settings);
    };
    CHECK(kindOf(0) == RaySurfaceKind::Shared);
    CHECK(kindOf(1) == RaySurfaceKind::Deformed);
    CHECK(kindOf(2) == RaySurfaceKind::Deformed);
    CHECK(kindOf(3) == RaySurfaceKind::Shared);
    CHECK(kindOf(4) == RaySurfaceKind::Shared);
    // view 하나만 가까워도 평가한다.
    CHECK(RaySurfaceOf(bench.scene, 2, views, bench.settings) == RaySurfaceKind::Deformed);
    CHECK(RaySurfaceOf(bench.scene, 2, Span<const RaySceneViewDesc>(views, 1), bench.settings) ==
          RaySurfaceKind::Shared);

    bench.settings.worldOffsetRadius = 0.0;
    CHECK(kindOf(4) == RaySurfaceKind::Deformed);
    bench.settings.worldOffset = RayWorldOffsetMode::Undeformed;
    CHECK(kindOf(4) == RaySurfaceKind::Shared);
    bench.settings.worldOffset = RayWorldOffsetMode::Exclude;
    CHECK(kindOf(4) == RaySurfaceKind::None);
    // 평가하지 않는 WPO 메시는 정적 메시와 같다.
    CHECK(kindOf(3) == RaySurfaceKind::Shared);
    CHECK(kindOf(1) == RaySurfaceKind::Deformed);
    bench.settings.skinnedMeshes = false;
    CHECK(kindOf(1) == RaySurfaceKind::None);

    REQUIRE(bench.Apply());
    CHECK(bench.instances.Candidates().Size() == 2);
}

// 움직이는 인스턴스는 같은 메시여도 저마다 칸을 갖고, 움직이지 않는 인스턴스는 하나를 나눠 쓴다.
TEST(RaySceneInstances_DeformingInstancesOwnTheirGeometry) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {
        InstanceAddOf(0, TranslationOf(0.0)), InstanceAddOf(1, TranslationOf(100.0)),
        WavingAddOf(2, TranslationOf(200.0)), SkinnedAddOf(3, TranslationOf(300.0)),
        SkinnedAddOf(4, TranslationOf(400.0))};
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.Apply(changes));
    const Span<const RayInstanceCandidate> candidates = bench.instances.Candidates();
    REQUIRE(candidates.Size() == 5);
    CHECK(candidates[0].geometry == candidates[1].geometry);
    RayGeometryCache& cache = bench.geometries;
    REQUIRE(cache.Pending().Size() == 4 && cache.Updates().IsEmpty());
    for (uint32 row = 2; row < 5; ++row) {
        const RayGeometry& geometry = cache.Slot(candidates[row].geometry);
        CHECK(geometry.deformed && geometry.row == row);
        CHECK(geometry.gpuRow == bench.gpu.GpuRowOf(row));
        CHECK(geometry.mesh == BoxMeshId(row == 2 ? 0 : 2));
        for (uint32 other = 0; other < row; ++other) {
            CHECK(candidates[other].geometry != candidates[row].geometry);
        }
    }

    CHECK(!cache.Slot(candidates[0].geometry).deformed);

    // 다음 적용에서도 같은 칸이다.
    const uint32 kept = candidates[3].geometry;
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.Candidates().Size() == 5);
    CHECK(bench.instances.Candidates()[3].geometry == kept);
}

// 빌드한 뒤에는 프레임마다 한 번 갱신하고, 갱신하지 않은 프레임에는 장면에 넣지 않는다.
TEST(RayGeometryCache_UpdatesDeformedGeometryEveryFrame) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.Add(SkinnedAddOf(1, TranslationOf(100.0))));
    RayGeometryCache& cache = bench.geometries;
    REQUIRE(cache.Pending().Size() == 2);
    const uint32 shared = bench.instances.Candidates()[0].geometry;
    const uint32 deformed = bench.instances.Candidates()[1].geometry;
    CHECK(!cache.IsCurrent(deformed));
    cache.MarkBuilt(shared);
    cache.MarkBuilt(deformed);
    CHECK(cache.IsCurrent(shared) && cache.IsCurrent(deformed));

    // 같은 프레임의 다른 장면은 갱신하지 않는다.
    cache.BeginRequests(bench.frame);
    RayDeformedGeometryRef ref{deformed, cache.Slot(deformed).serial};
    const RenderMesh* mesh = bench.meshes.Find(BoxMeshId(2));
    REQUIRE(mesh != nullptr);
    REQUIRE(cache.RequestDeformed(ref, BoxMeshId(2), *mesh, 1, 1, bench.frame));
    CHECK(cache.Updates().IsEmpty());

    REQUIRE(bench.Apply());
    REQUIRE(cache.Updates().Size() == 1 && cache.Updates()[0] == deformed);
    CHECK(cache.Pending().IsEmpty() && cache.UpdatedCount() == 0);
    CHECK(cache.IsCurrent(shared) && !cache.IsCurrent(deformed));
    cache.MarkUpdated(deformed);
    CHECK(cache.IsCurrent(deformed));
    CHECK(cache.UpdatedCount() == 1 && cache.UpdatedTriangles() == 12);

    // 갱신하지 못한 내용은 버리고 같은 적용에서 다시 빌드한다.
    REQUIRE(bench.Apply());
    REQUIRE(cache.Updates().Size() == 1);
    CHECK(cache.UpdatedCount() == 0);
    cache.MarkLost(deformed);
    CHECK(cache.Updates().IsEmpty());
    REQUIRE(cache.Pending().Size() == 1 && cache.Pending()[0] == deformed);
    CHECK(!cache.IsCurrent(deformed));
    cache.MarkBuilt(deformed);
    CHECK(cache.IsCurrent(deformed));

    // 지운 메시의 칸은 목록에서도 빠진다.
    REQUIRE(bench.Apply());
    REQUIRE(cache.Updates().Size() == 1);
    cache.RemoveMesh(BoxMeshId(2));
    CHECK(cache.Updates().IsEmpty() && cache.Slot(deformed).state == RayGeometryState::Free);
}

// 메시가 바뀐 인스턴스는 옛 칸을 바로 놓는다. 놓은 칸의 번호로는 다른 인스턴스의 칸을 얻지 못한다.
TEST(RayGeometryCache_DeformedGeometryFollowsItsMesh) {
    Bench bench;
    REQUIRE(bench.ready);
    RayGeometryCache& cache = bench.geometries;
    const RenderMesh* single = bench.meshes.Find(BoxMeshId(0));
    const RenderMesh* split = bench.meshes.Find(BoxMeshId(1));
    REQUIRE(single != nullptr && split != nullptr);
    cache.BeginRequests(1);
    RayDeformedGeometryRef first;
    RayDeformedGeometryRef second;
    REQUIRE(cache.RequestDeformed(first, BoxMeshId(0), *single, 0, 0, 1));
    REQUIRE(cache.RequestDeformed(second, BoxMeshId(0), *single, 1, 1, 1));
    CHECK(first.slot != second.slot && cache.Pending().Size() == 2);
    // 같은 적용의 다른 view가 다시 요청해도 한 번만 센다.
    REQUIRE(cache.RequestDeformed(first, BoxMeshId(0), *single, 0, 0, 1));
    CHECK(cache.Pending().Size() == 2);

    const RayDeformedGeometryRef stale = first;
    REQUIRE(cache.RequestDeformed(first, BoxMeshId(1), *split, 0, 0, 1));
    CHECK(first.serial != stale.serial);
    CHECK(cache.Slot(first.slot).mesh == BoxMeshId(1) && cache.Slot(first.slot).sectionCount == 2);
    CHECK(cache.Pending().Size() == 2);
    RayDeformedGeometryRef other = stale;
    REQUIRE(cache.RequestDeformed(other, BoxMeshId(0), *single, 2, 2, 1));
    CHECK(other.slot != first.slot && other.slot != second.slot && other.serial != stale.serial);
}

// 행을 이어받은 인스턴스는 새 칸을 얻고, 옛 칸은 요청이 끊긴 뒤 놓인다.
TEST(RaySceneInstances_ReusedRowsGetNewDeformedGeometry) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(SkinnedAddOf(0, TranslationOf(0.0))));
    RayGeometryCache& cache = bench.geometries;
    const uint32 old = bench.instances.Candidates()[0].geometry;
    cache.MarkBuilt(old);
    REQUIRE(bench.Remove(0));
    CHECK(cache.Updates().IsEmpty());
    REQUIRE(bench.Add(SkinnedAddOf(0, TranslationOf(0.0), 2)));
    REQUIRE(bench.instances.Candidates().Size() == 1);
    CHECK(bench.instances.Candidates()[0].geometry != old);
    CHECK(cache.Slot(old).state == RayGeometryState::Built);
    for (uint64 frame = 0; frame < RayGeometryKeepFrames; ++frame) {
        REQUIRE(bench.Apply());
    }

    CHECK(cache.Slot(old).state == RayGeometryState::Free);
}

// 빌드하기로 했지만 아직 기록하지 않은 칸도 상한에 든다.
TEST(RayGeometryCache_PlannedBuildsUseTheBudget) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.geometries.SetTriangleBudget(24);
    REQUIRE(bench.Add(SkinnedAddOf(0, TranslationOf(0.0))));
    const RayGeometryCache& cache = bench.geometries;
    REQUIRE(cache.Pending().Size() == 1);
    const uint32 slot = cache.Pending()[0];
    CHECK(cache.CanBuild(slot, 1, 12) && !cache.CanBuild(slot, 1, 13));
    CHECK(cache.CanBuild(slot, 0, 0));
}

// 레코드의 칸은 location 둘씩 (offset, stride | 형식 << 16)이다. 없는 UV는 마지막 UV를 되풀이한다.
TEST(RayVertexDeformer_EncodesTheVertexStreams) {
    using graphics::VertexFormat;
    SystemAllocator allocator;
    BoxMesh box(50.0);
    const RenderBufferRef buffer = box.stream.buffer;
    RenderVertexStreamDesc streams[] = {
        {buffer, 0, 12, VertexFormat::Float3, RenderMeshPositionLocation},
        {buffer, 100, 8, VertexFormat::Byte4Snorm, MaterialTangentLocation},
        {buffer, 104, 8, VertexFormat::Byte4Snorm, MaterialNormalLocation},
        {buffer, 200, 8, VertexFormat::Half2, MaterialFirstTexCoordLocation},
        {buffer, 204, 8, VertexFormat::Half2, MaterialFirstTexCoordLocation + 1},
        {buffer, 300, 4, VertexFormat::Bgra8Unorm, MaterialColorLocation}};
    box.desc.streams = streams;
    box.desc.vertexCount = 8;
    shader::ShaderUint4 out[RayDeformStreamUint4Count];
    const auto encode = [&]() noexcept {
        RenderMeshTable meshes(allocator);
        return meshes.Add(BoxMeshId(), box.desc).IsOk() &&
               EncodeRayDeformStreams(*meshes.Find(BoxMeshId()), out);
    };
    const auto packed = [](uint32 stride, VertexFormat format) noexcept {
        return stride | (static_cast<uint32>(format) << 16);
    };
    REQUIRE(encode());
    CHECK(out[0].x == 0 && out[0].y == packed(12, VertexFormat::Float3));
    CHECK(out[0].z == 100 && out[0].w == packed(8, VertexFormat::Byte4Snorm));
    CHECK(out[1].x == 104 && out[1].y == packed(8, VertexFormat::Byte4Snorm));
    CHECK(out[1].z == 200 && out[1].w == packed(8, VertexFormat::Half2));
    CHECK(out[2].x == 204 && out[2].y == packed(8, VertexFormat::Half2));
    CHECK(out[2].z == 204 && out[2].w == out[2].y);
    CHECK(out[3].x == 204 && out[3].y == out[2].y);
    CHECK(out[3].z == 300 && out[3].w == packed(4, VertexFormat::Bgra8Unorm));
    CHECK(out[4].x == 0 && out[4].y == 0 && out[4].z == 0 && out[4].w == 0);
    CHECK(out[5].y == 0 && out[5].w == 0);

    // 셰이더가 읽지 못하는 메시다: 다른 버퍼, 4 byte로 나누어지지 않는 간격, 모르는 형식.
    streams[5].buffer = RenderBufferRef{SlotHandle{7, 1}};
    CHECK(!encode());
    streams[5].buffer = buffer;
    streams[5].stride = 6;
    CHECK(!encode());
    streams[5].stride = 4;
    streams[5].format = VertexFormat::UByte4;
    CHECK(!encode());
    streams[5].format = VertexFormat::Bgra8Unorm;
    CHECK(encode());
}

// 설정은 CVar에서 온다.
TEST(RaySceneSettings_DeformingSurfacesFromCVars) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(RendererSystemSettingsFromCVars().rayScene == RaySceneSettings{});
    }

    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.ray_scene.skinned_meshes", "false"},
        {"render.ray_scene.wpo", "2"},
        {"render.ray_scene.wpo_radius", "250"},
        {"render.ray_scene.instanced_meshes", "false"},
        {"render.ray_scene.spline_meshes", "false"},
        {"render.ray_scene.terrain", "false"},
        {"render.ray_scene.terrain_lod_bias", "3"},
        {"render.ray_scene.terrain_wpo_lod", "-1"},
        {"render.ray_scene.opacity.enabled", "false"},
        {"render.ray_scene.opacity.memory_megabytes", "16"},
        {"render.ray_scene.opacity.evaluations_per_frame", "5000"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const RaySceneSettings settings = RendererSystemSettingsFromCVars().rayScene;
    CHECK(!settings.skinnedMeshes && settings.worldOffset == RayWorldOffsetMode::Undeformed);
    CHECK(settings.worldOffsetRadius == 250.0);
    CHECK(!settings.instancedMeshes && !settings.splineMeshes);
    CHECK(!settings.terrain && settings.terrainLodBias == 3 && settings.terrainWpoLastLod == -1);
    CHECK(!settings.opacity && settings.opacityMemoryMegabytes == 16 &&
          settings.opacityEvaluationsPerFrame == 5000);
}

} // namespace ray_scene_deform_tests_file
