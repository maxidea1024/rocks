#include "MaterialSceneTerrainRay.h"

#include "MaterialSceneTerrainContent.h"
#include "MaterialSceneTerrainRayNormal.h"
#include "RaySurfaceComparison.h"
#include "TerrainRayReference.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 TerrainRayComponents = TerrainSceneComponentGrid * TerrainSceneComponentGrid;
constexpr double TerrainRayNormalTolerance = 2.0e-3;
constexpr uint32 TerrainRayMinimumPixels = 1000;
// 구멍을 견주는 픽셀(지형과 구멍 저마다)의 최소 수다.
constexpr uint32 TerrainHoleMinimumPixels = 200;

// 화면의 법선이 CPU 추적과 같은가다.
bool SameTerrainRayNormals(const TerrainRaySceneReadback& run, uint32 frame, uint32 lod) noexcept {
    SystemAllocator allocator;
    TerrainRayReference reference(allocator);
    if (!reference.Build(lod)) {
        return false;
    }

    const Array<uint8>& image = run.frames[frame].color;
    uint32 covered = 0;
    uint32 wrong = 0;
    int32 firstWrong = -1;
    for (int32 index = 0; index < run.size * run.size; ++index) {
        const RayTestHit hit = reference.Trace(
            run.camera, TerrainRayDirection(run, index % run.size, index / run.size));
        if (hit.ambiguous) {
            continue;
        }

        covered += hit.found ? 1u : 0u;
        const Vec3d expected =
            hit.found ? hit.normal * 0.5 + Vec3d::Splat(0.5) : Vec3d(0.0, 0.0, 0.0);
        uint16 texel[4];
        platform::MemoryCopy(texel, image.Data() + static_cast<usize>(index) * sizeof(texel),
                             sizeof(texel));
        bool same = true;
        for (uint32 axis = 0; axis < 3; ++axis) {
            // NaN도 틀린 값이다.
            same = same && math::Abs(platform::PlatformMath::HalfToFloat(texel[axis]) -
                                     expected[axis]) < TerrainRayNormalTolerance;
        }

        if (!same && firstWrong < 0) {
            firstWrong = index;
        }

        wrong += same ? 0u : 1u;
    }

    if (wrong != 0 || covered < TerrainRayMinimumPixels) {
        printf("    frame %u: %u pixels differ (first at %d, %d), %u of %d see the terrain\n",
               frame + 1, wrong, firstWrong % run.size, firstWrong / run.size, covered,
               run.size * run.size);
    }

    return wrong == 0 && covered >= TerrainRayMinimumPixels;
}

// 장면 색(RGBA16Float)의 픽셀 하나다. 알파는 읽지 않는다.
Vec3d ReadTerrainColor(Span<const uint8> color, int32 size, int32 x, int32 y) noexcept {
    const usize pixel = static_cast<usize>(y) * static_cast<usize>(size) + x;
    uint16 texel[4];
    platform::MemoryCopy(texel, color.Data() + pixel * sizeof(texel), sizeof(texel));
    return Vec3d(platform::PlatformMath::HalfToFloat(texel[0]),
                 platform::PlatformMath::HalfToFloat(texel[1]),
                 platform::PlatformMath::HalfToFloat(texel[2]));
}

// 검정이 아닌 픽셀이다. 하늘과 광원이 없어 아무것도 없는 자리는 래스터도 광선도 검정이다. NaN은
// 보이는 것으로 센다.
bool SeesTerrain(Span<const uint8> color, int32 size, int32 x, int32 y) noexcept {
    const Vec3d value = ReadTerrainColor(color, size, x, y);
    return !(value.x <= 0.01) || !(value.y <= 0.01) || !(value.z <= 0.01);
}

// 마스크 머티리얼(M_Masked)은 칸마다 좌표가 작은 쪽의 사분면을 뚫는다. 마스크 텍스처의 texel
// 하나만큼 넓게 본다. 그 안에서는 샘플러가 섞은 값이 구멍일 수도 지형일 수도 있다.
bool InTerrainHole(const Vec2d& grid) noexcept {
    constexpr double Texel = 1.0 / 16.0;
    const double x = grid.x + Texel;
    const double y = grid.y + Texel;
    return x - math::Floor(x) < 0.5 + 2.0 * Texel && y - math::Floor(y) < 0.5 + 2.0 * Texel;
}

