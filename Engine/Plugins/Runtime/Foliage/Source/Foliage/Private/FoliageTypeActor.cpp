#include <Foliage/FoliageTypeActor.h>

#include <Base/Compiler.h>
#include <Core/Error.h>

namespace rocks {

FoliageTypeActor::FoliageTypeActor(Allocator& allocator) noexcept
    : FoliageType(allocator), pieces(allocator), pieceMaterials(allocator) {
#if ROCKS_WITH_EDITOR_DATA
    density = DefaultDensity;
    radius = DefaultRadius;
#endif
}

Result<void> FoliageTypeActor::ValidateValues() const noexcept {
    if (actorClass.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < pieces.Size(); ++index) {
        const FoliageActorPiece& piece = pieces[index];
        if (piece.firstMaterial > pieceMaterials.Size() ||
            piece.materialCount > pieceMaterials.Size() - piece.firstMaterial) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const Transform& transform : piece.transforms) {
            if (!transform.IsValid()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return FoliageType::ValidateValues();
}

} // namespace rocks
