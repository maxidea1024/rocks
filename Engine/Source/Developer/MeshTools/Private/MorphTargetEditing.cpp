#include <MeshTools/MorphTargetEditing.h>

#include "SkeletalMeshLodChoice.h"

#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshSource/MeshSourceTypes.h>

namespace rocks {

namespace morph_target_editing_file {

namespace {

static_assert(SkeletalMeshMaxLods <= 32, "MorphTargetEntry::lods holds one bit per LOD");

// 속성 record가 morph target의 것이면 그 이름이고, 아니면 빈 글이다. text는 record의 이름이다.
StringView MorphNameOf(const MeshAttributeRecord& record, StringView text) noexcept {
    StringView prefix;
    if (record.element == MeshElement::Vertex &&
        MatchesMeshAttributePrefix(text, MeshAttributeName::MorphPrefix)) {
        prefix = MeshAttributeName::MorphPrefix;
    } else if (record.element == MeshElement::Corner &&
               MatchesMeshAttributePrefix(text, MeshAttributeName::MorphNormalPrefix)) {
        prefix = MeshAttributeName::MorphNormalPrefix;
    }

    return prefix.IsEmpty()
               ? StringView()
               : text.SliceBytes(prefix.ByteCount(), text.ByteCount() - prefix.ByteCount());
}

Result<void> CollectFrom(const MeshSourceData& source, uint32 lod, NamePool& names,
                         Array<MorphTargetEntry>& out, usize first) noexcept {
    for (const MeshAttributeRecord& record : source.attributes) {
        const auto text = names.Acquire(record.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        const StringView morph = MorphNameOf(record, text.Value().View());
        if (morph.IsEmpty()) {
            continue;
        }

        const auto name = names.TryIntern(morph);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        usize index = first;
        while (index < out.Size() && out[index].name != name.Value()) {
            ++index;
        }

        if (index == out.Size()) {
            if (auto added = out.TryPushBack({.name = name.Value()}); !added) {
                return added;
            }
        }

        out[index].lods |= 1u << lod;
    }

    return Result<void>::Success();
}

} // namespace

} // namespace morph_target_editing_file

using namespace morph_target_editing_file;

Result<void> CollectMorphTargets(const SkeletalMesh& mesh, NamePool& names,
                                 Array<MorphTargetEntry>& out) noexcept {
    const usize first = out.Size();
    for (uint32 lod = 0; lod < mesh.sourceLods.Size() && lod < SkeletalMeshMaxLods; ++lod) {
        const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
        if (!choice.hasInput) {
            continue;
        }

        if (auto collected = CollectFrom(*choice.data, lod, names, out, first); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
