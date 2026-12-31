#include "MaterialSceneTerrainRayNormal.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 NormalComponents = TerrainSceneComponentGrid * TerrainSceneComponentGrid;
constexpr uint32 NormalSubsectionTexels = TerrainSceneSubsectionQuads + 1;
constexpr uint32 NormalTexels = NormalSubsectionTexels * TerrainSceneSubsections;
constexpr uint32 NormalLastMip = 4;
constexpr double NormalTolerance = 0.004;
// 비스듬히 닿는 이웃을 자르는 사인이다(RayHitSurface.rsf의 RayConeMinimumSine).
constexpr double NormalConeMinimumSine = 0.05;
// mip이 바뀌는 경계에서 이 비율 안의 기울기는 두 mip을 모두 옳다고 본다.
constexpr double NormalMipStepRatio = 1.014;
constexpr uint32 NormalMinimumPixels = 1000;
// 이보다 적으면 mip을 고르는 식을 시험하지 못한다.
constexpr uint32 NormalMinimumCoarserPixels = 16;
constexpr uint32 NormalMaximumOtherMips = 64;

// 지형에 맞은 자리의 heightmap이다.
struct HeightmapPlace {
    uint32 component = 0;
    // texel 단위의 자리(mip 0)다. 칸 하나가 texel 하나다.
    Vec2d texel;
};

// subsection 사이의 정점은 texel이 둘이다.
HeightmapPlace PlaceOnHeightmap(const Vec3d& world) noexcept {
    const Vec2d grid = TerrainRayReference::GridOf(world);
    const double values[2] = {grid.x, grid.y};
    double components[2];
    double texels[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        components[axis] = math::Clamp(math::Floor(values[axis] / TerrainSceneComponentQuads), 0.0,
                                       TerrainSceneComponentGrid - 1.0);
        const double inside = values[axis] - components[axis] * TerrainSceneComponentQuads;
        const double subsection = math::Clamp(math::Floor(inside / TerrainSceneSubsectionQuads),
                                              0.0, TerrainSceneSubsections - 1.0);
        texels[axis] = inside + subsection + 0.5;
    }

    HeightmapPlace place;
    place.component = static_cast<uint32>(components[1]) * TerrainSceneComponentGrid +
                      static_cast<uint32>(components[0]);
    place.texel = Vec2d(texels[0], texels[1]);
    return place;
}

class HeightmapNormals {
public:
    explicit HeightmapNormals(Allocator& allocator) noexcept
        : texels_{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                  Array<uint8>(allocator)} {
    }

    bool Fill() noexcept {
        bool ok = true;
        for (uint32 index = 0; index < NormalComponents; ++index) {
            ok = ok && FillTerrainSceneHeightmap(index % TerrainSceneComponentGrid,
                                                 index / TerrainSceneComponentGrid, texels_[index]);
        }

        return ok;
    }

    // 정점 입력과 같은 식으로 푼 법선을 화면의 부호화(n × 0.5 + 0.5)로 돌려준다.
    Vec3d Sample(const HeightmapPlace& place, uint32 mip) const noexcept {
        const int32 size = static_cast<int32>(NormalTexels >> mip);
        const double scale = 1.0 / static_cast<double>(1u << mip);
        const double x = place.texel.x * scale - 0.5;
        const double y = place.texel.y * scale - 0.5;
        const int32 left = static_cast<int32>(math::Floor(x));
        const int32 top = static_cast<int32>(math::Floor(y));
        Vec2d packed(0.0, 0.0);
        for (int32 corner = 0; corner < 4; ++corner) {
            const int32 dx = corner % 2;
            const int32 dy = corner / 2;
            const double weight =
                (dx != 0 ? x - left : 1.0 - (x - left)) * (dy != 0 ? y - top : 1.0 - (y - top));
            packed = packed + Texel(place.component, mip, math::Clamp(left + dx, 0, size - 1),
                                    math::Clamp(top + dy, 0, size - 1)) *
                                  weight;
        }

        const double nx = packed.x * 2.0 - 1.0;
        const double ny = packed.y * 2.0 - 1.0;
        const double nz = math::Sqrt(math::Max(1.0 - nx * nx - ny * ny, 0.0));
        return Vec3d(packed.x, packed.y, nz * 0.5 + 0.5);
    }

private:
    // BGRA8의 B와 A가 법선의 x와 y다.
    Vec2d Texel(uint32 component, uint32 mip, int32 x, int32 y) const noexcept {
        usize first = 0;
        for (uint32 above = 0; above < mip; ++above) {
            const usize size = NormalTexels >> above;
            first += size * size;
        }

        const usize row = static_cast<usize>(y) * (NormalTexels >> mip);
        const uint8* const texel =
            texels_[component].Data() + (first + row + static_cast<usize>(x)) * 4;
        return Vec2d(texel[0] / 255.0, texel[3] / 255.0);
    }

    Array<uint8> texels_[NormalComponents];
};

// 샘플러가 고르는 mip이다. texels는 두 기울기 가운데 긴 쪽의 길이다(mip 0의 texel). 가장 가까운 mip
// 하나를 읽으므로 2^(mip + 0.5)에서 바뀐다.
uint32 NearestMip(double texels) noexcept {
    uint32 mip = 0;
    double step = 1.4142135623730951;
    while (mip < NormalLastMip && texels >= step) {
        ++mip;
        step *= 2.0;
    }

    return mip;
}

// 면 위에서 움직인 양(cm)을 heightmap의 texel 길이로 바꾼다.
double TexelLength(const Vec3d& moved) noexcept {
    return Vec2d(moved.x, moved.y).Length() / TerrainSceneQuadSize;
}

struct SurfacePoint {
    Vec3d fromCamera;
    Vec3d normal;
};

