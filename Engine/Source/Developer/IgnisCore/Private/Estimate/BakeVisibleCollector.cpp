#include <IgnisCore/Estimate/BakeVisibleCollector.h>

namespace rocks::ignis {

namespace BakeVisibleCollector_cpp {

bool IsLayer(const BakeTraceScene& trace, const BakeRayCandidate& candidate) noexcept {
    const uint32 combo = trace.ComboOf(candidate.instance, candidate.triangle);
    return IsTranslucentBakeBlend(trace.Scene().materialSurfaces[combo].blendMode);
}

} // namespace BakeVisibleCollector_cpp

BakeVisibleCollector::BakeVisibleCollector(const BakeTraceScene& trace, const BakeRay& ray,
                                           const BakeRayCandidate* after) noexcept
    : trace_(&trace), ray_(&ray), after_(after),
      isAfterLayer_(after != nullptr && BakeVisibleCollector_cpp::IsLayer(trace, *after)) {
}

bool BakeVisibleCollector::Add(const BakeRayCandidate& candidate) noexcept {
    if (candidate.distance < ray_->minDistance ||
        (isHit_ && candidate.distance > closest_.distance)) {
        return false;
    }

    // section 밖 삼각형은 머티리얼이 없다. Classify가 먼저 걸러야 층인지 물을 수 있다.
    if (trace_->Classify(*ray_, candidate, BakeRayKind::SkyCapture) == BakeRayAction::Pass) {
        return false;
    }

    const bool isLayer = BakeVisibleCollector_cpp::IsLayer(*trace_, candidate);
    const bool isBefore =
        after_ != nullptr && !IsNearer(*after_, isAfterLayer_, candidate, isLayer);
    if (isBefore || (isHit_ && !IsNearer(candidate, isLayer, closest_, isClosestLayer_))) {
        return false;
    }

    closest_ = candidate;
    isClosestLayer_ = isLayer;
    isHit_ = true;
    return true;
}

BakeRayHit BakeVisibleCollector::Finish() const noexcept {
    BakeRayHit out;
    out.distance = ray_->maxDistance;
    if (isHit_) {
        out.instance = closest_.instance;
        out.triangle = closest_.triangle;
        out.weightB = closest_.weightB;
        out.weightC = closest_.weightC;
        out.distance = closest_.distance;
    }

    return out;
}

bool BakeVisibleCollector::IsNearer(const BakeRayCandidate& a, bool isLayerA,
                                    const BakeRayCandidate& b, bool isLayerB) noexcept {
    if (a.distance == b.distance && isLayerA != isLayerB) {
        return isLayerA;
    }

    return BakeRayCandidateLess(a, b);
}

} // namespace rocks::ignis
