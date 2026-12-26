#include "SkeletalMeshLodChoice.h"

#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>

#include "StaticMeshLodInputs.h"

namespace rocks {

namespace {

namespace skeletal_mesh_lod_choice {

// 생성 LOD lod가 줄일 LOD다(UE ReduceSkeletalMesh의 BaseLOD). 못 쓰는 값이면 LOD 0이고 replaced가
// 참이다. 자기 번호는 제 원본을 줄이는 것이다.
uint32 ReductionBase(const SkeletalMeshSourceLod& source, uint32 lod, bool& replaced) noexcept {
    const int32 wanted = source.reduction.baseLod;
    const auto own = static_cast<int32>(lod);
    const bool usable = wanted >= 0 && (wanted < own || (wanted == own && source.hasSource));
    replaced = !usable;
    return usable ? static_cast<uint32>(wanted) : 0;
}

} // namespace skeletal_mesh_lod_choice

} // namespace

SkeletalLodBuildChoice ChooseSkeletalLodBuild(const SkeletalMesh& mesh, uint32 lod) noexcept {
    const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    SkeletalLodBuildChoice choice;
    choice.sectionLod = lod;
    choice.settings = source.build;
    const bool generated = IsSkeletalMeshLodGenerated(source, static_cast<int32>(lod));
    if (generated && source.hasBakedSource) {
        choice.hasInput = true;
        choice.dataLod = lod;
        choice.baked = true;
        choice.data = &source.bakedSource;
        choice.settings.buildScale = Vec3d(1.0, 1.0, 1.0);
        choice.settings.recomputeNormals = false;
        choice.settings.recomputeTangents = false;
        return choice;
    }

    if (!source.hasSource && lod == 0) {
        return choice;
    }

    uint32 base = lod;
    if (generated) {
        choice.reduces = true;
        choice.keepsMorphTargets = source.reduction.remapMorphTargets;
        base = skeletal_mesh_lod_choice::ReductionBase(source, lod, choice.replacedBase);
    }

    if (base == lod) {
        choice.hasInput = true;
        choice.dataLod = lod;
        choice.data = &source.source;
        return choice;
    }

    // 기준은 앞 LOD라 끝난다.
    const SkeletalLodBuildChoice from = ChooseSkeletalLodBuild(mesh, base);
    if (!from.hasInput) {
        SkeletalLodBuildChoice none;
        none.sectionLod = lod;
        none.settings = source.build;
        return none;
    }

    choice.hasInput = true;
    choice.dataLod = from.dataLod;
    choice.baked = from.baked;
    choice.data = from.data;
    choice.reduceFrom = base;
    choice.keepsMorphTargets = choice.keepsMorphTargets && from.keepsMorphTargets;
    if (!source.hasSource) {
        choice.settings = from.settings;
    }

    choice.settings.useHighPrecisionSkinWeights = from.settings.useHighPrecisionSkinWeights;
    if (!mesh_cook::HasAllSections(mesh.sectionInfo.View(), lod, from.data->polygonGroupCount)) {
        choice.sectionLod = from.sectionLod;
    }

    return choice;
}

} // namespace rocks
