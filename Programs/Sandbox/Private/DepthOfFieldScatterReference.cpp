#include "DepthOfFieldScatterReference.h"

#include "DepthOfFieldGatherReference.h"
#include <Core/Math/MathUtility.h>

namespace sandbox::dof_test {

namespace {

using namespace rocks;

constexpr double MinLuma = 0.4;
constexpr double MinContrast = 0.7;
constexpr double MinFactor = 0.01;
constexpr double DistinctionWidth = 200.0;
constexpr double AmbiguousDistance = 2.0e-3;

double Saturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

double Luma(const double (&color)[4]) noexcept {
    return color[0] + 2.0 * color[1] + color[2];
}

// 입력 픽셀 하나의 몫(같은 묶음을 보기 전)이다.
struct Selected {
    double color[4] = {};
    double coc = 0.0;
    double factor = 0.0;
    bool ambiguous = false;
};

double Contrast(const ScatterSource& source, IntVec2 pixel, const double (&color)[4],
                double exposure) noexcept {
    const double limit = source.settings->scatterNeighborCompareMaxColor;
    const IntVec2 size = source.neighbors->Size();
    double contrast = 0.0;
    for (int32 corner = 0; corner < 4; ++corner) {
        const int32 x = math::Clamp(pixel.x / 2 + (corner % 2) * 2 - 1, 0, size.x - 1);
        const int32 y = math::Clamp(pixel.y / 2 + (corner / 2) * 2 - 1, 0, size.y - 1);
        double largest = 0.0;
        for (uint32 channel = 0; channel < 3; ++channel) {
            const double neighbor = source.neighbors->At(x, y, channel) * exposure;
            largest = math::Max(largest, math::Min(color[channel] * exposure, limit) -
                                             math::Min(neighbor, limit));
        }

        contrast = math::Max(contrast, Saturate(largest / MinContrast - 1.0));
    }

    return contrast;
}

Selected Select(const ScatterSource& source, IntVec2 pixel) noexcept {
    const render::DepthOfFieldPlan& plan = *source.plan;
    const IntVec2 size = plan.preprocessSize;
    const IntVec2 at(math::Min(pixel.x, size.x - 1), math::Min(pixel.y, size.y - 1));
    Selected result;
    for (uint32 channel = 0; channel < 4; ++channel) {
        result.color[channel] = source.color->At(at.x, at.y, channel);
    }

    if (source.coc != nullptr) {
        result.coc = source.coc->At(at.x, at.y, 0);
        result.color[3] = 1.0 - result.color[3];
    } else {
        result.coc = result.color[3];
    }

    const double radius = math::Abs(result.coc);
    const double exposure = source.exposure / source.preExposure;
    const bool enabled = result.coc < 0.0 ? plan.scatterForeground : plan.scatterBackground;
    const double border = math::Min(math::Min(pixel.x + 0.5, pixel.y + 0.5),
                                    math::Min(size.x - pixel.x - 0.5, size.y - pixel.y - 0.5));
    double factor = Saturate(Luma(result.color) * exposure / MinLuma - 1.0);
    factor *= Saturate(radius * plan.EncodedToGather() - source.settings->scatterMinCocRadius);
    factor *= enabled ? Saturate(border - radius) : 0.0;
    result.ambiguous = math::Abs(factor - 0.5) < AmbiguousDistance;
    if (factor > 0.5) {
        const double contrast = Contrast(source, pixel, result.color, exposure);
        result.factor = Saturate(2.0 * factor * contrast - 1.0);
    }

    result.ambiguous |= math::Abs(result.factor - MinFactor) < AmbiguousDistance;
    const double limit = source.settings->gatherDistinctionLimit;
    if (result.factor <= MinFactor && limit != 0.0) {
        const double brightness = radius * Luma(result.color) / source.preExposure;
        const double ramp =
            Saturate((limit + DistinctionWidth - brightness) / (2.0 * DistinctionWidth));
        for (double& channel : result.color) {
            channel *= ramp * ramp * (3.0 - 2.0 * ramp);
        }
    }

    return result;
}

} // namespace

ScatterPixel ScatterSelectReference(const ScatterSource& source, IntVec2 pixel) noexcept {
    const Selected own = Select(source, pixel);
    ScatterPixel result;
    result.coc = own.coc;
    bool scattered = false;
    const IntVec2 origin(pixel.x / 2 * 2, pixel.y / 2 * 2);
    for (int32 index = 0; index < 4; ++index) {
        const Selected other = Select(source, IntVec2(origin.x + index % 2, origin.y + index / 2));
        result.ambiguous |= other.ambiguous;
        scattered |= (other.coc < 0.0) == (own.coc < 0.0) && other.factor > MinFactor;
    }

    result.factor = scattered ? own.factor : 0.0;
    for (uint32 channel = 0; channel < 4; ++channel) {
        result.color[channel] = own.color[channel] * (channel < 3 ? 1.0 - result.factor : 1.0);
    }

    return result;
}

bool ScatterPoints(const ScatterSource& source, Array<ScatterPoint>& out) noexcept {
    const render::DepthOfFieldPlan& plan = *source.plan;
    const double scaling = plan.EncodedToGather();
    for (int32 y = 0; y < plan.preprocessSize.y; ++y) {
        for (int32 x = 0; x < plan.preprocessSize.x; ++x) {
            const ScatterPixel pixel = ScatterSelectReference(source, IntVec2(x, y));
            if (pixel.factor <= 0.0) {
                continue;
            }

            const Selected own = Select(source, IntVec2(x, y));
            ScatterPoint point;
            point.x = (x + 0.5) * scaling;
            point.y = (y + 0.5) * scaling;
            point.radius = math::Abs(own.coc) * scaling;
            point.foreground = own.coc < 0.0;
            // 빛은 CoC 원의 넓이에 고르게 퍼진다.
            const double intensity =
                math::Min(source.bokeh->squeeze / (math::Pi<double> * own.coc * own.coc), 1.0);
            for (uint32 channel = 0; channel < 3; ++channel) {
                point.light[channel] = own.color[channel] * pixel.factor * intensity;
            }

            if (!out.TryPushBack(point)) {
                return false;
            }
        }
    }

    return true;
}

double ScatterCoverage(const ScatterSource& source, const ScatterPoint& point, IntVec2 pixel,
                       const Image* edgeFactor, const Image* occlusion) noexcept {
    const double offsetX = (pixel.x + 0.5 - point.x) * source.bokeh->squeeze;
    const double offsetY = pixel.y + 0.5 - point.y;
    const double square = offsetX * offsetX + offsetY * offsetY;
    double covered = 0.0;
    if (edgeFactor != nullptr) {
        const double reach = math::Sqrt(square);
        // 전경은 조리개가 뒤집혀 맺힌다.
        const double scale = (point.foreground ? -1.0 : 1.0) *
                             (0.5 - 1.0 / render::DepthOfFieldBokehLutSize) /
                             math::Max(reach, 1.0e-4);
        const double edge = SampleWrapped(*edgeFactor, offsetX * scale, offsetY * scale);
        covered = Saturate(point.radius * edge - reach + 0.5);
    } else {
        covered = Saturate(0.5 * point.radius + 0.5 - square * 0.5 / point.radius);
    }

    if (occlusion != nullptr && covered > 0.0) {
        const double mean = occlusion->At(pixel.x, pixel.y, 0);
        const double variance = occlusion->At(pixel.x, pixel.y, 1);
        const double behind =
            math::Max(point.radius / source.plan->EncodedToGather() * 0.95 - mean, 0.0);
        covered *= variance / (variance + behind * behind);
    }

    return covered;
}

double ScatterShapeCoverage(const ScatterSource& source, const ScatterPoint& point, IntVec2 pixel,
                            bool turned) noexcept {
    const double offsetX = (pixel.x + 0.5 - point.x) * source.bokeh->squeeze;
    const double offsetY = pixel.y + 0.5 - point.y;
    const double reach = math::Sqrt(offsetX * offsetX + offsetY * offsetY);
    const double sign = turned ? -1.0 : 1.0;
    const double edge =
        BokehEdgeDistance(*source.bokeh, math::Atan2(sign * offsetY, sign * offsetX));
    return Saturate(point.radius * edge - reach + 0.5);
}

} // namespace sandbox::dof_test
