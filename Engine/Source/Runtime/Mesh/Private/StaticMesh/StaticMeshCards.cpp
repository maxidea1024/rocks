#include <Mesh/StaticMesh/StaticMeshCards.h>

namespace rocks {

StaticMeshCardAxes StaticMeshCardAxesOf(uint32 direction) noexcept {
    const float side = (direction & 1u) != 0 ? 1.0f : -1.0f;
    switch (direction / 2) {
    case 0:
        return StaticMeshCardAxes{Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f),
                                  Vec3(side, 0.0f, 0.0f)};
    case 1:
        return StaticMeshCardAxes{Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f),
                                  Vec3(0.0f, side, 0.0f)};
    default:
        return StaticMeshCardAxes{Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                                  Vec3(0.0f, 0.0f, side)};
    }
}

} // namespace rocks
