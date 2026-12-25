#include <WorldIntegration/Meshes/MeshCardsRenderDesc.h>

namespace rocks {

static_assert(StaticMeshMaxCards == render::RenderMeshMaxCards &&
                  StaticMeshCardDirections == render::RenderMeshCardDirections,
              "the renderer must read the cooked cards");

Result<void> MakeMeshCardsRenderDesc(const StaticMeshCards& source,
                                     MeshCardsRenderStorage& out) noexcept {
    if (!source.IsPresent()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.cards.Clear();
    if (auto reserved = out.cards.TryReserve(source.cards.Size()); !reserved) {
        return reserved;
    }

    for (const StaticMeshCard& card : source.cards) {
        (void)out.cards.TryPushBack(
            render::RenderMeshCard{card.center, card.halfExtent, card.direction});
    }

    out.desc.boundsMin = Vec3(source.bounds.min);
    out.desc.boundsMax = Vec3(source.bounds.max);
    out.desc.mostlyTwoSided = source.mostlyTwoSided;
    out.desc.cards = out.cards.View();
    return render::ValidateRenderMeshCards(out.desc)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
