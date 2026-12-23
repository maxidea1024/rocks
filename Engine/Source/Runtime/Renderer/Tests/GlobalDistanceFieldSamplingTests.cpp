#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/GlobalDistanceFieldSampling.h>
#include <Shared/GlobalDistanceFieldLayout.h>
#include <TestSupport/Test.h>

// 전역 거리장 표본의 CPU 짝 시험이다(Docs/Design/Renderer 37.5c절 4): 해석한 구, page 경계, clipmap
// 경계, 감싼 자리, coverage, 거친 거리.
using namespace rocks;
using namespace rocks::render;

namespace global_distance_field_sampling_tests_file {

constexpr double SphereRadius = 300.0;

// 구 하나를 page 할당 규칙대로 담은 전역 거리장이다(중심은 원점, 축마다 page 8개, clipmap 둘).
struct SphereField {
    explicit SphereField(Allocator& allocator) noexcept
        : table(allocator), pages(allocator), coverage(allocator), mip(allocator) {
        layout.clipmapCount = 2;
        layout.pagesPerAxis = 8;
        layout.layers = 1;
        layout.atlasSlices = 1;
        layout.mipFactor = 4;
        layout.mipResolution = 14;
        layout.baseExtent = 800.0;
    }

    static double Distance(const Vec3d& position) noexcept {
        return position.Length() - SphereRadius;
    }

    double Encode(double distance, double width) const noexcept {
        return math::Clamp(distance / (2.0 * width) + 0.5, 0.0, 1.0);
    }

    static uint8 Quantize(double encoded) noexcept {
        return static_cast<uint8>(encoded * 255.0 + 0.5);
    }

    // clipmap 0의 중심과 표의 시작을 정하고 내용을 만든다.
    bool Build(const Vec3d& center, uint32 scroll) noexcept {
        constexpr usize Side = GlobalDistanceFieldAtlasPagesPerAxis;
        if (!table.TryResize(usize{layout.clipmapCount} * layout.PagesPerClipmap()) ||
            !pages.TryResize(Side * Side * 512) || !coverage.TryResize(Side * Side * 64) ||
            !mip.TryResize(usize{14} * 14 * 28)) {
            return false;
        }

        uint32 next = 0;
        for (uint32 clipmap = 0; clipmap < layout.clipmapCount; ++clipmap) {
            GlobalDistanceFieldClipmap& at = placed[clipmap];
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
                      GlobalDistanceFieldPageSlot(layout, at, number)] =
                    used ? next : GlobalDistanceFieldNoPage;
                if (used) {
                    FillPage(next++, origin, layout.VoxelSize(clipmap), influence);
                }
            }

            FillMip(clipmap, corner, influence * layout.mipFactor);
        }

