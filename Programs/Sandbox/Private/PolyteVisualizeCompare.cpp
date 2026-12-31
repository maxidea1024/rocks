#include "PolyteVisualizeCompare.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "TexelCodec.h"
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace sandbox {

using namespace rocks;

namespace {

namespace layout = polyte_layout;
using render::PolyteVisualization;

// PolyteVisualize.rsf와 PolyteFallback.rsf의 식이다.
constexpr double VisualizeDimScale = 0.25;
constexpr double VisualizeMinShade = 0.35;
constexpr double VisualizeFallbackTint = 0.65;
constexpr Vec3d VisualizeSoftwareColor{0.05, 0.25, 0.9};
constexpr Vec3d VisualizeHardwareColor{1.0, 0.35, 0.02};
constexpr Vec3d VisualizeSoftwareVoxelColor{0.0, 0.7, 0.75};
constexpr Vec3d VisualizeHardwareVoxelColor{0.95, 0.85, 0.05};
constexpr Vec3d VisualizeMaskColor{0.0, 1.0, 0.0};
constexpr Vec3d VisualizeFixedRasterColor{0.1, 0.0, 0.3};
constexpr Vec3d VisualizeAssemblyColor{0.0, 0.0, 0.2};
constexpr Vec3d VisualizeNoAssemblyColor{0.15, 0.15, 0.15};
// 구분 색의 가장 밝은 성분(선형)이다.
constexpr double VisualizeDistinctPeak = 0.7874;
constexpr double VisualizeHueTolerance = 0.04;
constexpr double VisualizeShadeTolerance = 0.02;
constexpr double VisualizeMaxMeanShadeError = 0.05;
constexpr double VisualizeMinDistinctRatio = 0.8;
// 서로 견주는 색의 수다. 이보다 많으면 비슷한 색이 나올 수 있다.
constexpr usize VisualizeMaxComparedHues = 4;
// 덮은 수는 정수라 색의 수가 적다. 화면의 가장자리는 두 rasterizer가 다르게 채울 수 있다.
constexpr usize VisualizeMaxOverdrawColors = 128;
constexpr double VisualizeMaxOverdrawEdgeRatio = 0.002;
// 삼각형 그림 말고는 이 간격의 줄만 본다.
constexpr int32 VisualizeRowStep = 3;
// 벽과 이만큼 가까운 깊이는 앞뒤를 가리지 않는다.
constexpr double VisualizeWallMargin = 2.0e-5;

double Decode(uint8 value) noexcept {
    return SrgbToLinear(value / 255.0);
}

double PaintedPeakOf(const Vec3d& color) noexcept {
    return math::Max(color.x, math::Max(color.y, color.z));
}

bool SameHue(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= VisualizeHueTolerance &&
           math::Abs(a.y - b.y) <= VisualizeHueTolerance &&
           math::Abs(a.z - b.z) <= VisualizeHueTolerance;
}

double StoredSource(uint32 channel) noexcept {
    const float source[3] = {PolyteVisualizeSource.r, PolyteVisualizeSource.g,
                             PolyteVisualizeSource.b};
    return math::Round(static_cast<double>(source[channel]) * 255.0);
}

// 원래 화면의 색에 scale을 곱하고 offset을 더한 색인가다.
bool IsSource(const uint8* texel, double scale,
              const Vec3d& offset = Vec3d(0.0, 0.0, 0.0)) noexcept {
    const double offsets[3] = {offset.x, offset.y, offset.z};
    bool same = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        same &= math::Abs(texel[channel] - StoredSource(channel) * scale - offsets[channel]) <= 1.0;
    }

    return same;
}

bool IsDimmed(const uint8* texel) noexcept {
    return IsSource(texel, VisualizeDimScale);
}

// 구를 앞에서 본 방향과 이루는 각의 코사인이다. inside는 render 픽셀이다.
double SphereFacing(const PolyteVisualizeImage& image, IntVec2 inside, double depth) noexcept {
    const double distance = PolyteTestNear / depth;
    const double aspect = static_cast<double>(PolyteTestScreen.y) / PolyteTestScreen.x;
    const double right = (inside.x + 0.5) * 2.0 / PolyteTestScreen.x - 1.0;
    const double up = (1.0 - (inside.y + 0.5) * 2.0 / PolyteTestScreen.y) * aspect;
    const Vec3d normal = Vec3d(distance, right * distance, up * distance) - image.sphereCenter;
    return math::Abs(normal.x) / platform::PlatformMath::Sqrt(Dot(normal, normal));
}

// 칠한 픽셀 하나와 그 자리의 visibility다.
struct VisualizePixel {
    const uint8* texel = nullptr;
    IntVec2 inside;
    uint32 code = 0;
    double depth = 0.0;
};

VisualizePixel PixelAt(const PolyteVisualizeImage& image, int32 x, int32 y) noexcept {
    const usize width = static_cast<usize>(PolyteTestScreen.x);
    VisualizePixel pixel;
    pixel.inside = IntVec2(x / PolyteVisualizeScale, y / PolyteVisualizeScale);
    pixel.texel = &image.painted[(static_cast<usize>(y) * width * PolyteVisualizeScale +
                                  static_cast<usize>(x)) *
                                 4];
    const uint64 value = image.visibility[static_cast<usize>(pixel.inside.y) * width +
                                          static_cast<usize>(pixel.inside.x)];
    pixel.code = static_cast<uint32>(value);
    pixel.depth = platform::BitCast<float>(static_cast<uint32>(value >> 32));
    return pixel;
}

// 그린 cluster 하나의 값이다.
struct VisualizeCluster {
    uint32 row = 0;
    uint32 place = 0;
    uint32 group = 0;
    // 붙임 번호 + 1이다.
    uint32 attachment = 0;
    // 붙임의 부품 번호다.
    uint32 part = 0;
    bool assembly = false;
    bool hardware = false;
    bool voxels = false;
    // 같은 섹션이 이어지는 구간의 수다.
    uint32 sectionRanges = 1;
};

// PolyteSectionRangeCount(PolytePage.rsh)와 같은 규칙이다. words는 cluster의 머리다.
uint32 SectionRangesOf(Span<const uint32> words) noexcept {
    const uint32 sections = words[layout::PolyteClusterSectionWord];
    const uint32 lengths = words[layout::PolyteClusterSectionWord + 1];
    const uint32 items =
        (words[layout::PolyteClusterTriangleWord] >> layout::PolyteTriangleCountShift &
         layout::PolyteTriangleCountMask) +
        1;
    const uint32 first = lengths & layout::PolyteInlineLengthMask;
    const uint32 second =
        lengths >> layout::PolyteInlineLengthShift & layout::PolyteInlineLengthMask;
    if ((sections & layout::PolyteSectionTable) != 0) {
        return sections >> layout::PolyteSectionCountShift & layout::PolyteSectionCountMask;
    }

    return first + second < items ? 3u : second != 0 ? 2u : 1u;
}

// 그리기가 틀리면 code가 목록이나 page 밖을 가리킬 수 있다. 그때는 false다.
bool FindCluster(const PolyteVisualizeImage& image, uint32 code,
                 VisualizeCluster& cluster) noexcept {
    if ((code >> layout::PolyteVisibilityTriangleBits) == 0) {
        return false;
    }

    const usize item =
        usize{(code >> layout::PolyteVisibilityTriangleBits) - 1} * layout::PolyteItemWords;
    if (item + layout::PolyteItemWords > image.visible.Size()) {
        return false;
    }

    cluster.row = image.visible[item] & layout::PolyteRowMask;
    cluster.place = image.visible[item + 1];
    cluster.hardware = (image.visible[item + 2] & layout::PolyteItemHardware) != 0;
    cluster.attachment = image.visible[item + 2] >> layout::PolyteItemAttachmentShift &
                         layout::PolyteItemAttachmentMask;
    const usize header =
        usize{cluster.place >> layout::PolytePlaceUnitShift} * layout::PolyteRootPageWords +
        layout::PolytePageHeaderWords +
        usize{cluster.place & layout::PolytePlaceClusterBits} * layout::PolyteClusterWords;
    if (header + layout::PolyteClusterWords > image.pages.Size() ||
        cluster.row >= image.bins.Size() || cluster.row >= image.assemblies.Size()) {
        return false;
    }

    cluster.assembly = image.assemblies[cluster.row];
    if (cluster.attachment != 0) {
        const usize info = (usize{cluster.attachment - 1} * layout::PolyteAttachmentFloat4Count +
                            layout::PolyteAttachmentInfoFloat4) *
                           4;
        if (!cluster.assembly || info + 4 > image.attachments.Size()) {
            return false;
        }

        cluster.part = static_cast<uint32>(platform::BitCast<float>(image.attachments[info + 3]));
    }

    const Span<const uint32> words = image.pages.Slice(header, layout::PolyteClusterWords);
    cluster.group = words[layout::PolyteClusterGroupWord];
    cluster.voxels = (words[layout::PolyteClusterVertexWord] & layout::PolyteVoxels) != 0;
    cluster.sectionRanges = SectionRangesOf(words);
    return true;
}

// 정해진 색을 쓰는 종류의 색이다. 구분 색을 쓰는 종류는 null이다. 시험의 섹션은 모두 고정 raster다.
const Vec3d* FixedColorOf(PolyteVisualization mode, const VisualizeCluster& cluster) noexcept {
    switch (mode) {
    case PolyteVisualization::RasterMode:
        if (cluster.voxels) {
            return cluster.hardware ? &VisualizeHardwareVoxelColor : &VisualizeSoftwareVoxelColor;
        }

        return cluster.hardware ? &VisualizeHardwareColor : &VisualizeSoftwareColor;
    case PolyteVisualization::Mask:
    case PolyteVisualization::Fallback:
        return &VisualizeMaskColor;
    case PolyteVisualization::RasterBins:
        return &VisualizeFixedRasterColor;
    case PolyteVisualization::AssemblyParts:
        if (cluster.attachment != 0) {
            return nullptr;
        }

        return cluster.assembly ? &VisualizeAssemblyColor : &VisualizeNoAssemblyColor;
    default:
        return nullptr;
    }
}

// 같으면 색도 같아야 하는 값이다.
uint64 KeyOf(const PolyteVisualizeImage& image, const VisualizeCluster& cluster,
             uint32 code) noexcept {
    switch (image.mode) {
    case PolyteVisualization::Triangles:
        return code;
    case PolyteVisualization::Clusters:
        return code >> layout::PolyteVisibilityTriangleBits;
    case PolyteVisualization::Groups:
        // 시험의 행은 몇 개뿐이라 겹치지 않는다.
        return uint64{cluster.row} << 48 | uint64{cluster.attachment} << 32 | cluster.group;
    case PolyteVisualization::Instances:
        return cluster.row;
    case PolyteVisualization::Pages:
        return cluster.place >> layout::PolytePlaceUnitShift;
    case PolyteVisualization::ShadingBins:
        return image.bins[cluster.row];
    case PolyteVisualization::AssemblyParts:
        return cluster.part;
    default:
        // MaterialCount다.
        return cluster.sectionRanges;
    }
}

// 종류의 색이 갈리는 경계가 시험 화면에 많은가다.
bool HasManyBorders(PolyteVisualization mode) noexcept {
    return mode == PolyteVisualization::Triangles || mode == PolyteVisualization::Clusters ||
           mode == PolyteVisualization::Groups;
}

// Polyte가 그리지 않은 픽셀이 맞는가다.
bool IsUnpaintedRight(const PolyteVisualizeImage& image, const VisualizePixel& pixel,
                      uint32& tinted) noexcept {
    const uint8 fallback = image.mode == PolyteVisualization::Fallback
                               ? image.fallback[static_cast<usize>(pixel.inside.y) *
                                                    static_cast<usize>(PolyteTestScreen.x) +
                                                static_cast<usize>(pixel.inside.x)]
                               : uint8{0};
    if (fallback == 0) {
        return IsDimmed(pixel.texel);
    }

    const Color& color = image.fallbackColor;
    const bool inside = IsSource(pixel.texel, 1.0 - VisualizeFallbackTint,
                                 Vec3d(color.r, color.g, color.b) * VisualizeFallbackTint);
    tinted += inside ? 1u : 0u;
    return inside || (fallback == PolyteFallbackUnsure && IsDimmed(pixel.texel));
}

struct VisualizeCounts {
    uint32 painted = 0;
    // visibility가 없는 cluster를 가리키는 픽셀 수다.
    uint32 unknown = 0;
    uint32 tinted = 0;
    uint32 wrongRest = 0;
    uint32 wrongColor = 0;
    uint32 wrongShade = 0;
    uint32 borders = 0;
    uint32 distinct = 0;
    uint32 shaded = 0;
    double shadeError = 0.0;
};

// 처음 나온 값의 색을 기억하고, 다시 나온 값은 그 색과 견준다.
class HueTable {
public:
    explicit HueTable(Allocator& allocator) noexcept : colors_(allocator) {
    }

    // same은 이 값의 앞선 색과 같은가다. 할당에 실패하면 false다.
    bool Add(uint64 key, const Vec3d& hue, bool& same) noexcept {
        const usize before = colors_.Count();
        auto first = colors_.FindOrAdd(key, hue);
        if (!first) {
            return false;
        }

        same = SameHue(*first.Value().value, hue);
        if (colors_.Count() != before && before < VisualizeMaxComparedHues) {
            hues_[before] = hue;
        }

        return true;
    }

    usize Size() const noexcept {
        return colors_.Count();
    }

    // 값이 몇 개뿐이면 색이 서로 다른가다.
    bool FewAreDistinct() const noexcept {
        const usize count = colors_.Count() <= VisualizeMaxComparedHues ? colors_.Count() : 0;
        for (usize a = 0; a < count; ++a) {
            for (usize b = a + 1; b < count; ++b) {
                if (SameHue(hues_[a], hues_[b])) {
                    return false;
                }
            }
        }

        return true;
    }

private:
    HashMap<uint64, Vec3d> colors_;
    Vec3d hues_[VisualizeMaxComparedHues];
};

// 그림의 한 줄을 본다. 할당에 실패하면 false다.
bool CompareRow(const PolyteVisualizeImage& image, int32 y, HueTable& hues,
                VisualizeCounts& counts) noexcept {
    bool hasPrevious = false;
    uint64 previousKey = 0;
    Vec3d previousHue;
    for (int32 x = 0; x < PolyteTestScreen.x * PolyteVisualizeScale; ++x) {
        const VisualizePixel pixel = PixelAt(image, x, y);
        if (image.wall > 0.0f && pixel.code != 0 &&
            math::Abs(pixel.depth / image.wall - 1.0) < VisualizeWallMargin) {
            hasPrevious = false;
            continue;
        }

        if (pixel.code == 0 || pixel.depth < image.wall) {
            counts.wrongRest += IsUnpaintedRight(image, pixel, counts.tinted) ? 0u : 1u;
            hasPrevious = false;
            continue;
        }

        VisualizeCluster cluster;
        if (!FindCluster(image, pixel.code, cluster)) {
            ++counts.unknown;
            hasPrevious = false;
            continue;
        }

        ++counts.painted;
        const Vec3d color(Decode(pixel.texel[0]), Decode(pixel.texel[1]), Decode(pixel.texel[2]));
        const double peak = PaintedPeakOf(color);
        const Vec3d hue = peak > 0.0 ? color * (1.0 / peak) : Vec3d(0.0, 0.0, 0.0);
        double base = VisualizeDistinctPeak;
        if (const Vec3d* const fixed = FixedColorOf(image.mode, cluster)) {
            base = PaintedPeakOf(*fixed);
            counts.wrongColor += SameHue(*fixed * (1.0 / base), hue) ? 0u : 1u;
        } else {
            const uint64 key = KeyOf(image, cluster, pixel.code);
            bool same = false;
            if (!hues.Add(key, hue, same)) {
                return false;
            }

            counts.wrongColor += same ? 0u : 1u;
            if (hasPrevious && previousKey != key) {
                ++counts.borders;
                counts.distinct += SameHue(previousHue, hue) ? 0u : 1u;
            }

            hasPrevious = true;
            previousKey = key;
            previousHue = hue;
        }

        const double shade = peak / base;
        counts.wrongShade += shade < VisualizeMinShade - VisualizeShadeTolerance ||
                                     shade > 1.0 + VisualizeShadeTolerance
                                 ? 1u
                                 : 0u;
        if (image.hasSphere && cluster.row == image.sphereRow) {
            const double expected =
                VisualizeMinShade +
                (1.0 - VisualizeMinShade) * SphereFacing(image, pixel.inside, pixel.depth);
            counts.shadeError += math::Abs(shade - expected);
            ++counts.shaded;
        }
    }

    return true;
}

// 덮은 수의 색이다. 가려진 cluster도 세므로 벽은 보지 않는다. 벽 뒤에 그려 visibility가 없는 픽셀도
// 색이 있을 수 있다.
void CompareOverdraw(PolyteTestLog& log, Allocator& allocator,
                     const PolyteVisualizeImage& image) noexcept {
    HashMap<uint32, uint32> colors(allocator);
    uint32 covered = 0;
    uint32 wrong = 0;
    for (int32 y = 0; y < PolyteTestScreen.y * PolyteVisualizeScale; y += VisualizeRowStep) {
        for (int32 x = 0; x < PolyteTestScreen.x * PolyteVisualizeScale; ++x) {
            const VisualizePixel pixel = PixelAt(image, x, y);
            const bool drawn = pixel.code != 0;
            covered += drawn ? 1u : 0u;
            const bool dimmed = IsDimmed(pixel.texel);
            wrong += drawn ? (dimmed ? 1u : 0u) : (dimmed || image.wall > 0.0f ? 0u : 1u);
            const uint32 color =
                uint32{pixel.texel[0]} | uint32{pixel.texel[1]} << 8 | uint32{pixel.texel[2]} << 16;
            if (drawn &&
                !log.Check(colors.FindOrAdd(color, 0u).IsOk(), "the colors fit in memory")) {
                return;
            }
        }
    }

    printf("    %s Polyte overdraw: %u pixels covered, wrong %u, %u colors\n", log.backend, covered,
           wrong, static_cast<uint32>(colors.Count()));
    (void)log.Check(covered > 0 && wrong <= covered * VisualizeMaxOverdrawEdgeRatio,
                    "the pixels Polyte covered have an overdraw color");
    // 물체가 겹친 자리와 cluster가 만나는 자리는 두 번 넘게 덮인다.
    (void)log.Check(colors.Count() > 1 && colors.Count() <= VisualizeMaxOverdrawColors,
                    "the overdraw counts whole triangles and bricks");
}

} // namespace

