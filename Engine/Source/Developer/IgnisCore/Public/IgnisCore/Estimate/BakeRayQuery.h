#pragma once

#include <IgnisCore/Estimate/BakeRay.h>
#include <IgnisCore/Estimate/BakeRayCandidate.h>
#include <IgnisCore/Estimate/BakeRayHit.h>
#include <IgnisCore/Estimate/BakeRayKind.h>
#include <IgnisCore/Estimate/BakeShadow.h>

namespace rocks::ignis {

// 장면에 광선을 쏘는 계약이다(Docs/Design/Ignis 14.10.8절). 구현은 후보를 찾기만 하고, 거르기와 층
// 모으기는 BakeClosestCollector·BakeShadowCollector·BakeOccluderCollector·BakeVisibleCollector에
// 맡긴다. 그래서 후보를 찾는 순서가 결과를 바꾸지 않는다.
//
// 스레드: 여러 스레드가 함께 부른다.
class BakeRayQuery {
public:
    virtual ~BakeRayQuery() = default;

    // 가장 가까운 막는 표면과 그 앞 반투명 층이다.
    virtual BakeRayHit TraceClosest(const BakeRay& ray) const noexcept = 0;

    // ray.maxDistance까지의 투과율이다.
    virtual BakeShadow TraceShadow(const BakeRay& ray, BakeRayKind kind) const noexcept = 0;

    // DirectShadow 규칙으로 막는 가장 가까운 표면의 거리다. 없으면 BakeNoOccluder(−1)다. 반투명은
    // 막지 않는다.
    virtual float TraceOccluder(const BakeRay& ray) const noexcept = 0;

    // SkyCapture 규칙으로 보이는 다음 표면이다. ray.minDistance부터 보고, after가 있으면 그 후보의
    // 다음(BakeRayCandidateLess)부터 본다. 반투명도 표면으로 답하므로 투과율과 발광 합은 쓰지
    // 않는다(1과 0).
    virtual BakeRayHit TraceVisible(const BakeRay& ray,
                                    const BakeRayCandidate* after) const noexcept = 0;
};

} // namespace rocks::ignis
