#include <IgnisCore/Estimate/BakeLayerList.h>

#include <IgnisCore/Estimate/BakeTraceScene.h>

namespace rocks::ignis {

void BakeLayerList::Add(const BakeRayCandidate& candidate, const BakeTraceScene& trace) noexcept {
    for (uint32 index = 0; index < count_; ++index) {
        if (!trace.IsSameCrossing(layers_[index], candidate)) {
            continue;
        }

        // 오는 순서와 무관하게 번호가 작은 삼각형을 남긴다.
        if (layers_[index].triangle <= candidate.triangle) {
            return;
        }

        --count_;
        for (uint32 next = index; next < count_; ++next) {
            layers_[next] = layers_[next + 1];
        }

        break;
    }

    uint32 slot = count_;
    while (slot > 0 && BakeRayCandidateLess(candidate, layers_[slot - 1])) {
        --slot;
    }

    if (count_ == BakeMaxLayers) {
        const BakeRayCandidate dropped = slot == BakeMaxLayers ? candidate : layers_[count_ - 1];
        if (!hasDropped_ || BakeRayCandidateLess(dropped, nearestDropped_)) {
            nearestDropped_ = dropped;
            hasDropped_ = true;
        }

        if (slot == BakeMaxLayers) {
            return;
        }

        --count_;
    }

    for (uint32 index = count_; index > slot; --index) {
        layers_[index] = layers_[index - 1];
    }

    layers_[slot] = candidate;
    ++count_;
}

} // namespace rocks::ignis
