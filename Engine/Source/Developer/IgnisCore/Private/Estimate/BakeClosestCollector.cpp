#include <IgnisCore/Estimate/BakeClosestCollector.h>

namespace rocks::ignis {

bool BakeClosestCollector::Add(const BakeRayCandidate& candidate) noexcept {
    if (isHit_ && !BakeRayCandidateLess(candidate, closest_)) {
        // 막는 표면과 거리가 같은 층은 표면 바로 앞에 놓인 것으로 친다(벽에 붙은 유리).
        if (candidate.distance == closest_.distance &&
            trace_->Classify(*ray_, candidate, BakeRayKind::Indirect) == BakeRayAction::Transmit) {
            layers_.Add(candidate, *trace_);
        }

        return false;
    }

    switch (trace_->Classify(*ray_, candidate, BakeRayKind::Indirect)) {
    case BakeRayAction::Pass:
        return false;
    case BakeRayAction::Transmit:
        layers_.Add(candidate, *trace_);
        return false;
    case BakeRayAction::Block:
        break;
    }

    closest_ = candidate;
    isHit_ = true;
    return true;
}

BakeRayHit BakeClosestCollector::Finish() const noexcept {
    BakeRayHit out;
    out.distance = ray_->maxDistance;
    if (isHit_) {
        out.instance = closest_.instance;
        out.triangle = closest_.triangle;
        out.weightB = closest_.weightB;
        out.weightC = closest_.weightC;
        out.distance = closest_.distance;
    }

    for (uint32 index = 0; index < layers_.Count(); ++index) {
        const BakeRayCandidate& layer = layers_[index];
        if (layer.distance > out.distance) {
            break;
        }

        out.emission += out.transmittance * trace_->LayerEmission(layer);
        out.transmittance = out.transmittance * trace_->LayerTransmittance(layer);
    }

    if (layers_.DroppedWithin(out.distance)) {
        out.transmittance = Vec3(0.0f, 0.0f, 0.0f);
        out.isOverflow = true;
    }

    return out;
}

} // namespace rocks::ignis
