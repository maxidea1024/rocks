#include "MaterialSceneTerrainRay.h"

#include "MaterialSceneTerrainContent.h"
#include "RaySceneReference.h"
#include "RaySurfaceComparison.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Shared/RaySceneLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 TerrainRayComponents = TerrainSceneComponentGrid * TerrainSceneComponentGrid;
constexpr double TerrainRayNormalTolerance = 2.0e-3;
constexpr uint32 TerrainRayMinimumPixels = 1000;
// 구멍을 견주는 픽셀(지형과 구멍 저마다)의 최소 수다.
constexpr uint32 TerrainHoleMinimumPixels = 200;

// component 하나를 LOD의 삼각형으로 편다. 높이는 heightmap의 그 mip에서 읽는다.
bool BuildTerrainRayReference(uint32 cx, uint32 cy, uint32 lod, RayTestMesh& out) noexcept {
    SystemAllocator allocator;
    Array<uint8> pixels(allocator);
    if (!FillTerrainSceneHeightmap(cx, cy, pixels)) {
        return false;
    }

    const uint32 side = (TerrainSceneSubsectionQuads + 1) >> lod;
    const uint32 width = side * TerrainSceneSubsections;
    usize mipBytes = 0;
    for (uint32 mip = 0; mip < lod; ++mip) {
        const usize mipWidth = width << (lod - mip);
        mipBytes += mipWidth * mipWidth * 4;
    }

    const double spacing = static_cast<double>(TerrainSceneSubsectionQuads) / (side - 1);
    for (uint32 y = 0; y < width; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            const uint8* const texel = pixels.Data() + mipBytes + (usize{y} * width + x) * 4;
            const double height = ((texel[2] << 8) + texel[1] - 32768.0) / 128.0;
            const double px = x / side * TerrainSceneSubsectionQuads + x % side * spacing;
            const double py = y / side * TerrainSceneSubsectionQuads + y % side * spacing;
            if (!out.positions.TryPushBack(Vec3(static_cast<float>(px), static_cast<float>(py),
                                                static_cast<float>(height)))) {
                return false;
            }
        }
    }

    for (uint32 y = 0; y + 1 < width; ++y) {
        for (uint32 x = 0; x + 1 < width; ++x) {
            // subsection 사이의 정점은 같은 자리에 둘이라 사각형이 없다.
            if ((x + 1) % side == 0 || (y + 1) % side == 0) {
                continue;
            }

            const uint32 i00 = y * width + x;
            const uint32 i11 = i00 + width + 1;
            const uint32 corners[] = {i00, i11, i00 + 1, i00, i00 + width, i11};
            if (!out.indices.TryAppend(Span<const uint32>(corners))) {
                return false;
            }
        }
    }

    const render::RenderMeshSection section{0, static_cast<uint32>(out.indices.Size())};
    return out.sections.TryPushBack(section).IsOk();
}

