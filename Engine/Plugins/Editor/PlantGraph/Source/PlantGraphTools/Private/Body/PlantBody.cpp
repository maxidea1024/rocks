#include <PlantGraphTools/Body/PlantBody.h>

namespace rocks::plant {

usize PlantBody::ByteSize() const noexcept {
    return skeleton.ByteSize() + origins.Capacity() * sizeof(PlantBodyOrigin) +
           baseRadii.Capacity() * sizeof(float) +
           mesh.vertices.Capacity() * sizeof(PlantTrunkVertex) +
           mesh.indices.Capacity() * sizeof(uint32) +
           mesh.parts.Capacity() * sizeof(PlantTrunkPart) +
           materials.Capacity() * sizeof(SoftObjectRef<MaterialBase>);
}

} // namespace rocks::plant
