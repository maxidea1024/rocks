#include <Foliage/Cells/FoliagePlacedInstance.h>

namespace rocks {

Result<Transform> FoliagePlacedInstance::ToTransform() const noexcept {
    auto turn = Quatd(rotation.x, rotation.y, rotation.z, rotation.w).TryNormalize();
    return turn ? Result<Transform>::Success(Transform(turn.Value(),
                                                       Vec3d(position.x, position.y, position.z),
                                                       Vec3d(scale.x, scale.y, scale.z)))
                : Result<Transform>::Failure(turn.Error());
}

} // namespace rocks
