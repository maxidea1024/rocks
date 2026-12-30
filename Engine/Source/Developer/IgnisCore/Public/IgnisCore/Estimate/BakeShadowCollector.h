#pragma once

#include <IgnisCore/Estimate/BakeLayerList.h>
#include <IgnisCore/Estimate/BakeShadow.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>

namespace rocks::ignis {

// 그림자 광선의 후보를 모은다(Docs/Design/Ignis 14.10.8절). 광선마다 하나 만든다.
class BakeShadowCollector {
public:
    BakeShadowCollector(const BakeTraceScene& trace, const BakeRay& ray, BakeRayKind kind) noexcept
        : trace_(&trace), ray_(&ray), kind_(kind) {
    }

    // 막혔으면 참이다. 더 볼 필요가 없다.
    ROCKS_IGNISCORE_API bool Add(const BakeRayCandidate& candidate) noexcept;

    ROCKS_IGNISCORE_API BakeShadow Finish() const noexcept;

private:
    const BakeTraceScene* trace_;
    const BakeRay* ray_;
    BakeRayKind kind_;
    bool isBlocked_ = false;
    BakeLayerList layers_;
};

} // namespace rocks::ignis
