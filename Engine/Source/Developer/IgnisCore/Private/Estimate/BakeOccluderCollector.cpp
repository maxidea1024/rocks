#include <IgnisCore/Estimate/BakeOccluderCollector.h>

namespace rocks::ignis {

bool BakeOccluderCollector::Add(const BakeRayCandidate& candidate) noexcept {
    const bool isNearer = distance_ < 0.0f || candidate.distance < distance_;
    if (!isNearer ||
        trace_->Classify(*ray_, candidate, BakeRayKind::DirectShadow) != BakeRayAction::Block) {
        return false;
    }

    distance_ = candidate.distance;
    return true;
}

} // namespace rocks::ignis
