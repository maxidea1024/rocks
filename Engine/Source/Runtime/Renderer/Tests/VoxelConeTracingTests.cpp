#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VoxelConeTracing.h>
#include <TestSupport/Test.h>
#include <string.h>

// VC1 VoxelConeTracing 시험이다(Docs/Design/Renderer 36.2절 — CRYENGINE SVOTI 16³ brick·거리 LOD·
// 프레임당 brick 갱신 예산을 카메라 중심 clipmap으로): 설정 검사, brick 수·단계 크기·페이지 좌표,
// 점유·dirty, 예산 순서(가까운 단계·가까운 페이지), scroll(떠난 페이지 brick 반환·새 페이지만
// dirty), MarkDirty, brick 부족, 방식 낮춤 순서(RayTraced → Radia → VoxelConeTracing → None).
using namespace rocks;

namespace voxel_cone_tracing_tests_file {

namespace {

// 단계 둘, 페이지 4³, voxel 10 cm(페이지 160 cm·320 cm), pool 128(brick 512)이다.
render::VoxelConeTracingSettings SmallSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    return settings;
}

// atlas 한 brick(번호)의 voxel(x, y, z)에 opacity byte를 둔다(pool 128 RGBA8).
void SetAtlasVoxel(Array<uint8>& atlas, const render::VoxelConeTracingSettings& settings,
                   uint32 brick, uint32 x, uint32 y, uint32 z, uint8 value) noexcept {
    const IntVec3 origin = render::VoxelBrickOrigin(settings, brick);
    const usize resolution = settings.brickPoolResolution;
    const usize offset =
        ((static_cast<usize>(origin.z + z) * resolution + (origin.y + y)) * resolution +
         (origin.x + x)) *
        4;
    atlas[offset] = value;
}

} // namespace

TEST(VoxelConeTracing_SettingsAndSizes) {
    render::VoxelConeTracingSettings settings;
    CHECK(render::ValidateVoxelConeTracingSettings(settings) == nullptr);
    CHECK(render::VoxelBrickCapacity(settings) == 512);
    settings.brickPoolResolution = 256;
    CHECK(render::VoxelBrickCapacity(settings) == 4096);
    CHECK(render::VoxelSizeOfLevel(settings, 0) == 50.0 &&
          render::VoxelSizeOfLevel(settings, 3) == 400.0);
    CHECK(render::VoxelPageSizeOfLevel(settings, 1) == 1600.0);
    CHECK(render::VoxelPageOf(settings, 0, Vec3d(-1.0, 799.0, 800.0)) == IntVec3(-1, 0, 1));

    const struct {
        render::VoxelConeTracingSettings settings;
    } bad[] = {{[] {
                   render::VoxelConeTracingSettings s;
                   s.levels = 0;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.pagesPerAxis = 7;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.brickPoolResolution = 192;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.minVoxelSize = 0.0f;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.integrationMode = 3;
                   return s;
               }()},
               {[] {
                   render::VoxelConeTracingSettings s;
                   s.bounces = 4;
                   return s;
               }()}};
    for (const auto& entry : bad) {
        CHECK(render::ValidateVoxelConeTracingSettings(entry.settings) != nullptr);
    }
}

// 분리축 판정: 상자를 지나는 삼각형은 겹치고, 평면이 상자 밖이거나 모서리 축으로 떨어진 삼각형은
// 겹치지 않으며, 면에 닿는 삼각형은 겹침이지만 경계 마커가 선다.
TEST(VoxelConeTracing_TriangleBoxOverlap) {
    const Vec3d center(0.5, 0.5, 0.5);
    render::VoxelOverlap overlap = render::VoxelTriangleOverlapsBox(
        Vec3d(-1.0, -1.0, 0.5), Vec3d(2.0, -1.0, 0.5), Vec3d(0.5, 2.0, 0.5), center, 0.5, 1.0e-4);
    CHECK(overlap.overlaps && !overlap.ambiguous);
    overlap = render::VoxelTriangleOverlapsBox(Vec3d(-1.0, -1.0, 1.5), Vec3d(2.0, -1.0, 1.5),
                                               Vec3d(0.5, 2.0, 1.5), center, 0.5, 1.0e-4);
    CHECK(!overlap.overlaps && !overlap.ambiguous);
    // 모서리 쪽으로 비껴간 기운 삼각형(AABB는 상자와 겹치지만 모서리 축이 가른다)이다.
    overlap = render::VoxelTriangleOverlapsBox(Vec3d(1.2, -0.5, 0.5), Vec3d(1.6, 0.1, 0.5),
                                               Vec3d(1.6, -0.5, 0.5), center, 0.5, 1.0e-4);
    CHECK(!overlap.overlaps);
    overlap = render::VoxelTriangleOverlapsBox(Vec3d(-1.0, -1.0, 1.0), Vec3d(2.0, -1.0, 1.0),
                                               Vec3d(0.5, 2.0, 1.0), center, 0.5, 1.0e-4);
    CHECK(overlap.overlaps && overlap.ambiguous);
}

// brick 참조 voxel화: z = 3.5 평면의 큰 삼각형 둘(사각형)은 z 층 3의 voxel을 모두 채우고 다른 층은
// 비운다.
TEST(VoxelConeTracing_VoxelizeReference) {
    SystemAllocator allocator;
    const Vec3d quad[6] = {Vec3d(-1.0, -1.0, 3.5), Vec3d(17.0, -1.0, 3.5), Vec3d(17.0, 17.0, 3.5),
                           Vec3d(-1.0, -1.0, 3.5), Vec3d(17.0, 17.0, 3.5), Vec3d(-1.0, 17.0, 3.5)};
    Array<uint8> opacity(allocator);
    Array<uint8> ambiguous(allocator);
    REQUIRE(opacity.TryResize(4096) && ambiguous.TryResize(4096));
    REQUIRE(render::ComputeVoxelizeReference(quad, 1.0e-4, opacity.View(), ambiguous.View()));
    uint32 filled = 0;
    bool onlyLayer3 = true;
    for (usize index = 0; index < 4096; ++index) {
        filled += opacity[index];
        onlyLayer3 = onlyLayer3 && (opacity[index] == 0 || index / 256 == 3);
    }

    CHECK(filled == 256 && onlyLayer3);
    CHECK(!render::ComputeVoxelizeReference(Span<const Vec3d>(quad, 4), 1.0e-4, opacity.View(),
                                            ambiguous.View()));
}

