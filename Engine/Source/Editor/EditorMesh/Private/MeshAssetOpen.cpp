#include "MeshAssetOpen.h"

#include "EditorMeshLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<ObjectHandle> OpenMeshAsset(Allocator& allocator, EditorPackageSet& packages,
                                   AssetId asset) noexcept {
    Array<EditorWarning> warnings(allocator);
    auto package = packages.Open(asset, &warnings);
    for (const EditorWarning& warning : warnings) {
        Log::Warning(LogEditorMesh, "Opening the asset {Asset} reported {Code}", asset.value,
                     AssetDiagnosticName(warning.diagnostic.code));
    }

    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return packages.Registry().FindChild(packages.Access(), package.Value(), StringView());
}

} // namespace rocks::editor
