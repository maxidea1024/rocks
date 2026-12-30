#include "RendererTestMaterials.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/Renderer.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TerrainSharedGeometry.h>
#include <Renderer/TerrainVoxelPatch.h>
#include <Renderer/TerrainVoxels.h>
#include <Renderer/VoxelConeTracing.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// TNR1d3c 시험이다(Docs/Design/Renderer 45.2.12절): 페이지에 voxel화하는 지형 조각이 정점 셰이더가
// 그리는 메시와 같은 voxel을 내는가, 조각의 범위와 heightmap mip, voxel 태양 그림자의 지형이 voxel
// LOD 블록을 쓰는가.
using namespace rocks;

namespace terrain_voxel_patch_tests_file {

using render::TerrainRenderDesc;
using render::TerrainVoxelPatch;
using render::VoxelConeTracingSettings;

namespace {

constexpr int32 SubsectionQuads = 31;
constexpr int32 SubsectionTexels = SubsectionQuads + 1;
constexpr int32 Subsections = 2;
constexpr int32 ComponentQuads = SubsectionQuads * Subsections;
constexpr int32 MaxLod = 4;
// heightmap은 component 여럿이 나눠 쓰는 크기이고 시험 component는 그 가운데에 놓인다.
constexpr int32 HeightmapWidth = 256;
constexpr int32 HeightmapHeight = 128;
constexpr int32 HeightmapOffsetX = 128;
constexpr int32 HeightmapOffsetY = 64;
constexpr usize BrickVoxels =
    static_cast<usize>(render::VoxelBrickSize) * render::VoxelBrickSize * render::VoxelBrickSize;
// 경계에 걸린 voxel(판정이 float 반올림으로 갈릴 수 있음)을 견주지 않는 폭이다.
constexpr double OverlapMargin = 1.0e-3;

// 회전·비균등 scale·이동이 있는 component다(칸 100 × 140 cm, 높이 단위 60 cm).
TerrainRenderDesc PatchTerrain() noexcept {
    TerrainRenderDesc desc;
    desc.componentSizeQuads = ComponentQuads;
    desc.subsectionSizeQuads = SubsectionQuads;
    desc.numSubsections = Subsections;
    const double angle = 0.4;
    const double sine = math::Sin(angle);
    const double cosine = math::Cos(angle);
    Mat4d transform = Mat4d::Translation(Vec3d(-2300.0, 1700.0, 90.0));
    transform.m[0] = 100.0 * cosine;
    transform.m[1] = 100.0 * sine;
    transform.m[4] = -140.0 * sine;
    transform.m[5] = 140.0 * cosine;
    transform.m[10] = 60.0;
    desc.localToWorld = transform;
    desc.heightmapSize = IntVec2(HeightmapWidth, HeightmapHeight);
    desc.heightmapScaleBias = Vec4(1.0f / HeightmapWidth, 1.0f / HeightmapHeight,
                                   static_cast<float>(HeightmapOffsetX) / HeightmapWidth,
                                   static_cast<float>(HeightmapOffsetY) / HeightmapHeight);
    desc.lastLodIndex = MaxLod;
    return desc;
}

// heightmap mip 사슬의 local 높이다. mip마다 서로 다른 난수라 mip이나 texel을 잘못 고르면 드러난다.
struct HeightMips {
    explicit HeightMips(Allocator& allocator) noexcept
        : mips{Array<float>(allocator), Array<float>(allocator), Array<float>(allocator),
               Array<float>(allocator), Array<float>(allocator)} {
        uint32 random = 4242u;
        for (int32 mip = 0; mip <= MaxLod; ++mip) {
            const usize texels =
                static_cast<usize>(HeightmapWidth >> mip) * (HeightmapHeight >> mip);
            ready = ready && mips[mip].TryResize(texels).IsOk();
            for (float& height : mips[mip]) {
                random = random * 1664525u + 1013904223u;
                height = static_cast<float>(random >> 24) / 32.0f - 4.0f;
            }
        }
    }

    double At(int32 mip, int32 x, int32 y) const noexcept {
        return mips[mip][static_cast<usize>(y * (HeightmapWidth >> mip) + x)];
    }

