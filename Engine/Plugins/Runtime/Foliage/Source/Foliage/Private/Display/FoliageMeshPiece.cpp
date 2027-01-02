#include <Foliage/Display/FoliageMeshPiece.h>

namespace rocks {

Transform FoliageMeshPiece::Place(const Transform& plant, usize index) const noexcept {
    return hasOffsets ? Transform3d::MultiplyDiscardShear(transforms[index].ToTransform3d(),
                                                          plant.ToTransform3d())
                            .ToTransform()
                      : plant;
}

} // namespace rocks
