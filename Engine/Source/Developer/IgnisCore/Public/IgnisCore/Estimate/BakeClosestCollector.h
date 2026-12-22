#pragma once

#include <IgnisCore/Estimate/BakeLayerList.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>

namespace rocks::ignis {

// 가장 가까운 hit 광선의 후보를 모은다(Docs/Design/Ignis 14.10.8절). 광선마다 하나 만든다.
//
// 예(질의 구현):
//   BakeClosestCollector collector(trace, ray);
//   for (모든 후보) { if (collector.Add(candidate)) { 광선 끝을 candidate.distance로 줄인다; } }
//   return collector.Finish();
class BakeClosestCollector {
public:
    BakeClosestCollector(const BakeTraceScene& trace, const BakeRay& ray) noexcept
        : trace_(&trace), ray_(&ray) {
    }

    // 이 후보가 지금까지 가장 가까운 막는 표면이 되었으면 참이다. 그보다 먼 후보는 더 주지 않아도
    // 된다. 거리가 같은 후보는 주어야 한다.
    ROCKS_IGNISCORE_API bool Add(const BakeRayCandidate& candidate) noexcept;

    ROCKS_IGNISCORE_API BakeRayHit Finish() const noexcept;

private:
    const BakeTraceScene* trace_;
    const BakeRay* ray_;
    BakeRayCandidate closest_;
    bool isHit_ = false;
    BakeLayerList layers_;
};

} // namespace rocks::ignis
