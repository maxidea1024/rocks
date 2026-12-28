#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshLodSettings.h"

#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<bool> ReadMeshLodSettings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle asset, const MeshLodSettingsReader& read) noexcept {
    auto borrowed = registry.Resolve<SkeletalMeshLodSettings>(access, asset);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto settings = borrowed.Value().Get();
    return settings ? read.Execute(*settings.Value()) : Result<bool>::Failure(settings.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