// VC2b 보조(36.5절): local → brick voxel 행렬은 world 변환을 페이지 최소 모서리 기준·voxel 크기
// 단위로 옮기고(큰 world 좌표에서도 값이 작다), brick 원점은 x 먼저 16 texel씩, 페이지 표는 점유
// 페이지만 brick을 갖고 toroidal 칸 순서다, MarkPageDirty는 창 안 점유 페이지만, 배치 비교는
// 예산·배율을 보지 않는다.
TEST(VoxelConeTracing_GpuHelpers) {
    const render::VoxelConeTracingSettings settings = SmallSettings();
    // 크기 2·z축 90° 회전·큰 이동(2^30 cm)이다. 단계 1(voxel 20 cm, 페이지 320 cm)의 페이지 p.
    const double far = 1073741824.0;
    const Mat4d localToWorld = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0)) *
                               MakeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()) *
                               Mat4d::Translation(Vec3d(far + 100.0, 50.0, -30.0));
    const IntVec3 page = render::VoxelPageOf(settings, 1, Vec3d(far + 100.0, 50.0, -30.0));
    const render::VoxelLocalToVoxel rows =
        render::ComputeVoxelLocalToVoxel(settings, 1, page, localToWorld);
    const Vec3d points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, -5.0, 3.0), Vec3d(-7.0, 2.0, 9.0)};
    bool same = true;
    for (const Vec3d& point : points) {
        const Vec3d world = localToWorld.TransformPoint(point);
        const double pageSize = render::VoxelPageSizeOfLevel(settings, 1);
        const Vec3d expected((world.x - page.x * pageSize) / 20.0,
                             (world.y - page.y * pageSize) / 20.0,
                             (world.z - page.z * pageSize) / 20.0);
        const Vec4d p(point.x, point.y, point.z, 1.0);
        const Vec3d actual(Dot(rows.rows[0], p), Dot(rows.rows[1], p), Dot(rows.rows[2], p));
        same = same && math::Abs(actual.x - expected.x) < 1.0e-6 &&
               math::Abs(actual.y - expected.y) < 1.0e-6 &&
               math::Abs(actual.z - expected.z) < 1.0e-6;
        // 페이지 안 점이라 brick 좌표는 [0, 16)이다.
        same = same && actual.x >= 0.0 && actual.x < 16.0 && actual.y >= 0.0 && actual.y < 16.0 &&
               actual.z >= 0.0 && actual.z < 16.0;
    }

    CHECK(same);

    // pool 128 = 한 변 brick 8개.
    CHECK(render::VoxelBrickOrigin(settings, 0) == IntVec3(0, 0, 0));
    CHECK(render::VoxelBrickOrigin(settings, 9) == IntVec3(16, 16, 0));
    CHECK(render::VoxelBrickOrigin(settings, 511) == IntVec3(112, 112, 112));

    render::VoxelConeTracingSettings other = settings;
    other.brickUpdatesPerFrame = 64;
    other.emissiveMultiplier = 2.0f;
    CHECK(render::SameVoxelClipmapLayout(settings, other));
    other.pagesPerAxis = 6;
    CHECK(!render::SameVoxelClipmapLayout(settings, other));
}

// VC3a(36.4a절): cone 여섯은 단위 벡터이고 중심은 법선, 고리는 법선과 60°(가중치 cos 60° = 0.5)다
// — 법선이 −Z여도(ONB 부호 갈래) 같다.
TEST(VoxelConeTracing_ConeDirections) {
    const Vec3d normals[] = {Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -1.0),
                             Vec3d(0.3, -0.5, 0.81).TryNormalize().Value()};
    for (const Vec3d& normal : normals) {
        Vec3d directions[render::VoxelConeCount];
        double weights[render::VoxelConeCount];
        render::VoxelConeDirections(normal, directions, weights);
        CHECK(math::Abs(Dot(directions[0], normal) - 1.0) < 1.0e-12 && weights[0] == 1.0);
        double total = 0.0;
        for (uint32 cone = 0; cone < render::VoxelConeCount; ++cone) {
            CHECK(math::Abs(directions[cone].Length() - 1.0) < 1.0e-12);
            total += weights[cone];
            if (cone > 0) {
                CHECK(math::Abs(Dot(directions[cone], normal) - 0.5) < 1.0e-12);
                CHECK(math::Abs(weights[cone] - 0.5) < 1.0e-12);
                // 이웃 고리 방향은 방위 72° 떨어진다(같은 방향이 없다).
                const Vec3d& next = directions[cone == render::VoxelConeCount - 1 ? 1 : cone + 1];
                CHECK(Dot(directions[cone], next) < 0.9);
            }
        }

        CHECK(math::Abs(total - 3.5) < 1.0e-12);
    }
}

// opacity trilinear는 꼭짓점마다 페이지 표 → brick → atlas로 읽는다: brick 안 voxel 중심은 그 값,
// brick 경계(서로 다른 brick의 두 voxel 사이)는 평균, brick 없는 페이지는 0, 반 voxel 줄인 창 밖은
// −1이다. 창 원점이 음수여도 toroidal 칸(원점 mod P)으로 찾는다.
TEST(VoxelConeTracing_OpacitySampling) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    for (uint32 z = 0; z < 16; ++z) {
        for (uint32 y = 0; y < 16; ++y) {
            for (uint32 x = 0; x < 16; ++x) {
                SetAtlasVoxel(atlas, settings, 0, x, y, z, 255);
            }
        }
    }

    // 칸 (0, 0, 0)은 brick 0(꽉 참), 칸 (1, 0, 0)은 brick 1(빔), 나머지는 없음이다.
    uint32 table[8];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[0] = 0;
    table[1] = 1;
    IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                      Span<const IntVec3>(origins, 1)};
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(5.0, 5.0, 5.0)) == 1.0);
    CHECK(math::Abs(render::SampleVoxelOpacity(source, 0, Vec3d(160.0, 5.0, 5.0)) - 0.5) < 1.0e-12);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(165.0, 5.0, 5.0)) == 0.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(5.0, 165.0, 5.0)) == 0.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(4.0, 5.0, 5.0)) == -1.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(316.0, 5.0, 5.0)) == -1.0);
    CHECK(render::SampleVoxelOpacity(source, 1, Vec3d(5.0, 5.0, 5.0)) == -1.0);
    // 창 원점 x = −1: 페이지 −1은 칸 1(brick 1 — 빔), 페이지 0은 칸 0(brick 0 — 꽉 참)이다.
    origins[0] = IntVec3(-1, 0, 0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(-155.0, 5.0, 5.0)) == 0.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(5.0, 5.0, 5.0)) == 1.0);
}

// 바닥(z < 100 cm가 불투명)에서 위를 보는 표면은 열려 있고(V = 1), 바닥 안을 보는 표면은 거의
// 가려지며, 옆을 보는 표면은 아래로 기운 cone만 가려 그 사이다.
TEST(VoxelConeTracing_AmbientOcclusionTrace) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    uint32 table[64];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    // z 페이지 0의 열여섯 페이지가 brick 0–15이고 voxel z 0–9(z < 100 cm)가 불투명이다.
    for (uint32 page = 0; page < 16; ++page) {
        table[page] = page;
        for (uint32 z = 0; z < 10; ++z) {
            for (uint32 y = 0; y < 16; ++y) {
                for (uint32 x = 0; x < 16; ++x) {
                    SetAtlasVoxel(atlas, settings, page, x, y, z, 255);
                }
            }
        }
    }

    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 64), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const double up =
        render::TraceVoxelAmbientOcclusion(source, Vec3d(320.0, 320.0, 100.0), Vec3d(0, 0, 1));
    const double down =
        render::TraceVoxelAmbientOcclusion(source, Vec3d(320.0, 320.0, 100.0), Vec3d(0, 0, -1));
    const double side =
        render::TraceVoxelAmbientOcclusion(source, Vec3d(320.0, 320.0, 110.0), Vec3d(1, 0, 0));
    CHECK(up == 1.0);
    CHECK(down < 0.1);
    CHECK(side > down && side < up && side > 0.3);
}