        return next < Side * Side;
    }

    void FillPage(uint32 page, const Vec3d& origin, double voxel, double influence) noexcept {
        constexpr usize Width = usize{GlobalDistanceFieldAtlasPagesPerAxis} * 8;
        for (uint32 index = 0; index < 512; ++index) {
            const uint32 x = index % 8;
            const uint32 y = index / 8 % 8;
            const uint32 z = index / 64;
            const double value =
                Encode(Distance(origin + Vec3d(x * voxel, y * voxel, z * voxel)), influence);
            pages[(z * Width + page / 128 * 8 + y) * Width + page % 128 * 8 + x] = Quantize(value);
        }

        constexpr usize CoverageWidth = usize{GlobalDistanceFieldAtlasPagesPerAxis} * 4;
        for (uint32 index = 0; index < 64; ++index) {
            const uint32 x = index % 4;
            const uint32 y = index / 4 % 4;
            const uint32 z = index / 16;
            // X가 큰 쪽 절반만 두껍다.
            coverage[(z * CoverageWidth + page / 128 * 4 + y) * CoverageWidth + page % 128 * 4 +
                     x] = x < 2 ? 0 : 255;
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

    GlobalDistanceFieldData Data() const noexcept {
        GlobalDistanceFieldData data;
        data.layout = layout;
        data.clipmaps = placed;
        data.pageTable = table.View();
        data.pageAtlas = pages.View();
        data.coverageAtlas = coverage.View();
        data.mip = mip.View();
        return data;
    }

    GlobalDistanceFieldLayout layout;
    GlobalDistanceFieldClipmap placed[2];
    Array<uint32> table;
    Array<uint8> pages;
    Array<uint8> coverage;
    Array<uint8> mip;
};

// 이웃 voxel 사이의 보간과 8비트 부호화의 오차 상한(cm)이다.
double Tolerance(const GlobalDistanceFieldLayout& layout, uint32 clipmap) noexcept {
    const double voxel = layout.VoxelSize(clipmap);
    return layout.InfluenceRadius(clipmap) / 255.0 + 3.0 * voxel * voxel / (4.0 * SphereRadius);
}

TEST(GlobalDistanceFieldSampling_SphereMatchesTheAnalyticDistance) {
    SystemAllocator allocator;
    SphereField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 3));
    const GlobalDistanceFieldData field = sphere.Data();
    const Vec3d directions[] = {
        Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, -1.0, 0.0),
        Vec3d(0.57735026918962576, 0.57735026918962576, 0.57735026918962576),
        Vec3d(0.6, 0.0, -0.8)};
    for (const Vec3d& direction : directions) {
        for (uint32 clipmap = 0; clipmap < 2; ++clipmap) {
            const double influence = sphere.layout.InfluenceRadius(clipmap);
            for (double distance = -1.5 * influence; distance < 1.5 * influence;
                 distance += 0.09 * influence) {
                const Vec3d position = direction * (SphereRadius + distance);
                const double expected = math::Clamp(distance, -influence, influence);
                const double value = SampleGlobalDistanceField(field, position, clipmap);
                // page가 없는 안쪽은 비어 있다고 읽힌다.
                if (distance > -influence) {
                    CHECK(math::Abs(value - expected) <= Tolerance(sphere.layout, clipmap));
                }

                if (math::Abs(distance) < 0.5 * influence) {
                    CHECK(Dot(GlobalDistanceFieldNormal(field, position, clipmap), direction) >
                          0.99);
                }
            }
        }
    }
}

// page 표면의 두 쪽에서 읽은 값이 같다(양 끝 voxel을 나눠 갖는다).
TEST(GlobalDistanceFieldSampling_PagesJoinWithoutSeams) {
    SystemAllocator allocator;
    SphereField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 0));
    const GlobalDistanceFieldData field = sphere.Data();
    const double page = sphere.layout.PageSize(0);
    for (uint32 step = 0; step < 40; ++step) {
        const double along = 7.3 * step;
        const Vec3d position(page, along, 290.0 - along * 0.5);
        const double left = SampleGlobalDistanceField(field, position - Vec3d(1.0e-7, 0.0, 0.0), 0);
        const double right =
            SampleGlobalDistanceField(field, position + Vec3d(1.0e-7, 0.0, 0.0), 0);
        CHECK(math::Abs(left - right) < 1.0e-4);
    }
}

// 표를 감싸 놓은 자리와 상관없이 같은 값이다.
TEST(GlobalDistanceFieldSampling_WrappedTablesReadTheSame) {
    SystemAllocator allocator;
    SphereField plain(allocator);
    SphereField wrapped(allocator);
    REQUIRE(plain.Build(Vec3d(), 0));
    REQUIRE(wrapped.Build(Vec3d(), 5));
    const GlobalDistanceFieldData left = plain.Data();
    const GlobalDistanceFieldData right = wrapped.Data();
    for (uint32 step = 0; step < 200; ++step) {
        const Vec3d position(-790.0 + 7.9 * step, 700.0 - 6.1 * step, -300.0 + 3.3 * step);
        CHECK(DistanceToGlobalSurface(left, position) == DistanceToGlobalSurface(right, position));
    }
}

