#include "ResidencyMath.h"

#include <Platform/Memory.h>

namespace rocks::streaming::detail {

namespace {

// double의 지수부와 가수부다.
constexpr uint32 DoubleMantissaBits = 52;
constexpr uint64 DoubleMantissaMask = (1ull << DoubleMantissaBits) - 1;
constexpr uint64 DoubleExponentMask = 0x7ff;
constexpr uint32 DoubleExponentBias = 1023;

// 거리의 제곱이 이 값보다 작으면 이 값으로 본다(1 cm). 물체 안에 들어가도 크기가 무한히 커지지
// 않는다.
constexpr double MinimumDistanceSquared = 1.0;

double DistanceSquaredToBox(const Vector3<double>& point, const Box<double>& box) noexcept {
    const double x = math::Max(math::Max(box.min.x - point.x, point.x - box.max.x), 0.0);
    const double y = math::Max(math::Max(box.min.y - point.y, point.y - box.max.y), 0.0);
    const double z = math::Max(math::Max(box.min.z - point.z, point.z - box.max.z), 0.0);
    return x * x + y * y + z * z;
}

} // namespace

uint32 MipsForSize(double size, uint32 minimum, uint32 maximum) noexcept {
    if (!(size > 1.0)) {
        return math::Clamp(1u, minimum, maximum);
    }

    const uint64 bits = platform::BitCast<uint64>(size);
    const uint32 biased = static_cast<uint32>((bits >> DoubleMantissaBits) & DoubleExponentMask);
    const uint32 roundUp = (bits & DoubleMantissaMask) != 0 ? 1 : 0;
    return math::Clamp(1 + (biased - DoubleExponentBias) + roundUp, minimum, maximum);
}

void MeasureUse(const TextureUseDesc& desc, Span<const PlannedViewpoint> viewpoints, bool visible,
                UseDemand& demand) noexcept {
    demand.hiddenSize = 0.0;
    demand.visibleSize = 0.0;

    if (desc.kind == StreamingUseKind::FixedSize) {
        demand.hiddenSize = desc.texelFactor;
        demand.visibleSize = desc.texelFactor;
        return;
    }

    if (viewpoints.Size() == 0) {
        return;
    }

    if (desc.kind == StreamingUseKind::FullMips) {
        demand.hiddenSize = FullMipsSize;
        demand.visibleSize = visible ? FullMipsSize : 0.0;
        return;
    }

    for (const PlannedViewpoint& viewpoint : viewpoints) {
        const double distanceSquared = viewpoint.fixedDistance > 0.0
                                           ? viewpoint.fixedDistance * viewpoint.fixedDistance
                                           : DistanceSquaredToBox(viewpoint.position, desc.bounds);
        const double distance = math::Sqrt(math::Max(distanceSquared, MinimumDistanceSquared));
        const double size = desc.texelFactor * viewpoint.screenSize / distance;
        demand.hiddenSize = math::Max(demand.hiddenSize, size);
        if (visible) {
            demand.visibleSize = math::Max(demand.visibleSize, size * viewpoint.visibleBoost);
        }
    }

    if (desc.loadFully) {
        demand.hiddenSize = FullMipsSize;
    }
}

} // namespace rocks::streaming::detail
