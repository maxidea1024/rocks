#include "PolyteVisualizeCompare.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "TexelCodec.h"
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace sandbox {

using namespace rocks;

namespace {

namespace layout = polyte_layout;
using render::PolyteVisualization;

// PolyteVisualize.rsf의 식이다.
constexpr double VisualizeDimScale = 0.25;
constexpr double VisualizeMinShade = 0.35;
// 구분 색과 두 방식 색의 가장 밝은 성분(선형)이다.
constexpr double VisualizeDistinctPeak = 0.7874;
constexpr double VisualizeSoftwarePeak = 0.9;
constexpr double VisualizeHardwarePeak = 1.0;
constexpr double VisualizeHueTolerance = 0.03;
constexpr double VisualizeShadeTolerance = 0.02;
constexpr double VisualizeMaxMeanShadeError = 0.05;
constexpr double VisualizeMinDistinctRatio = 0.8;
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

bool IsDimmed(const uint8* texel) noexcept {
    const float source[3] = {PolyteVisualizeSource.r, PolyteVisualizeSource.g,
                             PolyteVisualizeSource.b};
    bool same = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double stored = math::Round(static_cast<double>(source[channel]) * 255.0);
        same &= math::Abs(texel[channel] - stored * VisualizeDimScale) <= 1.0;
    }

    return same;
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

} // namespace

void ComparePolyteVisualization(PolyteTestLog& log, Allocator& allocator,
                                const PolyteVisualizeImage& image) noexcept {
    HashMap<uint32, Vec3d> colors(allocator);
    const IntVec2 size(PolyteTestScreen.x * PolyteVisualizeScale,
                       PolyteTestScreen.y * PolyteVisualizeScale);
    uint32 painted = 0;
    uint32 wrongDim = 0;
    uint32 wrongColor = 0;
    uint32 wrongShade = 0;
    uint32 borders = 0;
    uint32 distinct = 0;
    uint32 shaded = 0;
    double shadeError = 0.0;
    for (int32 y = 0; y < size.y; ++y) {
        uint32 previousKey = 0;
        Vec3d previousHue;
        for (int32 x = 0; x < size.x; ++x) {
            const IntVec2 inside(x / PolyteVisualizeScale, y / PolyteVisualizeScale);
            const uint64 value = image.visibility[static_cast<usize>(inside.y) *
                                                      static_cast<usize>(PolyteTestScreen.x) +
                                                  static_cast<usize>(inside.x)];
            const uint8* const texel =
                &image.painted[(static_cast<usize>(y) * static_cast<usize>(size.x) +
                                static_cast<usize>(x)) *
                               4];
            const uint32 code = static_cast<uint32>(value);
            const double depth = platform::BitCast<float>(static_cast<uint32>(value >> 32));
            if (image.wall > 0.0f && code != 0 &&
                math::Abs(depth / image.wall - 1.0) < VisualizeWallMargin) {
                previousKey = 0;
                continue;
            }

            if (code == 0 || depth < image.wall) {
                wrongDim += IsDimmed(texel) ? 0u : 1u;
                previousKey = 0;
                continue;
            }

            ++painted;
            const Vec3d color(Decode(texel[0]), Decode(texel[1]), Decode(texel[2]));
            const double peak = PaintedPeakOf(color);
            const Vec3d hue = peak > 0.0 ? color * (1.0 / peak) : Vec3d(0.0, 0.0, 0.0);
            const usize item =
                usize{(code >> layout::PolyteVisibilityTriangleBits) - 1} * layout::PolyteItemWords;
            const bool hardware = (image.visible[item + 2] & layout::PolyteItemHardware) != 0;
            double base = VisualizeDistinctPeak;
            if (image.mode == PolyteVisualization::RasterMode) {
                base = hardware ? VisualizeHardwarePeak : VisualizeSoftwarePeak;
                wrongColor += (hardware ? color.x : color.z) != peak ? 1u : 0u;
            } else {
                const uint32 key = image.mode == PolyteVisualization::Triangles
                                       ? code
                                       : code >> layout::PolyteVisibilityTriangleBits;
                auto first = colors.FindOrAdd(key, hue);
                if (!log.Check(first.IsOk(), "the colors fit in memory")) {
                    return;
                }

                wrongColor += SameHue(*first.Value().value, hue) ? 0u : 1u;

                if (previousKey != 0 && previousKey != key) {
                    ++borders;
                    distinct += SameHue(previousHue, hue) ? 0u : 1u;
                }

                previousKey = key;
                previousHue = hue;
            }

            const double shade = peak / base;
            wrongShade += shade < VisualizeMinShade - VisualizeShadeTolerance ||
                                  shade > 1.0 + VisualizeShadeTolerance
                              ? 1u
                              : 0u;
            if ((image.visible[item] & layout::PolyteRowMask) == image.sphereRow) {
                const double expected = VisualizeMinShade + (1.0 - VisualizeMinShade) *
                                                                SphereFacing(image, inside, depth);
                shadeError += math::Abs(shade - expected);
                ++shaded;
            }
        }
    }

    const double meanShade = shaded > 0 ? shadeError / shaded : 1.0;
    printf("    %s Polyte visualization %u: %u pixels painted, wrong dim %u, wrong color %u, wrong "
           "shade %u, %u of %u borders distinct, mean shade error %.4f\n",
           log.backend, static_cast<uint32>(image.mode), painted, wrongDim, wrongColor, wrongShade,
           distinct, borders, meanShade);
    (void)log.Check(painted > 0 && wrongDim == 0,
                    "what Polyte did not draw keeps the dimmed screen");
    (void)log.Check(wrongColor == 0, "a cluster or a triangle has one color");
    (void)log.Check(wrongShade == 0, "the shade stays in its range");
    (void)log.Check(meanShade <= VisualizeMaxMeanShadeError, "the shade follows the sphere");
    (void)log.Check(image.mode == PolyteVisualization::RasterMode ||
                        (borders > 0 && distinct >= borders * VisualizeMinDistinctRatio),
                    "neighbors have different colors");
}

} // namespace sandbox
#endif
