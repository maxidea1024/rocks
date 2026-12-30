#include "../../../../Shaders/Shared/TerrainRecordLayout.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/TerrainRecord.h>
#include <Renderer/TerrainSharedGeometry.h>
#include <TestSupport/Test.h>

// TNR1b1 시험이다(Docs/Design/Renderer 45.2.7절): 화면 반경²(원근·정사영 — UE
// ComputeBoundsScreenRadiusSquared), 화면 크기 → 연속 LOD(세 구간 — UE ComputeLODFromScreenSize),
// 강제 우선순위(component → system → view, lastLodIndex로 자름), 지형 레코드 배치, 공유 정점·LOD별
// index(UE 순서·winding·수·형식 경계).
using namespace rocks;

namespace terrain_lod_tests_file {

using render::ComputeBoundsScreenRadiusSquared;
using render::ComputeTerrainLodForView;
using render::ComputeTerrainLodFromScreenSize;
using render::TerrainLodOverrides;
using render::TerrainRenderDesc;

namespace {

constexpr float Tolerance = 1.0e-5f;

bool Near(float value, float expected) noexcept {
    return math::Abs(value - expected) <= Tolerance;
}

// 원근 투영(배율 [0][0]·[1][1] = 2, [2][3] = 1 — 거리² 그대로)이다.
Mat4d Perspective() noexcept {
    Mat4d matrix = Mat4d::Identity();
    matrix.At(0, 0) = 2.0;
    matrix.At(1, 1) = 2.0;
    matrix.At(2, 3) = 1.0;
    matrix.At(3, 3) = 0.0;
    return matrix;
}

// 정사영([2][3] = 0 — 거리를 무시한다)이다.
Mat4d Orthographic() noexcept {
    Mat4d matrix = Mat4d::Identity();
    matrix.At(0, 0) = 2.0;
    matrix.At(1, 1) = 4.0;
    return matrix;
}

// LOD0² 1, LOD1² 0.25, 분포² 4, 마지막 LOD² 0.001, 마지막 LOD 5다.
TerrainRenderDesc LodSettings() noexcept {
    TerrainRenderDesc desc;
    desc.subsectionSizeQuads = 63;
    desc.numSubsections = 2;
    desc.componentSizeQuads = 126;
    desc.lod0ScreenSizeSquared = 1.0f;
    desc.lod1ScreenSizeSquared = 0.25f;
    desc.lodOnePlusDistributionScalarSquared = 4.0f;
    desc.lastLodScreenSizeSquared = 0.001f;
    desc.lastLodIndex = 5;
    desc.bounds.origin = Vec3d(0.0, 0.0, 100.0);
    desc.bounds.sphereRadius = 25.0;
    return desc;
}

} // namespace

// 원근은 (배율 × 반경)² / 거리², 정사영은 (배율 × 반경)²이다(거리 무시). 거리²이 1 미만이면 1로
// 나눈다.
TEST(Renderer_TerrainBoundsScreenRadius) {
    const Vec3d origin(0.0, 0.0, 100.0);
    CHECK(Near(ComputeBoundsScreenRadiusSquared(origin, 10.0, Vec3d(), Perspective()), 0.01f));
    CHECK(Near(ComputeBoundsScreenRadiusSquared(origin, 10.0, Vec3d(), Orthographic()), 400.0f));
    CHECK(Near(ComputeBoundsScreenRadiusSquared(origin, 10.0, Vec3d(0.0, 0.0, 99.5), Perspective()),
               100.0f));
}

// 세 구간: LOD1²보다 크면 선형 비율(LOD0² 위는 0), 그 아래는 1 + log_{분포²}(LOD1² / s), 마지막
// LOD² 이하는 마지막 LOD다.
TEST(Renderer_TerrainLodFromScreenSize) {
    const TerrainRenderDesc desc = LodSettings();
    CHECK(Near(ComputeTerrainLodFromScreenSize(desc, 2.0f), 0.0f));
    CHECK(Near(ComputeTerrainLodFromScreenSize(desc, 0.625f), 0.5f));
    CHECK(Near(ComputeTerrainLodFromScreenSize(desc, 0.0625f), 2.0f));
    CHECK(Near(ComputeTerrainLodFromScreenSize(desc, 0.015625f), 3.0f));
    CHECK(Near(ComputeTerrainLodFromScreenSize(desc, 0.001f), 5.0f));
    CHECK(Near(ComputeTerrainLodFromScreenSize(desc, 0.0005f), 5.0f));
}

// 강제 값은 component → system → view 순으로 뒤가 이기고 lastLodIndex로 자른다. 강제가 없으면 world
// bounds 화면 반경²으로 구한다(거리 100, 반경 25, 배율 1 → s = 0.0625 → LOD 2). component 강제
// LOD는 UE처럼 lastLodIndex와 같아 view 강제도 그 아래로 자른다.
TEST(Renderer_TerrainLodForViewForcedPriority) {
    TerrainRenderDesc desc = LodSettings();
    const Mat4d projection = Perspective();
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, {}), 2.0f));
    TerrainLodOverrides overrides;
    overrides.system = 3;
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, overrides), 3.0f));
    overrides.view = 4;
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, overrides), 4.0f));
    overrides.view = 9;
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, overrides), 5.0f));
    overrides = {};
    overrides.view = 0;
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, overrides), 0.0f));

    desc.forcedLod = 1;
    desc.lastLodIndex = 1;
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, {}), 1.0f));
    overrides = {};
    overrides.view = 4;
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, overrides), 1.0f));
    overrides.view = 0;
    CHECK(Near(ComputeTerrainLodForView(desc, Vec3d(), projection, overrides), 0.0f));
}

