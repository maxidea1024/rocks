#include <HlodBuildInterface/HlodBuildInput.h>

#include <Base/Guid.h>

namespace rocks {

const HlodMeshFacts* FindHlodMesh(const HlodBuildInput& input, const AssetId& mesh) noexcept {
    usize first = 0;
    usize count = input.meshes.Size();
    while (count > 0) {
        const usize half = count / 2;
        if (GuidLess(input.meshes[first + half].mesh.value, mesh.value)) {
            first += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }

    return first < input.meshes.Size() && input.meshes[first].mesh == mesh ? &input.meshes[first]
                                                                           : nullptr;
}

} // namespace rocks