// VC4a(36.4b절): slice 행렬은 brick voxel (x, y, z)의 중심을 축마다 타일 픽셀 (u, v) 중심과 slice
// 안 깊이 0.5로 보낸다(축 X: (y, z), Y: (z, x), Z: (x, y)) — translated world 원점이 멀어도 같다.
TEST(VoxelConeTracing_MaterialSliceMatrix) {
    const render::VoxelConeTracingSettings settings = SmallSettings();
    const Vec3d origin(1073741824.5, -300.0, 40.0);
    const IntVec3 page = render::VoxelPageOf(settings, 1, origin + Vec3d(10.0, 20.0, 30.0));
    const double voxel = render::VoxelSizeOfLevel(settings, 1);
    const double pageSize = render::VoxelPageSizeOfLevel(settings, 1);
    const uint32 voxelCoords[3] = {3, 7, 12};
    bool same = true;
    for (uint32 axis = 0; axis < render::VoxelMaterialAxisCount; ++axis) {
        const uint32 u = voxelCoords[(axis + 1) % 3];
        const uint32 v = voxelCoords[(axis + 2) % 3];
        const uint32 w = voxelCoords[axis];
        const Mat4d matrix =
            render::VoxelSliceTranslatedWorldToClip(settings, 1, page, axis, w, origin);
        const Vec3d world(page.x * pageSize + (voxelCoords[0] + 0.5) * voxel,
                          page.y * pageSize + (voxelCoords[1] + 0.5) * voxel,
                          page.z * pageSize + (voxelCoords[2] + 0.5) * voxel);
        const Vec4d clip = Vec4d::Point(world - origin) * matrix;
        // 픽셀 = (clip x + 1) × 8, (1 − clip y) × 8이다(16 픽셀 타일).
        const double pixelU = (clip.x + 1.0) * 8.0;
        const double pixelV = (1.0 - clip.y) * 8.0;
        same = same && math::Abs(pixelU - (u + 0.5)) < 1.0e-6 &&
               math::Abs(pixelV - (v + 0.5)) < 1.0e-6 && math::Abs(clip.z - 0.5) < 1.0e-6 &&
               clip.w == 1.0;
    }

    CHECK(same);
}

// VC4b(36.4b절): 바닥 voxel(albedo 128/255, 법선 위)에 위에서 오는 directional(색 2)의 주입
// radiance는 albedo × 2 × N·L이고, 그 위 지붕 voxel 층에 가린 바닥은 voxel 광선 가시성이 0이라
// 0이다. opacity가 없는 voxel은 0이다.
TEST(VoxelConeTracing_InjectionReference) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    Array<uint8> albedo(allocator);
    Array<uint8> normal(allocator);
    Array<uint8> emissive(allocator);
    const usize texels = 128u * 128u * 128u;
    REQUIRE(atlas.TryResize(texels * 4) && albedo.TryResize(texels * 4) &&
            normal.TryResize(texels * 4) && emissive.TryResize(texels * 8));
    for (usize index = 0; index < texels * 4; ++index) {
        atlas[index] = 0;
        albedo[index] = 128;
        normal[index] = (index % 4) == 2 || (index % 4) == 3 ? 255 : 128;
    }

    for (usize index = 0; index < texels * 8; ++index) {
        emissive[index] = 0;
    }

    // brick 0: 바닥 층 z = 0 전체, 지붕 층 z = 10의 x 0–7이다.
    for (uint32 y = 0; y < 16; ++y) {
        for (uint32 x = 0; x < 16; ++x) {
            SetAtlasVoxel(atlas, settings, 0, x, y, 0, 255);
            if (x < 8) {
                SetAtlasVoxel(atlas, settings, 0, x, y, 10, 255);
            }
        }
    }

    uint32 table[8];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[0] = 0;
    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const render::VoxelMaterialSource material{albedo.View(), normal.View(), emissive.View()};
    render::VoxelInjectLight sun;
    sun.kind = render::VoxelInjectKindDirectional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.color = Vec3d(2.0, 2.0, 2.0);
    const Span<const render::VoxelInjectLight> lights(&sun, 1);
    const Vec3d open = render::InjectVoxelRadianceReference(
        source, material, lights, 0, IntVec3(0, 0, 0), 0, IntVec3(12, 12, 0));
    const Vec3d covered = render::InjectVoxelRadianceReference(
        source, material, lights, 0, IntVec3(0, 0, 0), 0, IntVec3(2, 12, 0));
    const Vec3d empty = render::InjectVoxelRadianceReference(
        source, material, lights, 0, IntVec3(0, 0, 0), 0, IntVec3(12, 12, 5));
    const double expected = 128.0 / 255.0 * 2.0 / math::Pi<double>;
    CHECK(math::Abs(open.x - expected) < 1.0e-3 && math::Abs(open.z - expected) < 1.0e-3);
    CHECK(covered.x == 0.0 && covered.y == 0.0 && covered.z == 0.0);
    CHECK(empty.x == 0.0 && empty.y == 0.0 && empty.z == 0.0);
    // 위 3 m에서 아래를 비추는 20 × 20 cm 면 광원의 조도는 휘도 × 면적 ÷ (d² + 면적 ÷ π)다. 등을
    // 돌리면 0이다(36.10절).
    render::RenderLightDesc panel;
    panel.kind = render::RenderLightKind::Rect;
    panel.position = Vec3d(125.0, 125.0, 305.0);
    panel.attenuationRadius = 1.0e6;
    panel.sourceRadius = 10.0f;
    panel.sourceLength = 10.0f;
    const auto lit = [&]() noexcept {
        const render::VoxelInjectLight light =
            render::VoxelInjectLightFrom(panel, Vec3d(500.0, 500.0, 500.0));
        return render::InjectVoxelRadianceReference(source, material,
                                                    Span<const render::VoxelInjectLight>(&light, 1),
                                                    0, IntVec3(0, 0, 0), 0, IntVec3(12, 12, 0))
            .x;
    };
    const double panelIrradiance = 500.0 * 400.0 / (300.0 * 300.0 + 400.0 / math::Pi<double>);
    CHECK(math::Abs(lit() - 128.0 / 255.0 * panelIrradiance / math::Pi<double>) < 1.0e-3);
    panel.direction = Vec3d(0.0, 0.0, -1.0);
    CHECK(lit() == 0.0);
    // 가시성 자체: 지붕 아래는 0, 열린 곳은 1이다.
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(25.0, 125.0, 5.0), Vec3d(0, 0, 1),
                                       1200.0) == 0.0);
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(125.0, 125.0, 5.0), Vec3d(0, 0, 1),
                                       1200.0) == 1.0);
}

// 가시성 광선은 세밀한 단계 창을 벗어나면 더 넓은 단계에서 같은 점부터 이어 걷는다(36.6a절 BW5a).
// 단계 0(voxel 10 cm, 창 x 0–320)은 비었고 단계 1(voxel 20 cm, 창 x 0–640)의 페이지 (1, 0, 0)이
// 꽉 찼다: (100, 100, 100)에서 +X 광선은 단계 0 창 밖 x 320부터 단계 1의 벽을 만난다.
TEST(VoxelConeTracing_VisibilityContinuesOutsideFineWindow) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    for (uint32 z = 0; z < 16; ++z) {
        for (uint32 y = 0; y < 16; ++y) {
            for (uint32 x = 0; x < 16; ++x) {
                SetAtlasVoxel(atlas, settings, 1, x, y, z, 255);
            }
        }
    }

    // 표는 단계마다 페이지 2³(단계 0 칸 0–7, 단계 1 칸 8–15)이고, 단계 1 칸 (1, 0, 0)만 brick
    // 1이다.
    uint32 table[16];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[8 + 1] = 1;
    const IntVec3 origins[2] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 16), atlas.View(),
                                            Span<const IntVec3>(origins, 2)};
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(330.0, 100.0, 100.0)) == -1.0);
    CHECK(render::SampleVoxelOpacity(source, 1, Vec3d(400.0, 100.0, 100.0)) == 1.0);
    // 창 밖에서 이어 걸어 벽에 막힌다(예전에는 창 밖에서 멈춰 1이었다).
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(100.0, 100.0, 100.0), Vec3d(1, 0, 0),
                                       1200.0) < 0.01);
    // 벽 앞에서 끝나는 광선과 반대 방향(단계 1도 비었다)은 열려 있다.
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(100.0, 100.0, 100.0), Vec3d(1, 0, 0),
                                       200.0) == 1.0);
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(100.0, 100.0, 100.0), Vec3d(-1, 0, 0),
                                       1200.0) == 1.0);
}