void ComparePolyteVisualization(PolyteTestLog& log, Allocator& allocator,
                                const PolyteVisualizeImage& image) noexcept {
    if (image.mode == PolyteVisualization::Overdraw) {
        CompareOverdraw(log, allocator, image);
        return;
    }

    HueTable hues(allocator);
    VisualizeCounts counts;
    const int32 step = image.mode == PolyteVisualization::Triangles ? 1 : VisualizeRowStep;
    for (int32 y = 0; y < PolyteTestScreen.y * PolyteVisualizeScale; y += step) {
        if (!log.Check(CompareRow(image, y, hues, counts), "the colors fit in memory")) {
            return;
        }
    }

    if (!log.Check(counts.unknown == 0, "every pixel names a cluster in the lists")) {
        printf("    %s Polyte visualization %u: %u pixels name no cluster\n", log.backend,
               static_cast<uint32>(image.mode), counts.unknown);
        return;
    }

    const double meanShade = counts.shaded > 0 ? counts.shadeError / counts.shaded : 1.0;
    printf("    %s Polyte visualization %u: %u pixels painted, %u tinted, wrong rest %u, wrong "
           "color %u, wrong shade %u, %u colors, %u of %u borders distinct, mean shade error "
           "%.4f\n",
           log.backend, static_cast<uint32>(image.mode), counts.painted, counts.tinted,
           counts.wrongRest, counts.wrongColor, counts.wrongShade, static_cast<uint32>(hues.Size()),
           counts.distinct, counts.borders, meanShade);
    (void)log.Check(counts.painted > 0 && counts.wrongRest == 0,
                    "what Polyte did not draw keeps the dimmed screen or the reason");
    (void)log.Check(counts.wrongColor == 0, "the same thing has one color");
    (void)log.Check(counts.wrongShade == 0, "the shade stays in its range");
    (void)log.Check(!image.hasSphere || meanShade <= VisualizeMaxMeanShadeError,
                    "the shade follows the sphere");
    (void)log.Check(hues.FewAreDistinct(), "a few different things have different colors");
    (void)log.Check(
        !HasManyBorders(image.mode) ||
            (counts.borders > 0 && counts.distinct >= counts.borders * VisualizeMinDistinctRatio),
        "neighbors have different colors");
    (void)log.Check(image.mode != PolyteVisualization::Fallback || image.wall == 0.0f ||
                        counts.tinted > 0,
                    "the reason is painted on the mesh Polyte did not draw");
}

