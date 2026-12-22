#include "DepthOfFieldScatterReference.h"

#include "DepthOfFieldGatherReference.h"
#include <Core/Math/MathUtility.h>

namespace sandbox::dof_test {

using post_test::SampleWrapped;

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

// 점의 자리에서 두 픽셀 자리만 다른 묶음의 가운데다(렌즈 효과는 묶음마다 하나다). 화면
// 자리(가운데가 0, 끝이 ±1)로 준다.
void GroupPlace(const ScatterSource& source, const ScatterPoint& point,
                double (&place)[2]) noexcept {
    const double scaling = source.plan->EncodedToGather();
    const IntVec2 size = source.plan->gatherSize;
    const double column = math::FloorToInt32(static_cast<float>(point.x / scaling)) / 2 * 2 + 1.0;
    const double row = math::FloorToInt32(static_cast<float>(point.y / scaling)) / 2 * 2 + 1.0;
    place[0] = column * scaling / size.x * 2.0 - 1.0;
    place[1] = row * scaling / size.y * 2.0 - 1.0;
}

// 빛이 렌즈 통과 가림판을 지나는 정도다. offset은 점에서 픽셀까지의 자리(squeeze를 편 공간)다.
// 길이는 cm이고 렌즈가 원점, 카메라가 보는 쪽이 +z, 오른쪽이 +x, 아래가 +y다.
double LensVisibility(const ScatterSource& source, const ScatterPoint& point,
                      const double (&place)[2], const double (&offset)[2]) noexcept {
    const render::DepthOfFieldCocModel& model = *source.model;
    const double coc = point.foreground ? -point.radius : point.radius;
    const double infinity = double{model.infinityRadius} * source.plan->gatherBasis;
    // 이 흐림이 나오는 깊이다.
    const double depth = model.focusDistance / (1.0 - coc / infinity);
    const double focal = model.focalLength;
    const double imageDistance = 1.0 / (1.0 / focal - 1.0 / double{model.focusDistance});
    const double aperture = focal / model.fstop * 0.5;
    const double sensor[2] = {model.sensorWidth, model.sensorHeight};
    double slope[2] = {};
    double atEnd[2] = {};
    double square = 0.0;
    for (int32 axis = 0; axis < 2; ++axis) {
        slope[axis] = place[axis] * sensor[axis] * 0.5 / imageDistance;
        // 흐림 원 위의 자리는 빛이 지나는 조리개 위의 자리다(전경은 뒤집힌다).
        const double onLens = offset[axis] / coc * aperture;
        const double object = slope[axis] * depth;
        atEnd[axis] = onLens + (object - onLens) * (model.barrelLength / depth);
        square += atEnd[axis] * atEnd[axis];
    }

    double visible = Saturate(double{model.barrelRadius} * model.barrelRadius - square);
    for (const render::PostMatteBoxFlag& flag : source.lens->matteBoxFlags) {
        if (flag.length <= 0.0f) {
            continue;
        }

        const double pitch = flag.pitch * math::Pi<double> / 180.0;
        const double roll = flag.roll * math::Pi<double> / 180.0;
        // 판이 붙은 쪽(roll 0이면 왼쪽)과, 판 끝의 거리와 앞으로 나온 길이다.
        const double side[2] = {-math::Cos(roll), -math::Sin(roll)};
        const double edge = model.barrelRadius + math::Sin(pitch) * flag.length;
        const double forward = math::Cos(pitch) * flag.length;
        double reach = 0.0;
        for (int32 axis = 0; axis < 2; ++axis) {
            reach += (atEnd[axis] + slope[axis] * forward) * side[axis];
        }

        visible *= Saturate(128.0 * math::Cos(pitch) * (edge - reach));
    }

    return visible;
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
    double offsetX = pixel.x + 0.5 - point.x;
    double offsetY = pixel.y + 0.5 - point.y;
    double place[2] = {};
    if (source.plan->scatterLens) {
        GroupPlace(source, point, place);
        const PetzvalMatrix petzval =
            PetzvalReference(source.plan->petzval, place[0], place[1], false);
        const double x = offsetX;
        offsetX = petzval.xx * x + petzval.xy * offsetY;
        offsetY = petzval.xy * x + petzval.yy * offsetY;
    }

    offsetX *= source.bokeh->squeeze;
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

    if (source.plan->vignette.active && source.plan->scatterLens && covered > 0.0) {
        const double offset[2] = {offsetX, offsetY};
        covered *= LensVisibility(source, point, place, offset);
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