// 등기구가 광원이 든 voxel을 채워도 광원의 빛은 나간다. 그보다 먼 가림은 그대로 막는다(36.9절).
// voxel 10 cm, z 200–210이 등기구이고 광원은 그 안의 z 209다.
TEST(VoxelConeTracing_FixtureDoesNotBlockItsLight) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    // 페이지 (0, 0, 1)이 brick 0이다(z 160–320). voxel z 4가 등기구 층이다.
    for (uint32 y = 0; y < 16; ++y) {
        for (uint32 x = 0; x < 16; ++x) {
            SetAtlasVoxel(atlas, settings, 0, x, y, 4, 255);
        }
    }

    uint32 table[16];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[4] = 0;
    const IntVec3 origins[2] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 16), atlas.View(),
                                            Span<const IntVec3>(origins, 2)};
    const Vec3d floor(85.0, 85.0, 5.0);
    CHECK(render::SampleVoxelOpacity(source, 0, Vec3d(85.0, 85.0, 205.0)) == 1.0);
    CHECK(render::VoxelLightVisibility(source, 0, floor, Vec3d(0, 0, 1), 209.0 - floor.z) == 1.0);
    // 광원이 그 층보다 위에 있으면 막힌다.
    CHECK(render::VoxelLightVisibility(source, 0, floor, Vec3d(0, 0, 1), 260.0 - floor.z) == 0.0);
}

// 사방이 휘도 L로 빛나는 닫힌 상자 안의 확산 결과는 L이다. π배가 아니다(36.9절).
TEST(VoxelConeTracing_ClosedBoxGathersItsRadiance) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    Array<uint8> radiance(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    REQUIRE(radiance.TryResize(128u * 128u * 128u * 8u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    for (usize index = 0; index < radiance.Size(); ++index) {
        radiance[index] = 0;
    }

    // 창 320 cm의 바깥 여덟 voxel이 벽이다. 안쪽은 80–240 cm다.
    const uint16 luminance = Float16::FromFloat(3.0f).bits;
    uint32 table[8];
    for (uint32 page = 0; page < 8; ++page) {
        table[page] = page;
        const IntVec3 origin = render::VoxelBrickOrigin(settings, page);
        const IntVec3 first(static_cast<int32>(page & 1u) * 16,
                            static_cast<int32>((page >> 1) & 1u) * 16,
                            static_cast<int32>(page >> 2) * 16);
        for (uint32 z = 0; z < 16; ++z) {
            for (uint32 y = 0; y < 16; ++y) {
                for (uint32 x = 0; x < 16; ++x) {
                    const auto inside = [](int32 value) noexcept {
                        return value >= 8 && value < 24;
                    };
                    if (inside(first.x + static_cast<int32>(x)) &&
                        inside(first.y + static_cast<int32>(y)) &&
                        inside(first.z + static_cast<int32>(z))) {
                        continue;
                    }

                    SetAtlasVoxel(atlas, settings, page, x, y, z, 255);
                    const usize texel =
                        (static_cast<usize>(origin.z + z) * 128u + (origin.y + y)) * 128u +
                        (origin.x + x);
                    for (usize channel = 0; channel < 3; ++channel) {
                        memcpy(radiance.Data() + texel * 8 + channel * 2, &luminance, 2);
                    }
                }
            }
        }
    }

    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    Vec3d gathered;
    (void)render::TraceVoxelIrradiance(source, radiance.View(), Vec3d(160.0, 160.0, 85.0),
                                       Vec3d(0, 0, 1), gathered);
    CHECK(math::Abs(gathered.x - 3.0) < 0.1);
}

// 표면에서 cone을 시작하는 voxel 크기(36.7.4절): 창 가장자리 여유 안쪽이고 만들어진 가장 가는
// 단계다. 단계 1로만 남은 바닥(voxel 20 cm)에서 위로 가는 cone은 자기 바닥에 막히지 않는다.
TEST(VoxelConeTracing_SurfaceVoxelSize) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    uint32 table[16];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    // 단계 1의 z 페이지 0 넷이 brick 0–3이고 아래 다섯 층(z < 100 cm)이 불투명하다.
    for (uint32 page = 0; page < 4; ++page) {
        table[8 + page] = page;
        for (uint32 z = 0; z < 5; ++z) {
            for (uint32 y = 0; y < 16; ++y) {
                for (uint32 x = 0; x < 16; ++x) {
                    SetAtlasVoxel(atlas, settings, page, x, y, z, 255);
                }
            }
        }
    }

    // 단계 0 창은 x 0–320, 단계 1 창은 x 0–640이다.
    const IntVec3 origins[2] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 16), atlas.View(),
                                            Span<const IntVec3>(origins, 2)};
    CHECK(render::VoxelSurfaceVoxelSize(source, Vec3d(160.0, 160.0, 160.0)) == 10.0);
    CHECK(render::VoxelSurfaceVoxelSize(source, Vec3d(160.0, 160.0, 160.0), 1) == 20.0);
    CHECK(render::VoxelSurfaceVoxelSize(source, Vec3d(280.0, 160.0, 160.0)) == 10.0);
    CHECK(render::VoxelSurfaceVoxelSize(source, Vec3d(281.0, 160.0, 160.0)) == 20.0);
    CHECK(render::VoxelSurfaceVoxelSize(source, Vec3d(160.0, 39.0, 160.0)) == 20.0);
    CHECK(render::VoxelSurfaceVoxelSize(source, Vec3d(5000.0, 0.0, 0.0)) == 20.0);
    CHECK(render::TraceVoxelAmbientOcclusion(source, Vec3d(480.0, 320.0, 100.0), Vec3d(0, 0, 1)) >
          0.99);
    // 아직 만들지 않은 페이지의 표면은 한 단계 넓은 voxel에서 시작한다.
    for (uint32 page = 0; page < 8; ++page) {
        table[page] = render::VoxelPageTableEntry(render::VoxelUnbuiltBrick, render::VoxelNoBrick);
    }

    CHECK(render::VoxelSurfaceVoxelSize(source, Vec3d(160.0, 160.0, 160.0)) == 20.0);
}

// directional 가시성 광선은 cone 길이와 무관하게 창 끝까지 걷고 16걸음마다 단계를 넓힌다(36.7.5절).
// 단계 1에만 있는 천장(z 400–480 cm)은 바닥에서 40 voxel 넘게 떨어져도 해를 가린다.
TEST(VoxelConeTracing_DirectionalVisibilityReachesFarOccluders) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 3;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    settings.coneMaxLength = 100.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    uint32 table[192];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    for (uint32 page = 0; page < 16; ++page) {
        table[64 + 16 + page] = page;
        for (uint32 z = 4; z < 8; ++z) {
            for (uint32 y = 0; y < 16; ++y) {
                for (uint32 x = 0; x < 16; ++x) {
                    SetAtlasVoxel(atlas, settings, page, x, y, z, 255);
                }
            }
        }
    }

    const IntVec3 origins[3] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 192), atlas.View(),
                                            Span<const IntVec3>(origins, 3)};
    const double distance = render::VoxelDirectionalVisibilityDistance(settings);
    CHECK(distance == 2560.0);
    const Vec3d floor(325.0, 325.0, 5.0);
    CHECK(render::VoxelLightVisibility(source, 0, floor, Vec3d(0, 0, 1), distance, true) < 0.01);
    // 단계 0에는 천장이 없으므로 단계를 넓히지 않는 광선은 창 끝(640 cm)까지 그대로 지난다.
    CHECK(render::VoxelLightVisibility(source, 0, floor, Vec3d(0, 0, 1), 600.0) == 1.0);
    CHECK(render::VoxelLightVisibility(source, 0, Vec3d(325.0, 325.0, 500.0), Vec3d(0, 0, 1),
                                       distance, true) == 1.0);
}