// 레코드 배치: UE 값(subsection offset = 정점 수 / heightmap 크기, layer UV 이동 = sectionBase,
// 1 / max(0.01, blend 범위), heightmap 크기 1 이상)과 그룹 격자 값, GPU Scene 행 bit(2^24 넘는 값 —
// 45.2.9절)다.
TEST(Renderer_TerrainRecordLayout) {
    TerrainRenderDesc desc = LodSettings();
    desc.heightmapScaleBias = Vec4(0.25f, 0.5f, 0.125f, 0.0f);
    desc.weightmapScaleBias = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    desc.weightmapSubsectionOffset = Vec2(0.5f, 0.75f);
    desc.gridCoord = IntVec2(3, -2);
    desc.sectionBase = IntVec2(378, -250);
    desc.lodBias = 1;
    desc.lodBlendRange = 4.0f;
    render::TerrainLodGroup group;
    group.min = IntVec2(1, -4);
    group.size = IntVec2(5, 6);
    group.offset = 11;
    desc.heightmapSize = IntVec2(256, 128);
    shader::ShaderFloat4 record[render::TerrainRecordFloat4Count];
    constexpr uint32 LargeGpuRow = (1u << 24) + 3u;
    render::PackTerrainRecord(desc, group, LargeGpuRow, record);
    CHECK(record[render::TerrainRecordHeightmapScaleBiasFloat4].z == 0.125f);
    CHECK(record[render::TerrainRecordWeightmapScaleBiasFloat4].w == 4.0f);
    const shader::ShaderFloat4& offsets = record[render::TerrainRecordSubsectionOffsetFloat4];
    CHECK(offsets.x == 0.25f && offsets.y == 0.5f && offsets.z == 0.5f && offsets.w == 63.0f);
    const shader::ShaderFloat4& size = record[render::TerrainRecordSubsectionSizeFloat4];
    CHECK(size.x == 64.0f && Near(size.y, 1.0f / 63.0f) && size.z == 378.0f && size.w == -250.0f);
    const shader::ShaderFloat4& lod = record[render::TerrainRecordLodFloat4];
    CHECK(lod.x == 2.0f && lod.y == 5.0f && lod.z == 1.0f && lod.w == 0.25f);
    const shader::ShaderFloat4& groupValues = record[render::TerrainRecordGroupFloat4];
    CHECK(groupValues.x == 11.0f && groupValues.y == 1.0f && groupValues.z == -4.0f &&
          groupValues.w == 5.0f);
    const shader::ShaderFloat4& grid = record[render::TerrainRecordGridFloat4];
    CHECK(grid.x == 6.0f && grid.y == 3.0f && grid.z == -2.0f && grid.w == 0.75f);
    const shader::ShaderFloat4& heightmap = record[render::TerrainRecordHeightmapSizeFloat4];
    CHECK(heightmap.x == 256.0f && heightmap.y == 128.0f && heightmap.z == 1.0f / 256.0f &&
          heightmap.w == 1.0f / 128.0f);
    const shader::ShaderFloat4& instance = record[render::TerrainRecordInstanceFloat4];
    CHECK(instance.x == static_cast<float>(LargeGpuRow & 0xFFFFu) &&
          instance.y == static_cast<float>(LargeGpuRow >> 16) && instance.z == 0.0f &&
          instance.w == 0.0f);
    CHECK((static_cast<uint32>(instance.x) | (static_cast<uint32>(instance.y) << 16)) ==
          LargeGpuRow);

    desc.lodBlendRange = 0.001f;
    desc.heightmapSize = IntVec2(0, 0);
    render::PackTerrainRecord(desc, group, 0, record);
    CHECK(Near(record[render::TerrainRecordLodFloat4].w, 100.0f));
    const shader::ShaderFloat4& clamped = record[render::TerrainRecordHeightmapSizeFloat4];
    CHECK(clamped.x == 1.0f && clamped.y == 1.0f && clamped.z == 1.0f && clamped.w == 1.0f);
    CHECK(record[render::TerrainRecordSubsectionOffsetFloat4].x == 64.0f);
}