// 광선이 고르는 기울기다. 폭만큼 나란히 옮긴 두 광선이 면에 닿는 자리까지다(RayHitSurface.rsf).
double ConeTexels(const TerrainRaySceneReadback& run, const SurfacePoint& point, int32 x,
                  int32 y) noexcept {
    const Vec3d fallback(1.0, 0.0, 0.0);
    const Vec3d direction = TerrainRayDirection(run, x, y).NormalizedOr(fallback);
    const Vec3d beside = TerrainRayDirection(run, x + 1, y).NormalizedOr(fallback);
    const double width = (beside - direction).Length() * point.fromCamera.Length();
    const Vec3d right = Cross(Vec3d(0.0, 0.0, 1.0), direction).NormalizedOr(fallback);
    const Vec3d up = Cross(direction, right);
    const double facing = math::Min(Dot(point.normal, direction), -NormalConeMinimumSine);
    double longest = 0.0;
    const Vec3d axes[2] = {right * width, up * width};
    for (const Vec3d& axis : axes) {
        const Vec3d moved = axis - direction * (Dot(point.normal, axis) / facing);
        // 각을 자르면 옮긴 자리가 면을 벗어난다. 셰이더의 무게는 면에 내린 자리의 것이다.
        longest = math::Max(longest, TexelLength(moved - point.normal * Dot(point.normal, moved)));
    }

    return longest;
}

// 래스터가 고르는 기울기다. 2 × 2 픽셀의 첫 줄과 첫 칸의 차이이고, 삼각형 밖의 픽셀은 그 면을 넓힌
// 자리다. 면이 이웃 픽셀의 시선과 만나지 않으면 아주 큰 값이다.
double RasterTexels(const TerrainRaySceneReadback& run, const SurfacePoint& point, int32 x,
                    int32 y) noexcept {
    const double plane = Dot(point.normal, point.fromCamera);
    const int32 left = x - x % 2;
    const int32 top = y - y % 2;
    Vec3d places[3];
    for (int32 index = 0; index < 3; ++index) {
        const Vec3d direction =
            TerrainRayDirection(run, left + (index == 1 ? 1 : 0), top + (index == 2 ? 1 : 0));
        const double facing = Dot(point.normal, direction);
        if (facing > -1.0e-6) {
            return 1.0e6;
        }

        places[index] = direction * (plane / facing);
    }

    return math::Max(TexelLength(places[1] - places[0]), TexelLength(places[2] - places[0]));
}

} // namespace

bool SameTerrainShadingNormals(const TerrainRaySceneReadback& run,
                               const TerrainRayReference& reference,
                               Array<uint8>& otherMips) noexcept {
    SystemAllocator allocator;
    HeightmapNormals normals(allocator);
    const usize pixels = static_cast<usize>(run.size) * static_cast<usize>(run.size);
    const Array<uint8>& image = run.frames[TerrainRaySceneSurface].color;
    uint16 texel[4];
    if (!normals.Fill() || !otherMips.TryResize(pixels) || image.Size() != pixels * sizeof(texel)) {
        return false;
    }

    uint32 compared = 0;
    uint32 coarser = 0;
    uint32 other = 0;
    uint32 wrong = 0;
    int32 firstWrong = -1;
    for (int32 index = 0; index < run.size * run.size; ++index) {
        const usize pixel = static_cast<usize>(index);
        otherMips[pixel] = 0;
        const int32 x = index % run.size;
        const int32 y = index / run.size;
        const Vec3d direction = TerrainRayDirection(run, x, y);
        const RayTestHit hit = reference.Trace(run.camera, direction);
        if (!hit.found || hit.ambiguous) {
            continue;
        }

        const SurfacePoint point{direction / direction.Length() * hit.distance, hit.normal};
        const double cone = ConeTexels(run, point, x, y);
        const double raster = RasterTexels(run, point, x, y);
        const uint32 mips[2] = {NearestMip(cone / NormalMipStepRatio),
                                NearestMip(cone * NormalMipStepRatio)};
        const bool sameMip = mips[0] == mips[1] &&
                             NearestMip(raster / NormalMipStepRatio) == mips[0] &&
                             NearestMip(raster * NormalMipStepRatio) == mips[0];
        otherMips[pixel] = sameMip ? 0 : 1;
        other += sameMip ? 0u : 1u;
        coarser += mips[0] != 0 ? 1u : 0u;
        platform::MemoryCopy(texel, image.Data() + pixel * sizeof(texel), sizeof(texel));
        const HeightmapPlace place = PlaceOnHeightmap(run.camera + point.fromCamera);
        bool found = false;
        for (const uint32 mip : mips) {
            const Vec3d expected = normals.Sample(place, mip);
            bool same = true;
            for (uint32 axis = 0; axis < 3; ++axis) {
                // NaN도 틀린 값이다.
                same = same && math::Abs(platform::PlatformMath::HalfToFloat(texel[axis]) -
                                         expected[axis]) <= NormalTolerance;
            }

            found = found || same;
        }

        ++compared;
        if (!found) {
            firstWrong = wrong == 0 ? index : firstWrong;
            ++wrong;
        }
    }

    const bool ok = wrong == 0 && compared >= NormalMinimumPixels &&
                    coarser >= NormalMinimumCoarserPixels && other <= NormalMaximumOtherMips;
    printf("    scene RT heightmap normal: %u of %u pixels differ, %u read a coarser mip, %u read "
           "another mip than the raster and are left out of its comparison\n",
           wrong, compared, coarser, other);
    if (wrong != 0) {
        printf("      first at (%d, %d)\n", firstWrong % run.size, firstWrong / run.size);
    }

    return ok;
}

} // namespace sandbox
