#include "ResidencyMath.h"

#include <Platform/Memory.h>

namespace rocks::streaming::detail {

namespace {

// double의 지수부와 가수부다.
constexpr uint32 DoubleMantissaBits = 52;
constexpr uint64 DoubleMantissaMask = (1ull << DoubleMantissaBits) - 1;
constexpr uint64 DoubleExponentMask = 0x7ff;
constexpr uint32 DoubleExponentBias = 1023;

// bounds까지의 거리의 제곱이 이 값보다 작으면 이 값으로 본다(1 cm). 물체 안에 들어가도 크기가
// 무한히 커지지 않는다. 고정 거리(직교 view)에는 쓰지 않는다.
constexpr double MinimumDistanceSquared = 1.0;

double DistanceSquaredToBox(const Vector3<double>& point, const Box<double>& box) noexcept {
    const double x = math::Max(math::Max(box.min.x - point.x, point.x - box.max.x), 0.0);
    const double y = math::Max(math::Max(box.min.y - point.y, point.y - box.max.y), 0.0);
    const double z = math::Max(math::Max(box.min.z - point.z, point.z - box.max.z), 0.0);
    return x * x + y * y + z * z;
}

// box를 margin만큼 키운 것이 평면들의 안쪽에 걸치는지다. 평면은 origin에서 본 상대 좌표다. 모서리
// 밖에서는 걸친다고 할 수 있다(렌더러의 판정과 같다).
bool Overlaps(Span<const Plane<double>> planes, const Vector3<double>& origin,
              const Box<double>& box, double margin) noexcept {
    const Vector3<double> center = (box.min + box.max) * 0.5 - origin;
    const Vector3<double> extent =
        (box.max - box.min) * 0.5 + Vector3<double>(margin, margin, margin);
    for (const Plane<double>& plane : planes) {
        const double reach = math::Abs(plane.normal.x) * extent.x +
                             math::Abs(plane.normal.y) * extent.y +
                             math::Abs(plane.normal.z) * extent.z;
        if (plane.SignedDistance(center) + reach < 0.0) {
            return false;
        }
    }

    return true;
}

double SizeSeenFrom(const PlannedViewpoint& viewpoint, const TextureUseDesc& desc) noexcept {
    const double distance =
        viewpoint.fixedDistance > 0.0
            ? viewpoint.fixedDistance
            : math::Sqrt(math::Max(DistanceSquaredToBox(viewpoint.position, desc.bounds),
                                   MinimumDistanceSquared));
    return desc.texelFactor * viewpoint.screenSize / distance;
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

void MeasureUse(const TextureUseDesc& desc, Span<const PlannedViewpoint> viewpoints,
                uint32 elapsedFrames, uint32 visibleFrames, UseDemand& demand) noexcept {
    demand.expiring = false;
    demand.loadsFully = desc.kind == StreamingUseKind::Distance && desc.loadFully;
    if (desc.kind == StreamingUseKind::FixedSize) {
        demand.hiddenSize = desc.texelFactor;
        demand.visibleSize = desc.texelFactor;
        demand.unseenFrames = 0;
        demand.measured = true;
        return;
    }

    bool measured = false;
    bool seen = false;
    double hiddenSize = 0.0;
    double visibleSize = 0.0;
    for (const PlannedViewpoint& viewpoint : viewpoints) {
        if (viewpoint.world != desc.world) {
            continue;
        }

        measured = true;
        seen =
            seen || Overlaps(viewpoint.planes, viewpoint.position, desc.bounds, desc.boundsMargin);
        if (desc.kind == StreamingUseKind::Distance) {
            const double size = SizeSeenFrom(viewpoint, desc);
            hiddenSize = math::Max(hiddenSize, size);
            visibleSize = math::Max(visibleSize, size * viewpoint.visibleBoost);
        }
    }

    // 그 World를 보는 view가 없으면 앞에서 본 것이 남는다.
    if (!measured) {
        return;
    }

    demand.measured = true;
    demand.hiddenSize = hiddenSize;
    demand.visibleSize = visibleSize;
    if (seen) {
        demand.unseenFrames = 0;
        return;
    }

    if (demand.unseenFrames != NeverSeenFrames) {
        const uint32 room = NeverSeenFrames - 1 - demand.unseenFrames;
        demand.unseenFrames += math::Min(elapsedFrames, room);
    }

    demand.expiring = demand.unseenFrames <= visibleFrames;
}

} // namespace rocks::streaming::detail
