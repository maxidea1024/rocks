#include <RenderData/RenderMeshCards.h>

namespace rocks::render {

Result<void> ValidateRenderMeshCards(const RenderMeshCardsDesc& desc) noexcept {
    bool valid = !desc.cards.IsEmpty() && desc.cards.Size() <= RenderMeshMaxCards &&
                 desc.boundsMin.IsFinite() && desc.boundsMax.IsFinite() &&
                 desc.boundsMin.x <= desc.boundsMax.x && desc.boundsMin.y <= desc.boundsMax.y &&
                 desc.boundsMin.z <= desc.boundsMax.z;
    for (const RenderMeshCard& card : desc.cards) {
        valid = valid && card.direction < RenderMeshCardDirections && card.center.IsFinite() &&
                card.halfExtent.IsFinite() && card.halfExtent.x > 0.0f &&
                card.halfExtent.y > 0.0f && card.halfExtent.z > 0.0f;
    }

    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::render