// 픽셀의 광선이 처음 만나는 지형이 구멍인가다.
bool StartsThroughTerrainHole(const TerrainRaySceneReadback& run,
                              const TerrainRayReference& reference, int32 x, int32 y) noexcept {
    const Vec3d direction = TerrainRayDirection(run, x, y);
    const RayTestHit hit = reference.Trace(run.camera, direction);
    return hit.found && hit.frontFace &&
           InTerrainHole(TerrainRayReference::GridOf(run.camera + direction / direction.Length() *
                                                                      hit.distance));
}

// 래스터와 광선의 구멍을 견준 결과다.
struct TerrainHoleDifference {
    // 견준 픽셀의 수다(구멍, 지형).
    uint32 counts[2] = {};
    uint32 wrong = 0;
    int32 firstX = -1;
    int32 firstY = -1;
};

// 먼 곳은 래스터의 마스크가 거친 mip에서 뭉개지므로 가까운 아래쪽 1/4만 보고, 둘레 3 × 3이 고르지
// 않은 픽셀(구멍의 경계)은 뺀다. 구멍을 지난 광선은 언덕의 뒷면에 닿을 수 있는데 래스터는 뒷면을
// 그리지 않아 그 너머(다른 지형이나 빈 곳)를 본다. 그래서 뒷면에 닿은 픽셀은 처음 만나는 지형이
// 구멍이면 빼고, 구멍이 아니면 광선이 앞면을 놓친 것이므로 다른 픽셀로 센다.
TerrainHoleDifference CompareTerrainHoles(const TerrainRaySceneReadback& run,
                                          const TerrainRayReference& reference,
                                          Span<const uint8> raster,
                                          Span<const uint8> rays) noexcept {
    TerrainHoleDifference result;
    for (int32 y = run.size * 3 / 4; y + 1 < run.size; ++y) {
        for (int32 x = 1; x + 1 < run.size; ++x) {
            const bool expected = SeesTerrain(raster, run.size, x, y);
            bool interior = true;
            for (int32 offset = 0; offset < 9; ++offset) {
                interior = interior && SeesTerrain(raster, run.size, x + offset % 3 - 1,
                                                   y + offset / 3 - 1) == expected;
            }

            if (!interior) {
                continue;
            }

            const bool seen = SeesTerrain(rays, run.size, x, y);
            const Vec3d normal =
                ReadTerrainColor(rays, run.size, x, y) * 2.0 - Vec3d(1.0, 1.0, 1.0);
            const bool back = seen && Dot(normal, TerrainRayDirection(run, x, y)) > 0.0;
            if (back && StartsThroughTerrainHole(run, reference, x, y)) {
                continue;
            }

            ++result.counts[expected ? 1 : 0];
            if (seen != expected || back) {
                result.firstX = result.wrong == 0 ? x : result.firstX;
                result.firstY = result.wrong == 0 ? y : result.firstY;
                ++result.wrong;
            }
        }
    }

    return result;
}

// 래스터(frame)와 광선(frame + 1)이 같은 구멍을 보는가다.
bool SameTerrainHoles(const TerrainRaySceneReadback& run, const TerrainRayReference& reference,
                      uint32 frame) noexcept {
    const TerrainHoleDifference result = CompareTerrainHoles(
        run, reference, run.frames[frame].color.View(), run.frames[frame + 1].color.View());
    const bool enough = result.counts[0] >= TerrainHoleMinimumPixels &&
                        result.counts[1] >= TerrainHoleMinimumPixels;
    if (result.wrong != 0 || !enough) {
        printf("    frame %u: %u pixels differ from the raster (first at %d, %d), %u hole and %u "
               "terrain pixels\n",
               frame + 2, result.wrong, result.firstX, result.firstY, result.counts[0],
               result.counts[1]);
    }

    return result.wrong == 0 && enough;
}

// 위의 비교가 틀린 광선을 놓치지 않는가다. 광선의 화면을 앞면 하나로 채우면 구멍의 픽셀이 모두,
// 뒷면 하나로 채우면 견주는 픽셀이 모두 다르다고 나와야 한다.
bool FindsWrongTerrainHoles(const TerrainRaySceneReadback& run,
                            const TerrainRayReference& reference, uint32 frame) noexcept {
    SystemAllocator allocator;
    Array<uint8> rays(allocator);
    if (!rays.TryResize(run.frames[frame + 1].color.Size()).IsOk()) {
        return false;
    }

    TerrainHoleDifference results[2];
    for (uint32 back = 0; back < 2; ++back) {
        // 광선의 X는 늘 양수이므로 법선 -X는 앞면이고 +X는 뒷면이다(0.5는 성분 0이다).
        const uint16 half = platform::PlatformMath::FloatToHalf(0.5f);
        const uint16 one = platform::PlatformMath::FloatToHalf(1.0f);
        const uint16 texel[4] = {back != 0 ? one : uint16(0), half, half, one};
        for (usize offset = 0; offset < rays.Size(); offset += sizeof(texel)) {
            platform::MemoryCopy(rays.Data() + offset, texel, sizeof(texel));
        }

        results[back] =
            CompareTerrainHoles(run, reference, run.frames[frame].color.View(), rays.View());
    }

    const TerrainHoleDifference& front = results[0];
    const TerrainHoleDifference& behind = results[1];
    return front.counts[0] >= TerrainHoleMinimumPixels && front.wrong == front.counts[0] &&
           behind.counts[1] >= TerrainHoleMinimumPixels &&
           behind.wrong == behind.counts[0] + behind.counts[1];
}

} // namespace

