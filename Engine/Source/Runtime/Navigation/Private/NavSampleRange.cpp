#include "NavSampleRange.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Navigation/NavHeightfield.h>

namespace rocks::navigation {

namespace {

// 범위 바깥으로 더 내는 샘플 수다.
constexpr double SampleRangeMargin = 1.0;
// 상자 꼭짓점 수다.
constexpr uint32 SampleRangeBoxCorners = 8;

// 한 축의 샘플 범위다. 칸이 하나도 없으면 거짓이다.
bool FindAxisSamples(double low, double high, uint32 sampleCount, uint32& first,
                     uint32& last) noexcept {
    const double limit = static_cast<double>(sampleCount - 1);
    const double from = math::Floor(low) - SampleRangeMargin;
    const double to = math::Ceil(high) + SampleRangeMargin;
    if (!(from < limit) || !(to > 0.0)) {
        return false;
    }

    first = static_cast<uint32>(math::Max(from, 0.0));
    last = static_cast<uint32>(math::Min(to, limit));
    return first < last;
}

} // namespace

bool NavSampleRange::Find(const NavHeightfield& field, const Box<double>& worldBox) noexcept {
    const HeightfieldData& samples = *field.samples;
    minX = 0;
    minY = 0;
    maxX = samples.sampleCount - 1;
    maxY = samples.sampleCount - 1;
    Box<double> local = Box<double>::Empty();
    for (uint32 corner = 0; corner < SampleRangeBoxCorners; ++corner) {
        const Vec3d point((corner & 1) != 0 ? worldBox.max.x : worldBox.min.x,
                          (corner & 2) != 0 ? worldBox.max.y : worldBox.min.y,
                          (corner & 4) != 0 ? worldBox.max.z : worldBox.min.z);
        auto component = field.toWorld.TryInverseTransformPoint(point);
        if (!component) {
            return true;
        }

        auto element = field.elementToComponent.TryInverseTransformPoint(component.Value());
        if (!element) {
            return true;
        }

        local = local.ExpandedToInclude(element.Value());
    }

    return FindAxisSamples(local.min.x / samples.sampleScale.x, local.max.x / samples.sampleScale.x,
                           samples.sampleCount, minX, maxX) &&
           FindAxisSamples(local.min.y / samples.sampleScale.y, local.max.y / samples.sampleScale.y,
                           samples.sampleCount, minY, maxY);
}

} // namespace rocks::navigation
