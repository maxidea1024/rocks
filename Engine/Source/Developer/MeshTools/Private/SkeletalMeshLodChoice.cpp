#include "SkeletalMeshLodChoice.h"

#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>

namespace rocks {

SkeletalLodBuildChoice ChooseSkeletalLodBuild(const SkeletalMesh& mesh, uint32 lod) noexcept {
    const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    SkeletalLodBuildChoice choice;
    choice.settings = source.build;
    const bool generated = IsSkeletalMeshLodGenerated(source, static_cast<int32>(lod));
    if (generated && source.hasBakedSource) {
        choice.hasInput = true;
        choice.baked = true;
        choice.data = &source.bakedSource;
        choice.settings.buildScale = Vec3d(1.0, 1.0, 1.0);
        choice.settings.recomputeNormals = false;
        choice.settings.recomputeTangents = false;
        return choice;
    }

    if (!source.hasSource) {
        return choice;
    }

    choice.hasInput = true;
    choice.unreducedGenerated = generated;
    choice.data = &source.source;
    return choice;
}

} // namespace rocks