// directional 광선의 걸음 상한은 단계와 페이지가 많아도 가장 넓은 창을 끝까지 지난다(36.7.5절).
TEST(VoxelConeTracing_DirectionalStepsCrossTheWidestWindow) {
    render::VoxelConeTracingSettings settings;
    for (const uint32 levels : {1u, 4u, render::VoxelMaxLevels}) {
        for (const uint32 pages : {2u, 8u, 32u}) {
            settings.levels = levels;
            settings.pagesPerAxis = pages;
            const uint32 widest = pages * render::VoxelBrickSize;
            const uint32 coarsening = render::VoxelVisibilityCoarsenSteps * (levels - 1);
            CHECK(render::VoxelDirectionalMaxSteps(settings) >= coarsening + widest);
        }
    }
}

// 표면 voxel이 coneMaxLength보다 커도 cone이 가까운 가림을 본다(36.7.4절).
TEST(VoxelConeTracing_ConeReachGrowsWithTheSurfaceVoxel) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 100.0f;
    settings.coneMaxLength = 50.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 255;
    }

    const uint32 table[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    Vec3d light;
    double alpha = 0.0;
    // 가림 값에는 거리 감쇠가 곱해지므로 cone이 막혔는지는 alpha로 본다.
    const double occlusion = render::TraceVoxelConeApertureLight(
        source, Span<const uint8>(), Vec3d(1600.0, 1600.0, 1600.0), Vec3d(0.0, 0.0, 1.0),
        render::VoxelConeHalfAngleTan, light, alpha, 100.0);
    CHECK(alpha > 0.9 && occlusion > 0.0);
}

// 반사 cone은 coneMaxLength 너머의 벽도 본다(36.7.4절). 확산 cone은 거기서 멈춘다.
TEST(VoxelConeTracing_SpecularReachesPastTheConeLength) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 100.0f;
    settings.coneMaxLength = 500.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    // z 1600–3200 cm인 페이지 넷만 꽉 찼다.
    for (uint32 brick = 4; brick < 8; ++brick) {
        for (uint32 z = 0; z < render::VoxelBrickSize; ++z) {
            for (uint32 y = 0; y < render::VoxelBrickSize; ++y) {
                for (uint32 x = 0; x < render::VoxelBrickSize; ++x) {
                    SetAtlasVoxel(atlas, settings, brick, x, y, z, 255);
                }
            }
        }
    }

    const uint32 table[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const Vec3d position(1600.0, 1600.0, 200.0);
    const Vec3d up(0.0, 0.0, 1.0);
    Vec3d light;
    double alpha = 0.0;
    (void)render::TraceVoxelConeApertureLight(source, Span<const uint8>(), position, up,
                                              render::VoxelSpecularHalfAngleTan(0.4), light, alpha,
                                              100.0);
    CHECK(alpha == 0.0);
    CHECK(render::TraceVoxelSpecular(source, Span<const uint8>(), position, up,
                                     Vec3d(1600.0, 1600.0, 1200.0), 0.4, light) > 0.9);
}

// 광원이 닿는 상자다: 반경이 닿는 상자만이고 directional과 반경 없는 광원은 늘 닿는다.
TEST(VoxelConeTracing_LightReachesBoxes) {
    render::VoxelInjectLight light;
    light.kind = render::VoxelInjectKindPoint;
    light.position = Vec3d(0.0, 0.0, 0.0);
    light.invRadius = 1.0 / 100.0;
    const Vec3d size(50.0, 50.0, 50.0);
    const auto reaches = [&](const Vec3d& min) noexcept {
        return render::VoxelLightReaches(light, min, min + size);
    };
    CHECK(reaches(Vec3d(-25.0, -25.0, -25.0)) && reaches(Vec3d(99.0, 0.0, 0.0)));
    CHECK(!reaches(Vec3d(101.0, 0.0, 0.0)) && !reaches(Vec3d(70.0, 80.0, 0.0)));
    light.invRadius = 0.0;
    CHECK(reaches(Vec3d(1.0e6, 0.0, 0.0)));
    light.invRadius = 1.0 / 100.0;
    light.kind = render::VoxelInjectKindDirectional;
    CHECK(reaches(Vec3d(1.0e6, 0.0, 0.0)));
}

// rect의 색은 휘도라 주입 광원은 면적을 곱한 광도를 갖는다(36.10절). 멀리서는 휘도 × 입체각이고,
// 면에 붙어도 조도가 π × 휘도를 넘지 않는다. 다른 광원의 색은 그대로다.
TEST(VoxelConeTracing_RectLightCarriesItsArea) {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Rect;
    desc.attenuationRadius = 2000.0;
    desc.sourceRadius = 150.0f;
    desc.sourceLength = 25.0f;
    const Vec3d luminance(3.0, 3.0, 3.0);
    const render::VoxelInjectLight rect = render::VoxelInjectLightFrom(desc, luminance);
    const double area = 300.0 * 50.0;
    CHECK(math::Abs(rect.color.x - 3.0 * area) < 1.0e-6 * area);
    CHECK(math::Abs(rect.distanceBias - area / math::Pi<double>) < 1.0e-6 * area);
    CHECK(math::Abs(rect.color.x / rect.distanceBias - 3.0 * math::Pi<double>) < 1.0e-6);
    desc.kind = render::RenderLightKind::Point;
    const render::VoxelInjectLight point = render::VoxelInjectLightFrom(desc, luminance);
    CHECK(point.color == luminance && point.distanceBias == 1.0);
}

// 반 해상도 추적 격자(36.7.6절 VC8d): 올림한 반 크기, 네 프레임이 2×2 자리를 한 번씩 고른다.
TEST(VoxelConeTracing_HalfTraceGrid) {
    CHECK(render::VoxelHalfTraceSize(IntVec2(1280, 721)) == IntVec2(640, 361));
    CHECK(render::VoxelHalfTraceSize(IntVec2(1, 0)) == IntVec2(1, 0));
    uint32 seen = 0;
    for (uint32 frame = 0; frame < 4; ++frame) {
        const IntVec2 jitter = render::VoxelHalfTraceJitter(frame);
        seen |= 1u << (jitter.y * 2 + jitter.x);
        CHECK(render::VoxelHalfTraceJitter(frame + 4) == jitter);
    }

    CHECK(seen == 15u);
    CHECK(render::VoxelHalfTraceJitter(0) == IntVec2(0, 0));
}

