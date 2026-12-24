#include "SkinnedBoneNames.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

Result<Name> FindSkinnedBoneName(const SkinnedMeshShared& mesh, uint32 bone,
                                 NamePool& names) noexcept {
    if (bone >= mesh.bones.BoneCount()) {
        return Result<Name>::Success(Name{});
    }

    if (mesh.names == nullptr) {
        return Result<Name>::Failure(ErrorCode::InvalidArgument);
    }

    const Name name = mesh.bones.BoneName(bone);
    if (mesh.names == &names) {
        return Result<Name>::Success(name);
    }

    const auto text = mesh.names->Acquire(name);
    if (!text) {
        return Result<Name>::Failure(text.Error());
    }

    auto known = names.TryFind(text.Value().View());
    return !known && known.Error() == ErrorCode::NotFound ? Result<Name>::Success(Name{})
                                                          : Move(known);
}

} // namespace rocks::editor
