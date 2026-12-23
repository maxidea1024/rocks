#pragma once

#include <IgnisCore/Estimate/BakeTraceScene.h>

namespace rocks::ignis {

// 막는 표면이 없을 때의 거리다.
inline constexpr float BakeNoOccluder = -1.0f;

// 정적 그림자 광선의 후보를 모은다(Docs/Design/Ignis 14.11.5절). 광선마다 하나 만든다.
// DirectShadow 규칙으로 막는 표면만 세고 반투명 층은 지나간다. 그래서 그림자의 투과율이 0인 것과
// 막힌 것이 섞이지 않는다.
class BakeOccluderCollector {
public:
    BakeOccluderCollector(const BakeTraceScene& trace, const BakeRay& ray) noexcept
        : trace_(&trace), ray_(&ray) {
    }

    // 이 후보가 지금까지 가장 가까운 막는 표면이 되었으면 참이다. 그보다 먼 후보는 더 주지 않아도
    // 된다.
    ROCKS_IGNISCORE_API bool Add(const BakeRayCandidate& candidate) noexcept;

    // 가장 가까운 막는 표면의 거리이거나 BakeNoOccluder다.
    float Finish() const noexcept {
        return distance_;
    }

private:
    const BakeTraceScene* trace_;
    const BakeRay* ray_;
    float distance_ = BakeNoOccluder;
};

} // namespace rocks::ignis