// 정적·동적 층 페이지 표 칸(36.6c절 BW5c): 두 층·한 층·없음을 짜고 풀며, 동적 층이 없는 칸은 정적
// brick 값 그대로다(지금 값 호환). 아직 만들지 않은 층이 있으면 표지가 선다(36.7.3절 VC8c).
TEST(VoxelConeTracing_LayeredPageTableEntry) {
    CHECK(render::VoxelPageTableEntry(render::VoxelNoBrick, render::VoxelNoBrick) ==
          render::VoxelNoBrick);
    CHECK(render::VoxelPageTableEntry(7, render::VoxelNoBrick) == 7u);
    const uint32 both = render::VoxelPageTableEntry(7, 400);
    CHECK(render::VoxelStaticBrickOf(both) == 7u && render::VoxelDynamicBrickOf(both) == 400u);
    const uint32 dynamicOnly = render::VoxelPageTableEntry(render::VoxelNoBrick, 0);
    CHECK(render::VoxelStaticBrickOf(dynamicOnly) == render::VoxelNoBrick &&
          render::VoxelDynamicBrickOf(dynamicOnly) == 0u);
    CHECK(render::VoxelStaticBrickOf(render::VoxelNoBrick) == render::VoxelNoBrick &&
          render::VoxelDynamicBrickOf(render::VoxelNoBrick) == render::VoxelNoBrick);
    CHECK(render::VoxelStaticBrickOf(5) == 5u &&
          render::VoxelDynamicBrickOf(5) == render::VoxelNoBrick);
    constexpr uint32 None = render::VoxelNoBrick;
    constexpr uint32 Unbuilt = render::VoxelUnbuiltBrick;
    CHECK(!render::VoxelEntryUnbuilt(None) && !render::VoxelEntryUnbuilt(both) &&
          !render::VoxelEntryUnbuilt(dynamicOnly) && !render::VoxelEntryUnbuilt(5));
    for (const uint32 entry :
         {render::VoxelPageTableEntry(Unbuilt, None), render::VoxelPageTableEntry(None, Unbuilt),
          render::VoxelPageTableEntry(Unbuilt, Unbuilt)}) {
        CHECK(entry != None && render::VoxelEntryUnbuilt(entry));
        CHECK(render::VoxelStaticBrickOf(entry) == None &&
              render::VoxelDynamicBrickOf(entry) == None);
    }

    const uint32 staticReady = render::VoxelPageTableEntry(7, Unbuilt);
    CHECK(render::VoxelEntryUnbuilt(staticReady) && render::VoxelStaticBrickOf(staticReady) == 7u &&
          render::VoxelDynamicBrickOf(staticReady) == None);
    const uint32 dynamicReady = render::VoxelPageTableEntry(Unbuilt, 4095);
    CHECK(render::VoxelEntryUnbuilt(dynamicReady) &&
          render::VoxelDynamicBrickOf(dynamicReady) == 4095u);
}

// 두 층 표본(36.6c절 BW5c): 두 층을 더하고, 동적 층을 읽은 표본만 합이 1을 넘으면 1로 정규화한다.
// 정적 층만이면 지금과 같다.
TEST(VoxelConeTracing_LayeredOpacitySampling) {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 2;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    // brick 0: 반 불투명(128), brick 400(동적): 꽉 참, brick 401(동적): 빔.
    for (uint32 z = 0; z < 16; ++z) {
        for (uint32 y = 0; y < 16; ++y) {
            for (uint32 x = 0; x < 16; ++x) {
                SetAtlasVoxel(atlas, settings, 0, x, y, z, 128);
                SetAtlasVoxel(atlas, settings, 400, x, y, z, 255);
            }
        }
    }

    uint32 table[8];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 8), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const Vec3d inside(5.0, 5.0, 5.0);
    table[0] = 0;
    const double staticOnly = render::SampleVoxelOpacity(source, 0, inside);
    CHECK(math::Abs(staticOnly - 128.0 / 255.0) < 1.0e-12);
    table[0] = render::VoxelPageTableEntry(0, 401);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == staticOnly);
    table[0] = render::VoxelPageTableEntry(0, 400);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == 1.0);
    table[0] = render::VoxelPageTableEntry(render::VoxelNoBrick, 400);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == 1.0);
}

// 아직 만들지 않은 페이지의 표본은 −1이라 추적이 한 단계 넓은 값을 쓴다(36.7.3절 VC8c). 가장 넓은
// 단계에서는 비어 있는 것으로 본다.
TEST(VoxelConeTracing_UnbuiltPagesReadTheCoarserLevel) {
    const render::VoxelConeTracingSettings settings = SmallSettings();
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    for (uint8& byte : atlas) {
        byte = 255;
    }

    uint32 table[128];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    const IntVec3 origins[2] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 128), atlas.View(),
                                            Span<const IntVec3>(origins, 2)};
    const Vec3d inside(25.0, 25.0, 25.0);
    table[64] = 0;
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == 0.0);
    CHECK(render::SampleVoxelOpacity(source, 1, inside) == 1.0);
    table[0] = render::VoxelPageTableEntry(render::VoxelUnbuiltBrick, render::VoxelNoBrick);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == -1.0);
    // 층 하나만 만들었어도 다른 층을 모르므로 넓은 단계를 읽는다.
    table[0] = render::VoxelPageTableEntry(1, render::VoxelUnbuiltBrick);
    CHECK(render::SampleVoxelOpacity(source, 0, inside) == -1.0);
    table[64] = render::VoxelPageTableEntry(render::VoxelUnbuiltBrick, render::VoxelNoBrick);
    CHECK(render::SampleVoxelOpacity(source, 1, inside) == 0.0);
}