    Array<float> mips[MaxLod + 1];
    bool ready = true;
};

Vec3d ToVoxel(const render::VoxelLocalToVoxel& transform, const Vec3d& local) noexcept {
    double out[3] = {};
    for (uint32 row = 0; row < 3; ++row) {
        const Vec4d& r = transform.rows[row];
        out[row] = r.x * local.x + r.y * local.y + r.z * local.z + r.w;
    }

    return Vec3d(out[0], out[1], out[2]);
}

// 정점 셰이더(TerrainVertexFetch.rsh ComputeTerrainVertex — morph 없는 정수 LOD)가 공유 기하의
// 정점을 옮긴 삼각형 목록이다. 조각 계산과 식을 나눠 갖지 않는다.
bool MeshTriangles(const TerrainRenderDesc& desc, const render::TerrainSharedGeometry& geometry,
                   const HeightMips& heights, uint32 lod,
                   const render::VoxelLocalToVoxel& transform, Array<Vec3d>& out) noexcept {
    out.Clear();
    const render::TerrainLodIndexRange range = geometry.lods[lod];
    const uint16* indices = reinterpret_cast<const uint16*>(geometry.indices.Data());
    for (uint32 index = range.first; index < range.first + range.count; ++index) {
        const uint8* vertex =
            geometry.vertices.Data() + indices[index] * render::TerrainVertexStride;
        const double verts = SubsectionTexels / static_cast<double>(1u << lod);
        const double positionX = vertex[0] * SubsectionQuads / (verts - 1.0);
        const double positionY = vertex[1] * SubsectionQuads / (verts - 1.0);
        const double u = positionX * desc.heightmapScaleBias.x + desc.heightmapScaleBias.z +
                         0.5 * desc.heightmapScaleBias.x +
                         vertex[2] * (static_cast<double>(SubsectionTexels) / HeightmapWidth);
        const double v = positionY * desc.heightmapScaleBias.y + desc.heightmapScaleBias.w +
                         0.5 * desc.heightmapScaleBias.y +
                         vertex[3] * (static_cast<double>(SubsectionTexels) / HeightmapHeight);
        const double height = heights.At(
            static_cast<int32>(lod), static_cast<int32>(math::Floor(u * (HeightmapWidth >> lod))),
            static_cast<int32>(math::Floor(v * (HeightmapHeight >> lod))));
        const Vec3d local(positionX + vertex[2] * SubsectionQuads,
                          positionY + vertex[3] * SubsectionQuads, height);
        if (!out.TryPushBack(ToVoxel(transform, local))) {
            return false;
        }
    }

    return true;
}

// 셰이더 VoxelizeTerrain.rsf가 조각에서 만드는 삼각형 목록이다(texel 계산은 float).
bool PatchTriangles(Span<const TerrainVoxelPatch> patches, const HeightMips& heights,
                    Array<Vec3d>& out) noexcept {
    out.Clear();
    for (const TerrainVoxelPatch& patch : patches) {
        const auto vertex = [&](int32 x, int32 y) noexcept {
            const float lodX = static_cast<float>(x) * patch.quadSize;
            const float lodY = static_cast<float>(y) * patch.quadSize;
            const double height = heights.At(
                static_cast<int32>(patch.mip),
                static_cast<int32>(math::Floor(lodX * patch.texelScale.x + patch.texelBias.x)),
                static_cast<int32>(math::Floor(lodY * patch.texelScale.y + patch.texelBias.y)));
            return ToVoxel(patch.localToVoxel, Vec3d(patch.subsectionOrigin.x + lodX,
                                                     patch.subsectionOrigin.y + lodY, height));
        };
        for (int32 y = 0; y < patch.quadCount.y; ++y) {
            for (int32 x = 0; x < patch.quadCount.x; ++x) {
                const int32 quadX = patch.firstQuad.x + x;
                const int32 quadY = patch.firstQuad.y + y;
                const Vec3d p00 = vertex(quadX, quadY);
                const Vec3d p10 = vertex(quadX + 1, quadY);
                const Vec3d p01 = vertex(quadX, quadY + 1);
                const Vec3d p11 = vertex(quadX + 1, quadY + 1);
                const Vec3d triangles[] = {p00, p11, p10, p00, p01, p11};
                for (const Vec3d& corner : triangles) {
                    if (!out.TryPushBack(corner)) {
                        return false;
                    }
                }
            }
        }
    }

    return true;
}

VoxelConeTracingSettings PatchSettings() noexcept {
    VoxelConeTracingSettings settings;
    settings.levels = 4;
    settings.pagesPerAxis = 32;
    return settings;
}

int32 CountQuads(Span<const TerrainVoxelPatch> patches) noexcept {
    int32 quads = 0;
    for (const TerrainVoxelPatch& patch : patches) {
        quads += patch.quadCount.x * patch.quadCount.y;
    }

    return quads;
}

} // namespace

// component가 지나는 페이지마다, 조각의 삼각형이 만든 voxel이 메시 전체가 만든 voxel과 같다. 조각은
// 메시의 일부 칸만 쓴다. 페이지를 넓게 돌아 subsection 경계와 component 가장자리를 지난다.
TEST(TerrainVoxelPatches_VoxelsMatchMesh) {
    SystemAllocator allocator;
    const HeightMips heights(allocator);
    REQUIRE(heights.ready);
    render::TerrainSharedGeometry geometry(allocator);
    REQUIRE(render::BuildTerrainSharedGeometry(SubsectionQuads, Subsections, geometry));
    REQUIRE(!geometry.use32BitIndices);
    const TerrainRenderDesc desc = PatchTerrain();
    const VoxelConeTracingSettings settings = PatchSettings();
    Array<TerrainVoxelPatch> patches(allocator);
    Array<Vec3d> meshTriangles(allocator);
    Array<Vec3d> patchTriangles(allocator);
    Array<uint8> meshOpacity(allocator);
    Array<uint8> meshAmbiguous(allocator);
    Array<uint8> patchOpacity(allocator);
    Array<uint8> patchAmbiguous(allocator);
    REQUIRE(meshOpacity.TryResize(BrickVoxels) && meshAmbiguous.TryResize(BrickVoxels) &&
            patchOpacity.TryResize(BrickVoxels) && patchAmbiguous.TryResize(BrickVoxels));

    uint32 mismatches = 0;
    uint32 solid = 0;
    uint32 solidPages = 0;
    uint32 partialPages = 0;
    const int32 allQuads[MaxLod + 1] = {62 * 62, 30 * 30, 14 * 14, 6 * 6, 2 * 2};
    for (uint32 level = 0; level < settings.levels; ++level) {
        const double pageSize = render::VoxelPageSizeOfLevel(settings, level);
        for (uint32 lod = level; lod <= level + 1; ++lod) {
            // component 네 귀퉁이와 가운데, subsection 경계를 지나는 점들의 페이지다.
            for (int32 sample = 0; sample < 9; ++sample) {
                const Vec3d local((sample % 3) * (ComponentQuads / 2.0),
                                  (sample / 3) * (ComponentQuads / 2.0), 0.0);
                const Vec3d world = desc.localToWorld.TransformPoint(local);
                const IntVec3 page(static_cast<int32>(math::Floor(world.x / pageSize)),
                                   static_cast<int32>(math::Floor(world.y / pageSize)),
                                   static_cast<int32>(math::Floor(world.z / pageSize)));
                patches.Clear();
                REQUIRE(render::AppendTerrainVoxelPatches(desc, lod, settings, level, page,
                                                          IntVec3(16, 32, 48), patches));
                REQUIRE(!patches.IsEmpty() && patches.Size() <= Subsections * Subsections);
                for (const TerrainVoxelPatch& patch : patches) {
                    CHECK(patch.mip == lod && patch.brickOrigin == IntVec3(16, 32, 48));
                    CHECK(patch.quadCount.x > 0 && patch.quadCount.y > 0);
                }

                partialPages += CountQuads(patches.View()) < allQuads[lod] ? 1u : 0u;
                REQUIRE(MeshTriangles(desc, geometry, heights, lod,
                                      render::ComputeVoxelLocalToVoxel(settings, level, page,
                                                                       desc.localToWorld),
                                      meshTriangles) &&
                        PatchTriangles(patches.View(), heights, patchTriangles));
                REQUIRE(render::ComputeVoxelizeReference(meshTriangles.View(), OverlapMargin,
                                                         meshOpacity.View(), meshAmbiguous.View()));
                REQUIRE(render::ComputeVoxelizeReference(patchTriangles.View(), OverlapMargin,
                                                         patchOpacity.View(),
                                                         patchAmbiguous.View()));
                uint32 pageSolid = 0;
                for (usize voxel = 0; voxel < BrickVoxels; ++voxel) {
                    pageSolid += meshOpacity[voxel];
                    mismatches += meshAmbiguous[voxel] == 0 && patchAmbiguous[voxel] == 0 &&
                                          meshOpacity[voxel] != patchOpacity[voxel]
                                      ? 1u
                                      : 0u;
                }

                solid += pageSolid;
                solidPages += pageSolid != 0 ? 1u : 0u;
            }
        }
    }

    CHECK(mismatches == 0);
    // 빈 페이지만 견주지 않았고, 조각이 늘 component 전체는 아니다.
    CHECK(solid > 1000 && solidPages > 36);
    CHECK(partialPages > 18);
}

// 조각의 범위: 페이지와 겹친 칸만, 경계에 닿은 칸은 양쪽 다, component 밖 페이지는 없음, 역행렬이
// 없으면 칸 전체다. 스트리밍으로 빠진 mip은 물리 mip에서 뺀다.
TEST(TerrainVoxelPatches_QuadRange) {
    SystemAllocator allocator;
    TerrainRenderDesc desc = PatchTerrain();
    VoxelConeTracingSettings settings = PatchSettings();
    const double pageSize = render::VoxelPageSizeOfLevel(settings, 0);
    // 칸 한 변이 페이지의 1/4이라 페이지 (0, 0)은 칸 [0, 3]에 경계의 칸 4가 더해진다.
    desc.localToWorld = Mat4d::Identity();
    desc.localToWorld.m[0] = pageSize / 4.0;
    desc.localToWorld.m[5] = pageSize / 4.0;
    const IntVec3 origin(0, 0, 0);
    Array<TerrainVoxelPatch> patches(allocator);
    REQUIRE(
        render::AppendTerrainVoxelPatches(desc, 0, settings, 0, IntVec3(0, 0, 0), origin, patches));
    REQUIRE(patches.Size() == 1);
    CHECK(patches[0].firstQuad == IntVec2(0, 0) && patches[0].quadCount == IntVec2(5, 5));
    CHECK(patches[0].subsectionOrigin == Vec2(0.0f, 0.0f) && patches[0].quadSize == 1.0f);

    // 페이지 (1, 2)는 칸 [4, 7] × [8, 11]에 앞뒤 경계 칸이 하나씩 더해진다. 앞 목록 뒤에 붙는다.
    REQUIRE(
        render::AppendTerrainVoxelPatches(desc, 0, settings, 0, IntVec3(1, 2, 0), origin, patches));
    REQUIRE(patches.Size() == 2);
    CHECK(patches[1].firstQuad == IntVec2(3, 7) && patches[1].quadCount == IntVec2(6, 6));

    // subsection 경계(칸 31)를 품은 페이지 7(칸 [28, 31])은 subsection 넷으로 나뉜다.
    patches.Clear();
    REQUIRE(
        render::AppendTerrainVoxelPatches(desc, 0, settings, 0, IntVec3(7, 7, 0), origin, patches));
    REQUIRE(patches.Size() == 4);
    CHECK(patches[0].firstQuad == IntVec2(27, 27) && patches[0].quadCount == IntVec2(4, 4));
    CHECK(patches[3].firstQuad == IntVec2(0, 0) && patches[3].quadCount == IntVec2(2, 2));
    CHECK(patches[3].subsectionOrigin == Vec2(31.0f, 31.0f));

    // component 밖이다(칸 62 → 페이지 15의 앞 반까지).
    patches.Clear();
    REQUIRE(render::AppendTerrainVoxelPatches(desc, 0, settings, 0, IntVec3(-2, 0, 0), origin,
                                              patches));
    REQUIRE(render::AppendTerrainVoxelPatches(desc, 0, settings, 0, IntVec3(0, 16, 0), origin,
                                              patches));
    CHECK(patches.IsEmpty());

    // 거친 LOD 3은 subsection마다 칸 셋이고 폭은 31 / 3이다. 앞 mip 둘이 빠졌으면 물리 mip은 1이다.
    desc.lodBias = 2;
    REQUIRE(
        render::AppendTerrainVoxelPatches(desc, 3, settings, 0, IntVec3(0, 0, 0), origin, patches));
    REQUIRE(patches.Size() == 1);
    CHECK(patches[0].mip == 1 && patches[0].quadCount == IntVec2(1, 1));
    CHECK(math::Abs(patches[0].quadSize - 31.0f / 3.0f) < 1.0e-5f);
    // LOD 0의 mip이 빠졌으면 남은 첫 mip(원래 mip 2)을 읽는다.
    patches.Clear();
    REQUIRE(
        render::AppendTerrainVoxelPatches(desc, 0, settings, 0, IntVec3(0, 0, 0), origin, patches));
    REQUIRE(patches.Size() == 1);
    CHECK(patches[0].mip == 0 && patches[0].texelScale == Vec2(0.25f, 0.25f));

    // 역행렬이 없는 변환은 칸 전체다(높이 scale 0 — 납작한 표면도 voxel을 만든다).
    desc.lodBias = 0;
    desc.localToWorld.m[10] = 0.0;
    patches.Clear();
    REQUIRE(
        render::AppendTerrainVoxelPatches(desc, 0, settings, 0, IntVec3(0, 0, 0), origin, patches));
    CHECK(patches.Size() == 4 && CountQuads(patches.View()) == ComponentQuads * ComponentQuads);
}

// voxel 태양 그림자 view의 지형은 그 단계 voxel LOD 블록과 그 LOD로 그린다. CSM은 주 view 블록
// 그대로다. 그림자를 드리우지 않는 지형은 둘 다에 없다.
TEST(TerrainVoxelPatches_SunShadowUsesVoxelLods) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    render::IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = true;
    renderer.SetIndirectLightingCaps(caps);
    VoxelConeTracingSettings voxels = PatchSettings();
    voxels.sunShadowMap = true;
    renderer.SetVoxelConeTracingSettings(voxels);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.tangent = Vec3d(1.0, 0.0, 0.0);
    sun.color = Vec3d(1.0, 1.0, 1.0);
    sun.castShadows = true;
    const render::RenderLightAdd lightAdds[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};

