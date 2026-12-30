#include "SkinnedBoneNames.h"

#include "../PoolNames.h"

#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

Result<Name> FindSkinnedBoneName(const SkinnedMeshShared& mesh, uint32 bone,
                                 NamePool& names) noexcept {
    if (bone >= mesh.bones.BoneCount()) {
        return Result<Name>::Success(Name{});
    }

    return mesh.names != nullptr ? FindNameIn(*mesh.names, mesh.bones.BoneName(bone), names)
                                 : Result<Name>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::editor