// 공유 기하: 정점 순서 subY → subX → y → x, LOD n index 수 = 수² × ((정점 >> n) − 1)² × 6, 첫
// 사각형 (i00, i11, i10)·(i00, i01, i11), 형식 경계(정점 65535 → 16 bit, 65536 → 32 bit), 잘못된
// 배치 거부.
TEST(Renderer_TerrainSharedGeometry) {
    SystemAllocator allocator;
    CHECK(!render::TerrainUses32BitIndices(65535) && render::TerrainUses32BitIndices(65536));
    CHECK(render::TerrainMaxLodIndex(7) == 2 && render::TerrainMaxLodIndex(63) == 5 &&
          render::TerrainMaxLodIndex(255) == 7);

    render::TerrainSharedGeometry geometry(allocator);
    REQUIRE(render::BuildTerrainSharedGeometry(63, 2, geometry).IsOk());
    CHECK(geometry.vertexCount == 64u * 64u * 4u && !geometry.use32BitIndices &&
          geometry.lodCount == 6);
    CHECK(geometry.vertices.Size() == geometry.vertexCount * 4u);
    // 정점 64 = (0, 1, 0, 0), 정점 4096 = 둘째 subsection(subX 1)의 (0, 0)이다.
    CHECK(geometry.vertices[64 * 4 + 1] == 1 && geometry.vertices[64 * 4 + 2] == 0);
    CHECK(geometry.vertices[4096 * 4] == 0 && geometry.vertices[4096 * 4 + 2] == 1 &&
          geometry.vertices[4096 * 4 + 3] == 0);
    uint32 expectedFirst = 0;
    for (uint32 lod = 0; lod < geometry.lodCount; ++lod) {
        const uint32 quads = (64u >> lod) - 1;
        CHECK(geometry.lods[lod].first == expectedFirst);
        CHECK(geometry.lods[lod].count == 4u * quads * quads * 6u);
        expectedFirst += geometry.lods[lod].count;
    }

    CHECK(geometry.indices.Size() == usize{expectedFirst} * 2u);
    const auto index16 = [&geometry](uint32 at) noexcept {
        return static_cast<uint32>(geometry.indices[at * 2]) |
               (static_cast<uint32>(geometry.indices[at * 2 + 1]) << 8);
    };
    CHECK(index16(0) == 0 && index16(1) == 65 && index16(2) == 1 && index16(3) == 0 &&
          index16(4) == 64 && index16(5) == 65);
    // LOD 1 첫 사각형도 LOD 0 정점 격자(간격 64)를 가리킨다. LOD 0 둘째 subsection 첫 index는
    // 4096이다.
    const uint32 lod1 = geometry.lods[1].first;
    CHECK(index16(lod1) == 0 && index16(lod1 + 1) == 65 && index16(lod1 + 2) == 1);
    CHECK(index16(63u * 63u * 6u) == 4096);

    render::TerrainSharedGeometry wide(allocator);
    REQUIRE(render::BuildTerrainSharedGeometry(127, 2, wide).IsOk());
    CHECK(wide.vertexCount == 65536 && wide.use32BitIndices && wide.lodCount == 7);
    CHECK(wide.indices.Size() % 4u == 0 && wide.lods[0].count == 4u * 127u * 127u * 6u);
    render::TerrainSharedGeometry narrow(allocator);
    REQUIRE(render::BuildTerrainSharedGeometry(127, 1, narrow).IsOk());
    CHECK(narrow.vertexCount == 16384 && !narrow.use32BitIndices);

    CHECK(render::BuildTerrainSharedGeometry(64, 1, narrow).Error() == ErrorCode::InvalidArgument);
    CHECK(render::BuildTerrainSharedGeometry(3, 1, narrow).Error() == ErrorCode::InvalidArgument);
    CHECK(narrow.vertexCount == 0 && narrow.lodCount == 0 && narrow.lods[0].count == 0);
    CHECK(render::BuildTerrainSharedGeometry(511, 1, narrow).Error() == ErrorCode::InvalidArgument);
    CHECK(render::BuildTerrainSharedGeometry(63, 3, narrow).Error() == ErrorCode::InvalidArgument);
    CHECK(narrow.vertexCount == 0 && narrow.vertices.IsEmpty());
}

} // namespace terrain_lod_tests_file