    const render::RenderMaterialId materials[] = {renderer_test::DrawMaterialId};
    const uint8 lodToMaterial[MaxLod + 1] = {0, 0, 0, 0, 0};
    TerrainRenderDesc terrain = PatchTerrain();
    terrain.localToWorld = Mat4d::Identity();
    terrain.localToWorld.m[0] = 100.0;
    terrain.localToWorld.m[5] = 100.0;
    terrain.localToWorld.m[10] = 100.0;
    terrain.localBounds.center = Vec3d(ComponentQuads / 2.0, ComponentQuads / 2.0, 0.0);
    terrain.localBounds.extent = Vec3d(ComponentQuads / 2.0, ComponentQuads / 2.0, 1.0);
    terrain.localBounds.sphereRadius = ComponentQuads;
    terrain.bounds.origin = Vec3d(ComponentQuads * 50.0, ComponentQuads * 50.0, 0.0);
    terrain.bounds.boxExtent = Vec3d(ComponentQuads * 50.0, ComponentQuads * 50.0, 100.0);
    terrain.bounds.sphereRadius = ComponentQuads * 100.0;
    terrain.heightmap = render::RenderTextureRef{SlotHandle{3, 1}};
    terrain.materials = materials;
    terrain.lodToMaterial = lodToMaterial;
    TerrainRenderDesc silent = terrain;
    silent.lodGroupKey = 1;
    silent.castShadow = false;
    const render::RenderTerrainAdd terrainAdds[] = {
        {render::RenderTerrainId{SlotHandle{0, 1}}, terrain},
        {render::RenderTerrainId{SlotHandle{1, 1}}, silent}};

    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.horizontalFov = math::HalfPi<double>;
    view.nearPlane = 10.0;
    view.cameraLocation = Vec3d(ComponentQuads * 50.0, ComponentQuads * 50.0, 200.0);
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{41, 1, 0};
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds = materialAdds;
    packet.changes.lightAdds = lightAdds;
    packet.changes.terrainAdds = terrainAdds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));

    const render::ShadowFrame& shadows = renderer.Shadows();
    REQUIRE(shadows.ranges.Size() == shadows.views.Size());
    uint32 sunViews = 0;
    uint32 cascades = 0;
    for (usize index = 0; index < shadows.views.Size(); ++index) {
        const render::ShadowViewSetup& setup = shadows.views[index];
        const render::ShadowViewBatches& range = shadows.ranges[index];
        for (uint32 draw = 0; draw < range.terrainCount; ++draw) {
            CHECK(shadows.terrainDraws[range.terrainOffset + draw].row == 0);
        }

        if (setup.kind != render::ShadowViewKind::VoxelSun) {
            CHECK(range.terrainCount == 0 || range.terrainLodBlock == 0);
            cascades += range.terrainCount;
            continue;
        }

        ++sunViews;
        REQUIRE(range.terrainCount == 1);
        CHECK(range.terrainLodBlock == renderer.TerrainVoxelLodBlock(setup.index));
        CHECK(
            shadows.terrainDraws[range.terrainOffset].lod ==
            render::TerrainVoxelLod(render::VoxelSizeOfLevel(voxels, setup.index), 100.0, MaxLod));
        // 캐시하지 않으므로 정적 caster 서명에 넣지 않는다.
        CHECK(range.staticCasterCount == 0);
    }

    CHECK(sunViews == voxels.levels && cascades > 0);
}

} // namespace terrain_voxel_patch_tests_file
