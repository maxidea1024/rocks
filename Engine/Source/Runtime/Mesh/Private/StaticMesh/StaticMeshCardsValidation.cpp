#include <Mesh/StaticMesh/StaticMeshCardsValidation.h>

#include "../Common/MeshRenderLodChecks.h"

// 쿠킹 카드의 로드 검증이다(Docs/Design/Renderer 37.5e절).
namespace rocks {
namespace {

Result<void> CorruptCards(MeshDiagnostic* failure, uint32 card) noexcept {
    return mesh_render_checks::Corrupt(failure, MeshIssue::RenderCards, card, 0);
}

} // namespace

Result<void> ValidateStaticMeshCards(const StaticMeshCards& cards,
                                     MeshDiagnostic* failure) noexcept {
    if (cards.cards.IsEmpty()) {
        return Result<void>::Success();
    }

    const Vec3d size = cards.bounds.Size();
    if (cards.cards.Size() > StaticMeshMaxCards || !cards.bounds.IsValid() || !size.IsFinite() ||
        !(size.x > 0.0 && size.y > 0.0 && size.z > 0.0)) {
        return CorruptCards(failure, MeshNoIndex);
    }

    uint32 previous = 0;
    for (usize index = 0; index < cards.cards.Size(); ++index) {
        const StaticMeshCard& card = cards.cards[index];
        const Vec3& half = card.halfExtent;
        if (card.direction >= StaticMeshCardDirections || card.direction < previous ||
            !card.center.IsFinite() || !half.IsFinite() ||
            !(half.x > 0.0f && half.y > 0.0f && half.z > 0.0f)) {
            return CorruptCards(failure, static_cast<uint32>(index));
        }

        previous = card.direction;
    }

    return Result<void>::Success();
}

} // namespace rocks
