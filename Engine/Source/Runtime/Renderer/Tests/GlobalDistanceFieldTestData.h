#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/GlobalDistanceFieldSampling.h>
#include <Shared/GlobalDistanceFieldLayout.h>

// 전역 거리장의 표본·추적 시험이 읽는 데이터다(Docs/Design/Renderer 37.5c·37.5d절 4).
//
// 사용 예:
//   global_distance_field_test::SurfaceField sphere(allocator);
//   REQUIRE(sphere.Build(Vec3d(), 0));
//   const render::GlobalDistanceFieldData field = sphere.Data();
namespace rocks::global_distance_field_test {

inline constexpr double SphereRadius = 300.0;

enum class TestSurface : uint8 {
    Sphere,
    // YZ 평면에 놓인 양면의 얇은 판이다.
    Plate
};

// 구나 판 하나를 page 할당 규칙대로 담은 전역 거리장이다(중심은 원점, 축마다 page 8개, clipmap 둘).
struct SurfaceField {
    explicit SurfaceField(Allocator& allocator) noexcept
        : table(allocator), pages(allocator), coverage(allocator), mip(allocator) {
        layout.clipmapCount = 2;
        layout.pagesPerAxis = 8;
        layout.layers = 1;
        layout.atlasSlices = 1;
        layout.mipFactor = 4;
        layout.mipResolution = 14;
        layout.baseExtent = 800.0;
    }

    double Distance(const Vec3d& position) const noexcept {
        return surface == TestSurface::Plate ? math::Abs(position.x)
                                             : position.Length() - SphereRadius;
    }

    // page마다 coverage를 읽게 한다.
    void MarkCoverage() noexcept {
        for (uint32& entry : table) {
            if (entry != render::GlobalDistanceFieldNoPage) {
                entry |= render::GlobalDistanceFieldPageCoverageBit;
            }
        }
    }

    double Encode(double distance, double width) const noexcept {
        return math::Clamp(distance / (2.0 * width) + 0.5, 0.0, 1.0);
    }

    static uint8 Quantize(double encoded) noexcept {
        return static_cast<uint8>(encoded * 255.0 + 0.5);
    }

    // clipmap 0의 중심과 표의 시작을 정하고 내용을 만든다.
    bool Build(const Vec3d& center, uint32 scroll) noexcept {
        constexpr usize Side = render::GlobalDistanceFieldAtlasPagesPerAxis;
        if (!table.TryResize(usize{layout.clipmapCount} * layout.PagesPerClipmap()) ||
            !pages.TryResize(Side * Side * 512) || !coverage.TryResize(Side * Side * 64) ||
            !mip.TryResize(usize{14} * 14 * 28)) {
            return false;
        }

        uint32 next = 0;
        for (uint32 clipmap = 0; clipmap < layout.clipmapCount; ++clipmap) {
            render::GlobalDistanceFieldClipmap& at = placed[clipmap];
            at.center = clipmap == 0 ? center : Vec3d();
            for (uint32& axis : at.scroll) {
                axis = scroll;
            }

            const double page = layout.PageSize(clipmap);
            const double influence = layout.InfluenceRadius(clipmap);
            const Vec3d corner = at.center - Vec3d::Splat(layout.Extent(clipmap));
            for (uint32 index = 0; index < layout.PagesPerClipmap(); ++index) {
                const uint32 number[3] = {index % 8, index / 8 % 8, index / 64};
                const Vec3d origin =
                    corner + Vec3d(number[0] * page, number[1] * page, number[2] * page);
                const double middle = Distance(origin + Vec3d::Splat(0.5 * page));
                const double radius = 0.5 * page * math::Sqrt(3.0);
                const bool used = middle - radius <= influence && middle + radius >= -influence;
                table[usize{clipmap} * layout.PagesPerClipmap() +
                      render::GlobalDistanceFieldPageSlot(layout, at, number)] =
                    used ? next : render::GlobalDistanceFieldNoPage;
                if (used) {
                    FillPage(next++, origin, layout.VoxelSize(clipmap), influence);
                }
            }

            FillMip(clipmap, corner, influence * layout.mipFactor);
        }

        return next < Side * Side;
    }

    void FillPage(uint32 page, const Vec3d& origin, double voxel, double influence) noexcept {
        constexpr usize Width = usize{render::GlobalDistanceFieldAtlasPagesPerAxis} * 8;
        for (uint32 index = 0; index < 512; ++index) {
            const uint32 x = index % 8;
            const uint32 y = index / 8 % 8;
            const uint32 z = index / 64;
            const double value =
                Encode(Distance(origin + Vec3d(x * voxel, y * voxel, z * voxel)), influence);
            pages[(z * Width + page / 128 * 8 + y) * Width + page % 128 * 8 + x] = Quantize(value);
        }

        constexpr usize CoverageWidth = usize{render::GlobalDistanceFieldAtlasPagesPerAxis} * 4;
        for (uint32 index = 0; index < 64; ++index) {
            const uint32 x = index % 4;
            const uint32 y = index / 4 % 4;
            const uint32 z = index / 16;
            // 구는 X가 큰 쪽 절반만 두껍고, 판은 모두 얇다.
            coverage[(z * CoverageWidth + page / 128 * 4 + y) * CoverageWidth + page % 128 * 4 +
                     x] = x < 2 || surface == TestSurface::Plate ? 0 : 255;
        }
    }

    void FillMip(uint32 clipmap, const Vec3d& corner, double width) noexcept {
        const double texel = 2.0 * layout.Extent(clipmap) / layout.mipResolution;
        for (uint32 index = 0; index < 14 * 14 * 14; ++index) {
            const Vec3d position =
                corner + Vec3d((index % 14 + 0.5) * texel, (index / 14 % 14 + 0.5) * texel,
                               (index / 196 + 0.5) * texel);
            mip[usize{clipmap} * 14 * 14 * 14 + index] =
                Quantize(Encode(Distance(position), width));
        }
    }

    render::GlobalDistanceFieldData Data() const noexcept {
        render::GlobalDistanceFieldData data;
        data.layout = layout;
        data.clipmaps = placed;
        data.pageTable = table.View();
        data.pageAtlas = pages.View();
        data.coverageAtlas = coverage.View();
        data.mip = mip.View();
        return data;
    }

    TestSurface surface = TestSurface::Sphere;
    render::GlobalDistanceFieldLayout layout;
    render::GlobalDistanceFieldClipmap placed[2];
    Array<uint32> table;
    Array<uint8> pages;
    Array<uint8> coverage;
    Array<uint8> mip;
};

// 이웃 voxel 사이의 보간과 8비트 부호화의 오차 상한(cm)이다.
inline double Tolerance(const render::GlobalDistanceFieldLayout& layout, uint32 clipmap) noexcept {
    const double voxel = layout.VoxelSize(clipmap);
    return layout.InfluenceRadius(clipmap) / 255.0 + 3.0 * voxel * voxel / (4.0 * SphereRadius);
}

} // namespace rocks::global_distance_field_test
