#pragma once

#include <Base/Types.h>
#include <IgnisCore/Estimate/BakeRayCandidate.h>

namespace rocks::ignis {

class BakeTraceScene;

// 광선 하나가 지나갈 수 있는 반투명 층 수다(Docs/Design/Ignis 14.10.8절).
inline constexpr uint32 BakeMaxLayers = 8;

// 가까운 반투명 층 BakeMaxLayers개를 순서대로 모은다. 넣는 순서를 바꿔도 내용이 같다. 같은 자리를
// 지난 후보(BakeTraceScene::IsSameCrossing)는 한 번만 센다.
class BakeLayerList {
public:
    ROCKS_IGNISCORE_API void Add(const BakeRayCandidate& candidate,
                                 const BakeTraceScene& trace) noexcept;

    uint32 Count() const noexcept {
        return count_;
    }

    // 가까운 것부터의 층이다.
    const BakeRayCandidate& operator[](uint32 index) const noexcept {
        return layers_[index];
    }

    // 자리가 없어 버린 층 가운데 가장 가까운 것이 distance보다 멀지 않은지다.
    bool DroppedWithin(float distance) const noexcept {
        return hasDropped_ && nearestDropped_.distance <= distance;
    }

private:
    BakeRayCandidate layers_[BakeMaxLayers];
    uint32 count_ = 0;
    BakeRayCandidate nearestDropped_;
    bool hasDropped_ = false;
};

} // namespace rocks::ignis
