#include <ContentHashing/PlacementHasher.h>
#include <Foliage/Display/FoliageMeshPiece.h>

namespace rocks {

Transform FoliageMeshPiece::Place(const Transform& plant, usize index) const noexcept {
    return hasOffsets ? Transform3d::MultiplyDiscardShear(transforms[index].ToTransform3d(),
                                                          plant.ToTransform3d())
                            .ToTransform()
                      : plant;
}

ContentHash FoliageMeshPiece::HashPlaced(const ContentHash& placements) const noexcept {
    PlacementHasher hasher(placements);
    for (const Transform& offset : transforms) {
        hasher.Add(offset);
    }

    return hasher.Finish();
}

} // namespace rocks