void CheckTerrainRayScene(const TerrainRaySceneReadback& run, TerrainRaySceneCheck check) noexcept {
    if (!run.traces) {
        return;
    }

    check(run.present && run.frames.Size() == TerrainRaySceneFrames, "scene RT draws its frames");
    if (!run.present || run.frames.Size() != TerrainRaySceneFrames) {
        return;
    }

    // (빌드한 수, 갱신한 수, 장면에 넣은 수, 불투명도 테이블)이다.
    constexpr uint32 All = TerrainRayComponents;
    constexpr uint32 Expected[TerrainRaySceneFrames][4] = {
        {0, 0, 0, 0},       {All, 0, All, 0}, {0, 0, All, 0},    {All, 0, All, 0},
        {All, 0, All, 0},   {0, 0, 0, 0},     {All, 0, All, 0},  {0, 0, 0, 0},
        {0, All, All, All}, {0, 0, 0, 0},     {All, 0, All, All}};
    bool counts = true;
    for (uint32 frame = 0; frame < TerrainRaySceneFrames; ++frame) {
        // 광선을 쏘지 않는 프레임이다.
        if (IsTerrainRasterFrame(frame)) {
            continue;
        }

        const TerrainRaySceneReadback::Frame& drawn = run.frames[frame];
        const bool same =
            drawn.built == Expected[frame][0] && drawn.updated == Expected[frame][1] &&
            drawn.instances == Expected[frame][2] && drawn.opacityTables == Expected[frame][3] &&
            drawn.waitingOpacityTables == 0;
        if (!same) {
            printf("    frame %u: %u built, %u updated, %u instances, %u opacity tables, %u "
                   "waiting\n",
                   frame + 1, drawn.built, drawn.updated, drawn.instances, drawn.opacityTables,
                   drawn.waitingOpacityTables);
        }

        counts = counts && same;
    }

    check(counts, "scene RT waits for the heightmap and builds terrain only when its LOD changes");
    check(SameTerrainRayNormals(run, TerrainRaySceneBuilt, 1) &&
              SameTerrainRayNormals(run, TerrainRaySceneUnchanged, 1),
          "scene RT rays see the terrain of the forced LOD");
    check(SameTerrainRayNormals(run, TerrainRaySceneFiner, 0), "scene RT rays follow a finer LOD");
    check(SameTerrainRayNormals(run, TerrainRaySceneBiased, 1),
          "scene RT rays use the ray scene LOD bias");
    SystemAllocator allocator;
    TerrainRayReference fine(allocator);
    TerrainRayReference coarse(allocator);
    const bool built = fine.Build(0) && coarse.Build(1);
    check(built && SameTerrainHoles(run, fine, TerrainRaySceneHolesRaster),
          "scene RT rays pass through the holes of the terrain");
    check(built && SameTerrainHoles(run, coarse, TerrainRaySceneCoarseHolesRaster),
          "scene RT rays pass through the holes in the first frame of another LOD");
    check(built && FindsWrongTerrainHoles(run, fine, TerrainRaySceneHolesRaster),
          "scene RT hole comparison finds a front face in a hole and a missed front face");
    if (!run.shadesHits) {
        return;
    }

    Array<uint8> otherMips(allocator);
    check(built && SameTerrainShadingNormals(run, fine, otherMips),
          "scene RT ray hits find the shading normal of the heightmap");
    RaySurfaceImages images;
    images.width = run.size;
    images.height = run.size;
    images.gbufferA = run.gbufferA.View();
    images.rays = run.frames[TerrainRaySceneSurface].color.View();
    const RaySurfaceDifference difference = CompareRaySurface(
        images, RaySurfaceKind::Normal, RaySurfaceFilter{nullptr, otherMips.View()});
    check(ReportRaySurface("scene RT normal", images, difference, TerrainRayMinimumPixels),
          "scene RT ray hits find the shading normal of the raster");
}

} // namespace sandbox