void ComparePolyteOverview(PolyteTestLog& log, Span<const uint8> images,
                           Span<const uint8> overview) noexcept {
    const IntVec2 size(PolyteTestScreen.x * PolyteVisualizeScale,
                       PolyteTestScreen.y * PolyteVisualizeScale);
    constexpr int32 Columns = static_cast<int32>(layout::PolyteOverviewColumns);
    constexpr int32 Rows = static_cast<int32>(layout::PolyteOverviewRows);
    const usize width = static_cast<usize>(size.x);
    const usize imageBytes = width * static_cast<usize>(size.y) * 4;
    uint32 wrong[layout::PolyteOverviewColumns * layout::PolyteOverviewRows] = {};
    uint32 wrongCount = 0;
    for (int32 y = 0; y < size.y; ++y) {
        const int32 row = math::Min(y * Rows / size.y, Rows - 1);
        const int32 fromY = math::Min(y * Rows - row * size.y, size.y - 1);
        for (int32 x = 0; x < size.x; ++x) {
            const int32 column = math::Min(x * Columns / size.x, Columns - 1);
            const int32 fromX = math::Min(x * Columns - column * size.x, size.x - 1);
            const usize tile = static_cast<usize>(row * Columns + column);
            const uint8* const texel =
                &overview[(static_cast<usize>(y) * width + static_cast<usize>(x)) * 4];
            bool same = false;
            if (tile == 0) {
                same = IsSource(texel, 1.0);
            } else {
                const uint8* const from =
                    &images[(tile - 1) * imageBytes +
                            (static_cast<usize>(fromY) * width + static_cast<usize>(fromX)) * 4];
                same = texel[0] == from[0] && texel[1] == from[1] && texel[2] == from[2];
            }

            wrong[tile] += same ? 0u : 1u;
            wrongCount += same ? 0u : 1u;
        }
    }

    printf("    %s Polyte overview: wrong pixels", log.backend);
    for (const uint32 count : wrong) {
        printf(" %u", count);
    }

    printf("\n");
    (void)log.Check(wrongCount == 0, "every overview tile is a smaller copy of its kind");
}

} // namespace sandbox
#endif
