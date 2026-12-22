#pragma once

#include <IgnisCore/Estimate/BakeRayCandidate.h>
#include <IgnisCore/Estimate/BakeRayHit.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>

namespace rocks::ignis {

// 하늘 광선의 후보에서 다음에 보이는 표면 하나를 고른다(Docs/Design/Ignis 14.12.5절). 반투명도
// 표면으로 답하므로 층을 하나씩 따라간다. after가 있으면 그 후보의 다음부터 본다. 거리가 같으면
// 반투명이 불투명보다 앞이고(벽에 붙은 유리가 사라지지 않는다), 나머지는 BakeRayCandidateLess
// 순서다.
//
// 수명: 인자가 모두 더 오래 살아야 한다.
class BakeVisibleCollector {
public:
    ROCKS_IGNISCORE_API BakeVisibleCollector(const BakeTraceScene& trace, const BakeRay& ray,
                                             const BakeRayCandidate* after) noexcept;

    // 이 후보가 지금까지 가장 가까운 표면이 되었으면 참이다. 그보다 먼 후보는 더 주지 않아도 된다.
    // 거리가 같은 후보는 주어야 한다.
    ROCKS_IGNISCORE_API bool Add(const BakeRayCandidate& candidate) noexcept;

    ROCKS_IGNISCORE_API BakeRayHit Finish() const noexcept;

private:
    static bool IsNearer(const BakeRayCandidate& a, bool isLayerA, const BakeRayCandidate& b,
                         bool isLayerB) noexcept;

    const BakeTraceScene* trace_;
    const BakeRay* ray_;
    const BakeRayCandidate* after_;
    BakeRayCandidate closest_;
    bool isAfterLayer_;
    bool isClosestLayer_ = false;
    bool isHit_ = false;
};

} // namespace rocks::ignis