// 화면의 법선이 CPU 추적과 같은가다.
bool SameTerrainRayNormals(const TerrainRaySceneReadback& run, uint32 frame, uint32 lod) noexcept {
    SystemAllocator allocator;
    RayTestMesh meshes[TerrainRayComponents] = {RayTestMesh(allocator), RayTestMesh(allocator),
                                                RayTestMesh(allocator), RayTestMesh(allocator)};
    RayTestInstance instances[TerrainRayComponents];
    for (uint32 index = 0; index < TerrainRayComponents; ++index) {
        const uint32 cx = index % TerrainSceneComponentGrid;
        const uint32 cy = index / TerrainSceneComponentGrid;
        if (!BuildTerrainRayReference(cx, cy, lod, meshes[index])) {
            return false;
        }

        instances[index].mesh = &meshes[index];
        instances[index].localToWorld =
            TerrainSceneDesc(cx, cy, render::RenderHandle{}, {}, {}).localToWorld;
        instances[index].sectionFlags[0] = render::RayGeometryCastShadow;
    }

    const Array<uint8>& image = run.frames[frame].color;
    uint32 covered = 0;
    uint32 wrong = 0;
    int32 firstWrong = -1;
    for (int32 index = 0; index < run.size * run.size; ++index) {
        const double x = (index % run.size + 0.5) / run.size * 2.0 - 1.0;
        const double y = (index / run.size + 0.5) / run.size * 2.0 - 1.0;
        RayTestRay ray;
        ray.start = run.camera;
        ray.direction = Vec3d(1.0, x, -y).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        ray.maximum = 1.0e5;
        ray.mask = render::RayMaskOpaque;
        const RayTestHit hit = TraceRayTestScene(instances, ray);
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

// 검정이 아닌 픽셀이다. 하늘과 광원이 없어 아무것도 없는 자리는 래스터도 광선도 검정이다. NaN은
// 보이는 것으로 센다.
bool SeesTerrain(const TerrainRaySceneReadback& run, uint32 frame, int32 x, int32 y) noexcept {
    const usize pixel = static_cast<usize>(y) * static_cast<usize>(run.size) + x;
    uint16 texel[4];
    platform::MemoryCopy(texel, run.frames[frame].color.Data() + pixel * sizeof(texel),
                         sizeof(texel));
    for (uint32 axis = 0; axis < 3; ++axis) {
        if (!(platform::PlatformMath::HalfToFloat(texel[axis]) <= 0.01f)) {
            return true;
        }
    }

    return false;
}

// 래스터(frame)와 광선(frame + 1)이 같은 구멍을 보는가다. 먼 곳은 래스터의 마스크가 거친 mip에서
// 뭉개지므로 가까운 아래쪽 1/4만 보고, 둘레 3 × 3이 고르지 않은 픽셀(구멍의 경계)은 뺀다.
bool SameTerrainHoles(const TerrainRaySceneReadback& run, uint32 frame) noexcept {
    uint32 counts[2] = {};
    uint32 wrong = 0;
    int32 firstX = -1;
    int32 firstY = -1;
    for (int32 y = run.size * 3 / 4; y + 1 < run.size; ++y) {
        for (int32 x = 1; x + 1 < run.size; ++x) {
            const bool expected = SeesTerrain(run, frame, x, y);
            bool interior = true;
            for (int32 offset = 0; offset < 9; ++offset) {
                interior = interior && SeesTerrain(run, frame, x + offset % 3 - 1,
                                                   y + offset / 3 - 1) == expected;
            }

            if (!interior) {
                continue;
            }

            ++counts[expected ? 1 : 0];
            if (SeesTerrain(run, frame + 1, x, y) != expected) {
                firstX = wrong == 0 ? x : firstX;
                firstY = wrong == 0 ? y : firstY;
                ++wrong;
            }
        }
    }

    const bool enough =
        counts[0] >= TerrainHoleMinimumPixels && counts[1] >= TerrainHoleMinimumPixels;
    if (wrong != 0 || !enough) {
        printf("    frame %u: %u pixels differ from the raster (first at %d, %d), %u hole and %u "
               "terrain pixels\n",
               frame + 2, wrong, firstX, firstY, counts[0], counts[1]);
    }

    return wrong == 0 && enough;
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
    check(SameTerrainHoles(run, TerrainRaySceneHolesRaster),
          "scene RT rays pass through the holes of the terrain");
    check(SameTerrainHoles(run, TerrainRaySceneCoarseHolesRaster),
          "scene RT rays pass through the holes in the first frame of another LOD");
    if (!run.shadesHits) {
        return;
    }

    RaySurfaceImages images;
    images.width = run.size;
    images.height = run.size;
    images.gbufferA = run.gbufferA.View();
    images.rays = run.frames[TerrainRaySceneSurface].color.View();
    const RaySurfaceDifference difference = CompareRaySurface(images, RaySurfaceKind::Normal);
    check(ReportRaySurface("scene RT normal", images, difference, TerrainRayMinimumPixels),
          "scene RT ray hits find the shading normal of the raster");
}

} // namespace sandbox