// 6방향 축소(36.6d절 BW5d — C11 9절): 단계 1 voxel (0, 0, 0)의 자식 2³ 가운데 x = 0 판이 빨강, x =
// 1 판이 초록(모두 불투명)이면 +X 면은 앞 판(빨강), −X 면은 초록, +Y 면은 두 판의 평균이다. 표본은
// 진행 방향 부호 쪽 면 셋을 |성분|으로 섞고, 영역 밖은 −1이다. 앞 판이 비면 뒤 판이 보인다.
TEST(VoxelConeTracing_DirectionalReduction) {
    render::VoxelConeTracingSettings settings = SmallSettings();
    settings.directional = true;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    Array<uint8> radiance(allocator);
    const usize texels = 128u * 128u * 128u;
    REQUIRE(atlas.TryResize(texels * 4) && radiance.TryResize(texels * 8));
    for (uint8& byte : atlas) {
        byte = 0;
    }

    for (uint8& byte : radiance) {
        byte = 0;
    }

    const auto setRadiance = [&](uint32 x, uint32 y, uint32 z, float r, float g) noexcept {
        const IntVec3 origin = render::VoxelBrickOrigin(settings, 0);
        const usize texel =
            (static_cast<usize>(origin.z + z) * 128u + (origin.y + y)) * 128u + (origin.x + x);
        const uint16 halves[3] = {Float16::FromFloat(r).bits, Float16::FromFloat(g).bits,
                                  Float16::FromFloat(0.0f).bits};
        for (usize channel = 0; channel < 3; ++channel) {
            radiance[texel * 8 + channel * 2] = static_cast<uint8>(halves[channel] & 0xFFu);
            radiance[texel * 8 + channel * 2 + 1] = static_cast<uint8>(halves[channel] >> 8);
        }
    };
    for (uint32 z = 0; z < 2; ++z) {
        for (uint32 y = 0; y < 2; ++y) {
            SetAtlasVoxel(atlas, settings, 0, 0, y, z, 255);
            SetAtlasVoxel(atlas, settings, 0, 1, y, z, 255);
            setRadiance(0, y, z, 1.0f, 0.0f);
            setRadiance(1, y, z, 0.0f, 1.0f);
        }
    }

    uint32 table[128];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    table[0] = 0;
    const IntVec3 origins[2] = {IntVec3(0, 0, 0), IntVec3(0, 0, 0)};
    render::VoxelOpacitySource source{settings, Span<const uint32>(table, 128), atlas.View(),
                                      Span<const IntVec3>(origins, 2)};
    Array<float> directional(allocator);
    REQUIRE(directional.TryResize(render::VoxelDirectionalTexelCount(settings) * 4));
    REQUIRE(render::BuildVoxelDirectionalReference(source, radiance.View(), directional.View()));
    const auto value = [&](uint32 face, usize channel) noexcept {
        return directional[render::VoxelDirectionalIndex(settings, 1, face, IntVec3(0, 0, 0)) * 4 +
                           channel];
    };
    CHECK(value(0, 0) == 1.0f && value(0, 1) == 0.0f && value(0, 3) == 1.0f);
    CHECK(value(1, 0) == 0.0f && value(1, 1) == 1.0f && value(1, 3) == 1.0f);
    CHECK(value(2, 0) == 0.5f && value(2, 1) == 0.5f && value(2, 3) == 1.0f);

    source.directional = directional.View();
    Vec3d color;
    const Vec3d center(10.0, 10.0, 10.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, center, Vec3d(1, 0, 0), color) == 1.0);
    CHECK(color.x == 1.0 && color.y == 0.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, center, Vec3d(-1, 0, 0), color) == 1.0);
    CHECK(color.x == 0.0 && color.y == 1.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, center, Vec3d(1, 1, 0), color) == 1.0);
    CHECK(math::Abs(color.x - 0.75) < 1.0e-12 && math::Abs(color.y - 0.25) < 1.0e-12);
    CHECK(render::SampleVoxelDirectionalColor(source, 1, Vec3d(650.0, 10.0, 10.0), Vec3d(1, 0, 0),
                                              color) == -1.0);
    CHECK(render::SampleVoxelDirectionalColor(source, 0, center, Vec3d(1, 0, 0), color) == -1.0);

    // 앞 판(x = 0)을 비우면 +X 면도 뒤 판(초록)이 보인다.
    for (uint32 z = 0; z < 2; ++z) {
        for (uint32 y = 0; y < 2; ++y) {
            SetAtlasVoxel(atlas, settings, 0, 0, y, z, 0);
            setRadiance(0, y, z, 0.0f, 0.0f);
        }
    }

    REQUIRE(render::BuildVoxelDirectionalReference(source, radiance.View(), directional.View()));
    CHECK(value(0, 0) == 0.0f && value(0, 1) == 1.0f && value(0, 3) == 1.0f);

    // 자식 페이지를 아직 만들지 않았으면 모든 면이 단계 1 voxel의 무방향 값이다(36.7.3절 VC8c).
    table[0] = render::VoxelPageTableEntry(render::VoxelUnbuiltBrick, render::VoxelNoBrick);
    table[64] = 0;
    SetAtlasVoxel(atlas, settings, 0, 0, 0, 0, 255);
    setRadiance(0, 0, 0, 0.25f, 0.75f);
    REQUIRE(render::BuildVoxelDirectionalReference(source, radiance.View(), directional.View()));
    for (uint32 face = 0; face < 6; ++face) {
        CHECK(value(face, 0) == 0.25f && value(face, 1) == 0.75f && value(face, 3) == 1.0f);
    }
}

// GI 요청은 계획 14.3절 순서에서 다음 쓸 수 있는 방식으로 내려간다: VoxelConeTracing을 쓸 수 있으면
// Radia·RayTraced 요청이 그것이 되고, 장치가 못 하면 사유 NoDeviceSupport로 None이 된다.
TEST(VoxelConeTracing_LoweringOrder) {
    using render::DynamicGiMethod;
    using render::IndirectLightingLowering;
    render::PostSettings post;
    render::IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = true;
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::Radia;
    render::IndirectLightingResolution resolved =
        render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::RayTraced;
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
    post.dynamicGlobalIlluminationMethod = DynamicGiMethod::VoxelConeTracing;
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::VoxelConeTracing &&
          resolved.giLowering == IndirectLightingLowering::None);
    caps.voxelConeTracingDevice = false;
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred, caps);
    CHECK(resolved.gi == DynamicGiMethod::None &&
          resolved.giLowering == IndirectLightingLowering::NoDeviceSupport);
    // 구현 전(지금 기본)은 NotImplemented로 None이다.
    resolved = render::ResolveIndirectLightingMethods(post, render::RenderPath::Deferred,
                                                      render::IndirectLightingCaps{});
    CHECK(resolved.gi == DynamicGiMethod::None &&
          resolved.giLowering == IndirectLightingLowering::NotImplemented);
}

// VC7a(36.4e절): 반투명 볼륨 froxel 격자는 slice(z) = log2(z × 0.01 + 1) × 4(끝 거리 8000 cm →
// 26)이고 역함수와 왕복한다. 격자는 ceil(크기 / 32)다. 셀 결과는 축 cone 여섯의 radiance 평균이라
// 아래만 radiance 바닥이면 −Z cone 하나의 1/6이다.
TEST(VoxelConeTracing_TranslucencyVolume) {
    CHECK(render::VoxelTranslucencySliceOf(0.0) == 0.0);
    CHECK(math::Abs(render::VoxelTranslucencySliceDepth(4.0) - 100.0) < 1.0e-9);
    const double endSlice = render::VoxelTranslucencySliceOf(render::VoxelTranslucencyEndDistance);
    CHECK(endSlice > render::VoxelTranslucencySliceCount - 1.0 &&
          endSlice <= static_cast<double>(render::VoxelTranslucencySliceCount));
    const double depths[] = {0.0, 9.0, 100.0, 1234.5, 8000.0};
    for (const double depth : depths) {
        CHECK(
            math::Abs(render::VoxelTranslucencySliceDepth(render::VoxelTranslucencySliceOf(depth)) -
                      depth) < 1.0e-6 * (1.0 + depth));
    }

    CHECK(render::VoxelTranslucencyGridSize(IntVec2(1280, 720)) == IntVec2(40, 23));
    CHECK(render::VoxelTranslucencyGridSize(IntVec2(33, 1)) == IntVec2(2, 1));
    CHECK(render::VoxelTranslucencyGridSize(IntVec2(0, 64)) == IntVec2(0, 2));

    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    SystemAllocator allocator;
    Array<uint8> atlas(allocator);
    Array<uint8> radiance(allocator);
    REQUIRE(atlas.TryResize(128u * 128u * 128u * 4u));
    REQUIRE(radiance.TryResize(128u * 128u * 128u * 8u));
    for (usize index = 0; index < atlas.Size(); ++index) {
        atlas[index] = 0;
    }

    for (usize index = 0; index < radiance.Size(); ++index) {
        radiance[index] = 0;
    }

    uint32 table[64];
    for (uint32& texel : table) {
        texel = render::VoxelNoBrick;
    }

    // z 페이지 0의 열여섯 페이지가 brick 0–15이고 voxel z 0–9(z < 100 cm)가 불투명·radiance (2, 1,
    // 0.5)다.
    const uint16 color[3] = {Float16::FromFloat(2.0f).bits, Float16::FromFloat(1.0f).bits,
                             Float16::FromFloat(0.5f).bits};
    for (uint32 page = 0; page < 16; ++page) {
        table[page] = page;
        const IntVec3 origin = render::VoxelBrickOrigin(settings, page);
        for (uint32 z = 0; z < 10; ++z) {
            for (uint32 y = 0; y < 16; ++y) {
                for (uint32 x = 0; x < 16; ++x) {
                    SetAtlasVoxel(atlas, settings, page, x, y, z, 255);
                    const usize texel =
                        (static_cast<usize>(origin.z + z) * 128u + (origin.y + y)) * 128u +
                        (origin.x + x);
                    for (usize channel = 0; channel < 3; ++channel) {
                        memcpy(radiance.Data() + texel * 8 + channel * 2, &color[channel], 2);
                    }
                }
            }
        }
    }

    const IntVec3 origins[1] = {IntVec3(0, 0, 0)};
    const render::VoxelOpacitySource source{settings, Span<const uint32>(table, 64), atlas.View(),
                                            Span<const IntVec3>(origins, 1)};
    const Vec3d position(320.0, 320.0, 150.0);
    Vec3d down;
    Vec3d up;
    (void)render::TraceVoxelConeLight(source, radiance.View(), position, Vec3d(0, 0, -1), down);
    (void)render::TraceVoxelConeLight(source, radiance.View(), position, Vec3d(0, 0, 1), up);
    const Vec3d irradiance =
        render::TraceVoxelTranslucencyIrradiance(source, radiance.View(), position);
    CHECK(down.x > 1.0 && up.x == 0.0);
    CHECK(irradiance.x > 0.0 && irradiance.x < down.x);
    CHECK(math::Abs(irradiance.x * 2.0 - irradiance.y * 4.0) < 1.0e-9 * irradiance.x);
    // 옆 cone 넷은 축 위만 표본해 바닥에 닿지 않는다(높이 300 — −Z cone 걸음이 z 57에서 바닥을
    // 표본한다). 그러면 −Z 몫만이다.
    const Vec3d high(320.0, 320.0, 300.0);
    Vec3d highDown;
    (void)render::TraceVoxelConeLight(source, radiance.View(), high, Vec3d(0, 0, -1), highDown);
    const Vec3d highIrradiance =
        render::TraceVoxelTranslucencyIrradiance(source, radiance.View(), high);
    CHECK(highDown.x > 0.0);
    CHECK(math::Abs(highIrradiance.x - highDown.x / 6.0) <= 1.0e-12 + 1.0e-9 * highDown.x);
    // radiance가 없으면 0이다.
    const Vec3d dark =
        render::TraceVoxelTranslucencyIrradiance(source, Span<const uint8>(), position);
    CHECK(dark.x == 0.0 && dark.y == 0.0 && dark.z == 0.0);
}

