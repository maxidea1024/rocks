#include "SkeletalBoneRemap.h"

#include <Animation/BoneHierarchy.h>
#include <MeshSource/MeshSource.h>

namespace rocks::skeletal_mesh_import {

Result<bool> RemapInfluences(MeshSource& mesh, Span<const int32> map) noexcept {
    const uint32 vertices = mesh.Count(MeshElement::Vertex);
    for (uint32 attribute = 0; attribute < mesh.AttributeCount(); ++attribute) {
        if (mesh.AttributeInfo(attribute).type != MeshValueType::BoneInfluences) {
            continue;
        }

        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            // 개수 상한은 부르는 쪽이 검증했다(Load·리더의 SetWeights).
            BoneInfluence influences[MeshMaxSourceInfluences];
            const Span<const BoneInfluence> old = mesh.Influences(attribute, vertex);
            for (usize index = 0; index < old.Size(); ++index) {
                const uint32 bone = old[index].boneIndex;
                if (bone >= map.Size() || map[bone] == NoParentBone) {
                    return Result<bool>::Success(false);
                }

                influences[index] = old[index];
                influences[index].boneIndex = static_cast<uint16>(map[bone]);
            }

            if (auto set = mesh.SetInfluences(attribute, vertex,
                                              Span<const BoneInfluence>(influences, old.Size()));
                !set) {
                return Result<bool>::Failure(set.Error());
            }
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::skeletal_mesh_import