// 가까운 clipmap에 표면이 없으면 다음 것을 보고, 어디에도 없으면 마지막 영향 반경이다.
TEST(GlobalDistanceFieldSampling_ClipmapSelection) {
    SystemAllocator allocator;
    SphereField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 1));
    const GlobalDistanceFieldData field = sphere.Data();
    const double halfVoxel = 0.5 * sphere.layout.VoxelSize(0);
    CHECK(GlobalDistanceFieldClipmapOf(field, Vec3d(0.0, 800.0 - halfVoxel - 0.01, 0.0)) == 0);
    CHECK(GlobalDistanceFieldClipmapOf(field, Vec3d(0.0, 800.0 - halfVoxel + 0.01, 0.0)) == 1);
    CHECK(GlobalDistanceFieldClipmapOf(field, Vec3d(0.0, 0.0, -1700.0)) == 2);
    CHECK(DistanceToGlobalSurface(field, Vec3d(0.0, 0.0, -1700.0)) == 0.0);

    // 첫 clipmap의 영향 반경 밖, 둘째의 안이다.
    const double nearInfluence = sphere.layout.InfluenceRadius(0);
    const double farInfluence = sphere.layout.InfluenceRadius(1);
    const Vec3d between(SphereRadius + 1.5 * nearInfluence, 0.0, 0.0);
    CHECK(SampleGlobalDistanceField(field, between, 0) == nearInfluence);
    CHECK(math::Abs(DistanceToGlobalSurface(field, between) - 1.5 * nearInfluence) <=
          Tolerance(sphere.layout, 1));
    CHECK(DistanceToGlobalSurface(field, Vec3d(1500.0, 0.0, 0.0)) == farInfluence);
}

// bit가 있는 page만 coverage를 읽는다.
TEST(GlobalDistanceFieldSampling_Coverage) {
    SystemAllocator allocator;
    SphereField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 0));
    const double page = sphere.layout.PageSize(0);
    const double voxel = sphere.layout.VoxelSize(0);
    // 표면이 지나는 page의 X 끝과 앞이다.
    const Vec3d corner(page, 0.0, 0.0);
    const Vec3d front = corner + Vec3d(0.1 * voxel, 2.0 * voxel, 2.0 * voxel);
    const Vec3d back = corner + Vec3d(6.9 * voxel, 2.0 * voxel, 2.0 * voxel);
    CHECK(SampleGlobalDistanceFieldCoverage(sphere.Data(), front, 0) == 1.0);
    for (uint32& entry : sphere.table) {
        if (entry != GlobalDistanceFieldNoPage) {
            entry |= GlobalDistanceFieldPageCoverageBit;
        }
    }

    const GlobalDistanceFieldData field = sphere.Data();
    CHECK(SampleGlobalDistanceFieldCoverage(field, front, 0) == 0.0);
    CHECK(SampleGlobalDistanceFieldCoverage(field, back, 0) == 1.0);
    // 가운데 두 texel 사이는 보간한다.
    const Vec3d middle = corner + Vec3d(3.5 * voxel, 2.0 * voxel, 2.0 * voxel);
    CHECK(math::Abs(SampleGlobalDistanceFieldCoverage(field, middle, 0) - 0.5) < 1.0e-6);
    CHECK(SampleGlobalDistanceFieldCoverage(field, Vec3d(750.0, 750.0, 750.0), 0) == 1.0);
    // bit는 거리에 섞이지 않는다.
    CHECK(math::Abs(SampleGlobalDistanceField(field, Vec3d(SphereRadius, 0.0, 0.0), 0)) <=
          Tolerance(sphere.layout, 0));
}

TEST(GlobalDistanceFieldSampling_MipCoversTheWideBand) {
    SystemAllocator allocator;
    SphereField sphere(allocator);
    REQUIRE(sphere.Build(Vec3d(), 2));
    const GlobalDistanceFieldData field = sphere.Data();
    for (uint32 clipmap = 0; clipmap < 2; ++clipmap) {
        const double texel = sphere.layout.VoxelSize(clipmap) * sphere.layout.mipFactor;
        const double width = sphere.layout.InfluenceRadius(clipmap) * sphere.layout.mipFactor;
        for (double x = SphereRadius; x < 0.9 * sphere.layout.Extent(clipmap); x += 37.0) {
            const Vec3d position(x, 20.0, 0.0);
            const double expected = math::Min(SphereField::Distance(position), width);
            CHECK(math::Abs(SampleGlobalDistanceFieldMip(field, position, clipmap) - expected) <=
                  width / 255.0 + 3.0 * texel * texel / (4.0 * SphereRadius));
        }
    }
}

} // namespace global_distance_field_sampling_tests_file
