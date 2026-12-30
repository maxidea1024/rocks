#include <Renderer/GlobalDistanceFieldSampling.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/GlobalDistanceFieldLayout.h>

namespace rocks::render {

namespace {

// texel 중심이 정수 + 0.5인 좌표에서 bilinear clamp로 읽은 값(0–1)이다.
double SampleGlobalFieldTexels(Span<const uint8> texels, const uint32 (&size)[3],
                               const Vec3d& position) noexcept {
    const double coordinates[3] = {position.x - 0.5, position.y - 0.5, position.z - 0.5};
    uint32 low[3] = {};
    uint32 high[3] = {};
    double fraction[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double last = static_cast<double>(size[axis] - 1);
        const double clamped = math::Clamp(coordinates[axis], 0.0, last);
        low[axis] = static_cast<uint32>(clamped);
        high[axis] = math::Min(low[axis] + 1, size[axis] - 1);
        fraction[axis] = clamped - static_cast<double>(low[axis]);
    }

    double value = 0.0;
    for (uint32 corner = 0; corner < 8; ++corner) {
        const bool upper[3] = {(corner & 1u) != 0, (corner & 2u) != 0, (corner & 4u) != 0};
        uint64 cell[3] = {};
        double weight = 1.0;
        for (uint32 axis = 0; axis < 3; ++axis) {
            cell[axis] = upper[axis] ? high[axis] : low[axis];
            weight *= upper[axis] ? fraction[axis] : 1.0 - fraction[axis];
        }

        const uint64 index = (cell[2] * size[1] + cell[1]) * size[0] + cell[0];
        value += weight * static_cast<double>(texels[static_cast<usize>(index)]) / 255.0;
    }

    return value;
}

// 위치가 놓인 page다(셰이더 GlobalDistanceFieldPage).
struct GlobalFieldPagePlace {
    uint32 entry = GlobalDistanceFieldNoPage;
    // atlas의 자리(page 단위)와, page 안의 위치(겹치지 않는 voxel 단위)다.
    Vec3d atlasPage;
    Vec3d voxel;
};

GlobalFieldPagePlace LocateGlobalFieldPage(const GlobalDistanceFieldData& field,
                                           const Vec3d& position, uint32 clipmap) noexcept {
    const GlobalDistanceFieldLayout& layout = field.layout;
    const GlobalDistanceFieldClipmap& placed = field.clipmaps[clipmap];
    const double pages = static_cast<double>(layout.pagesPerAxis);
    const Vec3d scaled = (position - placed.center + Vec3d::Splat(layout.Extent(clipmap))) /
                         Vec3d::Splat(layout.PageSize(clipmap));
    const double axes[3] = {math::Clamp(scaled.x, 0.0, pages), math::Clamp(scaled.y, 0.0, pages),
                            math::Clamp(scaled.z, 0.0, pages)};
    uint32 page[3] = {};
    double local[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        page[axis] = math::Min(static_cast<uint32>(axes[axis]), layout.pagesPerAxis - 1);
        local[axis] = (axes[axis] - page[axis]) * GlobalDistanceFieldUniquePageSize;
    }

    GlobalFieldPagePlace out;
    out.entry = field.pageTable[usize{clipmap} * layout.PagesPerClipmap() +
                                GlobalDistanceFieldPageSlot(layout, placed, page)];
    const uint32 number = out.entry & GlobalDistanceFieldPageIndexMask;
    constexpr uint32 Side = GlobalDistanceFieldAtlasPagesPerAxis;
    out.atlasPage = Vec3d(number % Side, number / Side % Side, number / (Side * Side));
    out.voxel = Vec3d(local[0], local[1], local[2]);
    return out;
}

// page의 부호화한 거리다. page가 없으면 1이다.
double SampleGlobalFieldPage(const GlobalDistanceFieldData& field,
                             const GlobalFieldPagePlace& page) noexcept {
    if (page.entry == GlobalDistanceFieldNoPage) {
        return 1.0;
    }

    constexpr uint32 Side = GlobalDistanceFieldAtlasPagesPerAxis * GlobalDistanceFieldPageSize;
    const uint32 size[3] = {Side, Side, field.layout.atlasSlices * GlobalDistanceFieldPageSize};
    return SampleGlobalFieldTexels(field.pageAtlas, size,
                                   page.atlasPage * GlobalDistanceFieldPageSize + page.voxel +
                                       Vec3d::Splat(0.5));
}

} // namespace

uint32 GlobalDistanceFieldPageSlot(const GlobalDistanceFieldLayout& layout,
                                   const GlobalDistanceFieldClipmap& placed,
                                   const uint32 (&page)[3]) noexcept {
    const uint32 pages = layout.pagesPerAxis;
    const uint32 x = (page[0] + placed.scroll[0]) % pages;
    const uint32 y = (page[1] + placed.scroll[1]) % pages;
    const uint32 z = (page[2] + placed.scroll[2]) % pages;
    return (z * pages + y) * pages + x;
}

uint32 GlobalDistanceFieldClipmapOf(const GlobalDistanceFieldData& field,
                                    const Vec3d& position) noexcept {
    for (uint32 clipmap = 0; clipmap < field.layout.clipmapCount; ++clipmap) {
        const Vec3d offset = position - field.clipmaps[clipmap].center;
        const double limit = field.layout.Extent(clipmap) - 0.5 * field.layout.VoxelSize(clipmap);
        if (math::Max(math::Abs(offset.x), math::Max(math::Abs(offset.y), math::Abs(offset.z))) <
            limit) {
            return clipmap;
        }
    }

    return field.layout.clipmapCount;
}

bool HasGlobalDistanceFieldPage(const GlobalDistanceFieldData& field, const Vec3d& position,
                                uint32 clipmap) noexcept {
    return LocateGlobalFieldPage(field, position, clipmap).entry != GlobalDistanceFieldNoPage;
}

double SampleGlobalDistanceField(const GlobalDistanceFieldData& field, const Vec3d& position,
                                 uint32 clipmap) noexcept {
    const double encoded =
        SampleGlobalFieldPage(field, LocateGlobalFieldPage(field, position, clipmap));
    return (encoded * 2.0 - 1.0) * field.layout.InfluenceRadius(clipmap);
}

double SampleGlobalDistanceFieldCoverage(const GlobalDistanceFieldData& field,
                                         const Vec3d& position, uint32 clipmap) noexcept {
    const GlobalFieldPagePlace page = LocateGlobalFieldPage(field, position, clipmap);
    if (page.entry == GlobalDistanceFieldNoPage ||
        (page.entry & GlobalDistanceFieldPageCoverageBit) == 0) {
        return 1.0;
    }

    constexpr uint32 Side =
        GlobalDistanceFieldAtlasPagesPerAxis * GlobalDistanceFieldCoveragePageSize;
    constexpr double Unit = static_cast<double>(GlobalDistanceFieldCoveragePageSize - 1) /
                            static_cast<double>(GlobalDistanceFieldUniquePageSize);
    const uint32 size[3] = {Side, Side,
                            field.layout.atlasSlices * GlobalDistanceFieldCoveragePageSize};
    return SampleGlobalFieldTexels(field.coverageAtlas, size,
                                   page.atlasPage * GlobalDistanceFieldCoveragePageSize +
                                       page.voxel * Unit + Vec3d::Splat(0.5));
}

double SampleGlobalDistanceFieldMip(const GlobalDistanceFieldData& field, const Vec3d& position,
                                    uint32 clipmap) noexcept {
    const GlobalDistanceFieldLayout& layout = field.layout;
    const double resolution = static_cast<double>(layout.mipResolution);
    const Vec3d scaled =
        (position - field.clipmaps[clipmap].center + Vec3d::Splat(layout.Extent(clipmap))) *
        (resolution / (2.0 * layout.Extent(clipmap)));
    const Vec3d texel(
        math::Clamp(scaled.x, 0.5, resolution - 0.5), math::Clamp(scaled.y, 0.5, resolution - 0.5),
        math::Clamp(scaled.z, 0.5, resolution - 0.5) + static_cast<double>(clipmap) * resolution);
    const uint32 size[3] = {layout.mipResolution, layout.mipResolution,
                            layout.mipResolution * layout.clipmapCount};
    const double encoded = SampleGlobalFieldTexels(field.mip, size, texel);
    return (encoded * 2.0 - 1.0) * layout.InfluenceRadius(clipmap) * layout.mipFactor;
}

double DistanceToGlobalSurface(const GlobalDistanceFieldData& field,
                               const Vec3d& position) noexcept {
    const uint32 count = field.layout.clipmapCount;
    double value = 0.0;
    for (uint32 clipmap = GlobalDistanceFieldClipmapOf(field, position); clipmap < count;
         ++clipmap) {
        const double encoded =
            SampleGlobalFieldPage(field, LocateGlobalFieldPage(field, position, clipmap));
        value = (encoded * 2.0 - 1.0) * field.layout.InfluenceRadius(clipmap);
        if (encoded < 1.0) {
            break;
        }
    }

    return value;
}

Vec3d GlobalDistanceFieldNormal(const GlobalDistanceFieldData& field, const Vec3d& position,
                                uint32 clipmap) noexcept {
    const double offset = 0.5 * field.layout.VoxelSize(clipmap);
    const auto difference = [&](const Vec3d& axis) noexcept {
        return SampleGlobalDistanceField(field, position + axis, clipmap) -
               SampleGlobalDistanceField(field, position - axis, clipmap);
    };
    const Vec3d gradient(difference(Vec3d(offset, 0.0, 0.0)), difference(Vec3d(0.0, offset, 0.0)),
                         difference(Vec3d(0.0, 0.0, offset)));
    const double length = gradient.Length();
    return length > 0.0 ? gradient * (1.0 / length) : Vec3d(0.0, 0.0, 1.0);
}

} // namespace rocks::render
