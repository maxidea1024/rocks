#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigCreate.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace ik_rig_create {

constexpr TextLiteral CreateFailedText =
    Loc("IkRigEditor.Create.Failed", "The IK rig could not be created");

} // namespace ik_rig_create

Result<AssetId> CreateIkRig(const SkeletonAssetCreateServices& services,
                            const AssetCreateArgs& args) noexcept {
    return CreateIkRigFromMesh(services, args, {});
}

Result<AssetId> CreateIkRigFromMesh(const SkeletonAssetCreateServices& services,
                                    const AssetCreateArgs& args, AssetId mesh) noexcept {
    return CreateAnimationAsset(
        services, args, ObjectTypeIdOf<IkRig>(), ik_rig_create::CreateFailedText,
        AssetCreateInitializer::CreateLambda([mesh](const AssetCreateInitArgs& init) noexcept {
            return WriteObject<IkRig>(
                init.packages.Registry(), init.packages.Access(), init.object,
                [&](IkRig& rig) noexcept { return rig.previewMesh.TryAssign(mesh, {}); });
        }));
}

void CreateIkRigsFromMeshes(const SkeletonAssetCreateServices& services, Span<const AssetId> meshes,
                            ShellAssetBrowsing* browsing) noexcept {
    CreateAssetsFromSources(services,
                            {.type = ObjectTypeIdOf<IkRig>(),
                             .name = {.removedPrefix = "SK_", .prefix = "IK_"},
                             .failed = ik_rig_create::CreateFailedText,
                             .create = &CreateIkRigFromMesh},
                            meshes, browsing);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
