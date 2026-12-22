#include <IgnisCore/Estimate/BakeShadowCollector.h>

namespace rocks::ignis {

bool BakeShadowCollector::Add(const BakeRayCandidate& candidate) noexcept {
    if (isBlocked_) {
        return true;
    }

    switch (trace_->Classify(*ray_, candidate, kind_)) {
    case BakeRayAction::Pass:
        break;
    case BakeRayAction::Transmit:
        layers_.Add(candidate, *trace_);
        break;
    case BakeRayAction::Block:
        isBlocked_ = true;
        break;
    }

    return isBlocked_;
}

BakeShadow BakeShadowCollector::Finish() const noexcept {
    BakeShadow out;
    if (isBlocked_ || layers_.DroppedWithin(ray_->maxDistance)) {
        out.transmittance = Vec3(0.0f, 0.0f, 0.0f);
        out.isOverflow = !isBlocked_;
        return out;
    }

    for (uint32 index = 0; index < layers_.Count(); ++index) {
        out.transmittance = out.transmittance * trace_->LayerTransmittance(layers_[index]);
    }

    return out;
}

} // namespace rocks::ignis