// VC7b(36.4e절): 회전각은 n × golden angle mod 2π이고, 고리 한 칸(2π / 5)만큼 돌리면 고리 cone이 한
// 칸씩 밀린다(법선 cone·가중은 그대로).
TEST(VoxelConeTracing_TemporalRotation) {
    const double turn = 2.0 * math::Pi<double>;
    CHECK(render::VoxelTemporalRotation(0) == 0.0);
    CHECK(math::Abs(render::VoxelTemporalRotation(1) - render::VoxelTemporalGoldenAngle) < 1.0e-12);
    for (uint32 frame = 0; frame < 64; ++frame) {
        const double angle = render::VoxelTemporalRotation(frame);
        CHECK(angle >= 0.0 && angle < turn);
    }

    const Vec3d raw(0.3, -0.4, 0.866);
    const Vec3d normal = raw * (1.0 / raw.Length());
    Vec3d base[render::VoxelConeCount];
    Vec3d rotated[render::VoxelConeCount];
    double baseWeights[render::VoxelConeCount];
    double rotatedWeights[render::VoxelConeCount];
    render::VoxelConeDirections(normal, base, baseWeights);
    render::VoxelConeDirections(normal, rotated, rotatedWeights,
                                turn / static_cast<double>(render::VoxelConeCount - 1));
    CHECK((rotated[0] - base[0]).Length() < 1.0e-12);
    for (uint32 ring = 1; ring < render::VoxelConeCount; ++ring) {
        const uint32 next = ring + 1 < render::VoxelConeCount ? ring + 1 : 1;
        CHECK((rotated[ring] - base[next]).Length() < 1.0e-9);
        CHECK(rotatedWeights[ring] == baseWeights[ring]);
    }
}

// 태양 그림자 맵 가시성(36.6e절 BW5e — 셰이더 VoxelSunVisibility와 같은 식): 바로 위 태양, 창
// 중심의 voxel(법선 +Z, 깊이 축 z). 맵이 모두 비면 1, 모두 가리면 0, 광원 공간 x 반쪽을 가리면
// 0.5(점 16개 중 8개 — voxel 중심이 texel 경계), 기울어진 법선은 voxel 밖 점을 빼고 남은 점만 본다,
// 맵 밖· 맵 없는 단계·축 없음·남은 점 없음은 −1이다.
TEST(VoxelConeTracing_SunShadowVisibility) {
    const render::VoxelConeTracingSettings voxels;
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.tangent = Vec3d(0.0, 1.0, 0.0);
    const Vec3d camera(0.0, 0.0, 0.0);
    render::ShadowViewSetup setup = render::MakeVoxelSunShadow(sun, 0, 0, 0, voxels, camera);
    setup.placed = true;
    const uint32 atlasSize = setup.tileResolution;
    const render::VoxelSunLevel levels[] = {render::MakeVoxelSunLevel(setup, camera)};
    REQUIRE(levels[0].resolution == setup.innerResolution && levels[0].resolution % 2 == 0);
    SystemAllocator allocator;
    Array<float> depth(allocator);
    REQUIRE(depth.TryResize(static_cast<usize>(atlasSize) * atlasSize));
    const auto fill = [&](float value, uint32 fromX) noexcept {
        for (uint32 y = 0; y < atlasSize; ++y) {
            for (uint32 x = 0; x < atlasSize; ++x) {
                depth[static_cast<usize>(y) * atlasSize + x] = x >= fromX ? value : 1.0f;
            }
        }
    };
    render::VoxelSunShadowSource source;
    source.depth = depth.View();
    source.atlasSize = atlasSize;
    source.levels = Span<const render::VoxelSunLevel>(levels, 1);
    source.lightIndex = 0;
    const double voxel = render::VoxelSizeOfLevel(voxels, 0);
    const Vec3d center(0.0, 0.0, voxel * 0.5);
    const Vec3d up(0.0, 0.0, 1.0);
    fill(1.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 0.5, voxel) == 1.0);
    fill(0.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 0.5, voxel) == 0.0);
    // 광원 축 x = −world x다: 안쪽 영역 오른쪽 반(world x < 0)만 가린다.
    fill(0.0f, levels[0].innerX + levels[0].resolution / 2);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 0.5, voxel) == 0.5);

    // 기울어진 법선(깊이 0): u = x 성분이 양인 점은 voxel 밖으로 빠지고 남은 점만 본다.
    const Vec3d tilted(0.6, 0.0, 0.8);
    fill(1.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, tilted, 2, 0.0, voxel) == 1.0);
    fill(0.0f, 0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, tilted, 2, 0.0, voxel) == 0.0);

    fill(1.0f, 0);
    const Vec3d far(1.0e6, 0.0, voxel * 0.5);
    CHECK(render::VoxelSunVisibilityReference(source, 0, far, up, 2, 0.5, voxel) == -1.0);
    CHECK(render::VoxelSunVisibilityReference(source, 1, center, up, 2, 0.5, voxel) == -1.0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, render::VoxelSurfaceAxisNone,
                                              0.5, voxel) == -1.0);
    CHECK(render::VoxelSunVisibilityReference(source, 0, center, up, 2, 2.0, voxel) == -1.0);
    const render::VoxelSunLevel missing[] = {render::VoxelSunLevel{}};
    render::VoxelSunShadowSource empty = source;
    empty.levels = Span<const render::VoxelSunLevel>(missing, 1);
    CHECK(render::VoxelSunVisibilityReference(empty, 0, center, up, 2, 0.5, voxel) == -1.0);
}

} // namespace voxel_cone_tracing_tests_file
