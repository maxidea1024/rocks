#include "ShellSelfTestMeshMaterial.h"

#include "ShellAssetEditing.h"
#include "ShellAssetEditors.h"
#include "ShellAssets.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::editor {

namespace {

constexpr StringView SelfTestMeshMaterialField = "materialSlots[0].material";

} // namespace

bool SetSelfTestMeshMaterial(Allocator& allocator, ShellAssets& assets,
                             ShellAssetEditors& assetEditors, AssetId mesh,
                             StringView materialPath) noexcept {
    EditorPackageSet& packages = assets.Session().Packages();
    const AssetDocument* document = assetEditors.FindDocument(mesh);
    auto path = ParseLogicalPath(allocator, materialPath);
    if (document == nullptr || !path) {
        Log::Error(LogEditorFramework, "The self-test mesh or the path '{Path}' is not usable",
                   materialPath);
        return false;
    }

    auto material = packages.Open(path.Value());
    if (!material) {
        Log::Error(LogEditorFramework,
                   "The self-test material '{Path}' could not be opened ({Error})", materialPath,
                   ErrorCodeName(material.Error()));
        return false;
    }

    auto object = packages.Registry().FindChild(packages.Access(), document->Package(), "");
    auto value = packages.Registry().FindChild(packages.Access(), material.Value(), "");
    PropertyPathBuffer field;
    if (!object || !value ||
        !ParsePropertyPath(packages.Registry(), packages.Access(), object.Value(),
                           SelfTestMeshMaterialField, field)) {
        Log::Error(LogEditorFramework, "The self-test mesh has no first material slot");
        return false;
    }

    FieldValue reference(allocator);
    reference.kind = ValueKind::ObjectReference;
    reference.reference = value.Value();
    CommandHeader header;
    header.document = document->Id();
    const ObjectHandle targets[] = {object.Value()};
    const CommandResult written =
        assetEditors.Editing().Commands().SetProperty(header, targets, field.View(), reference);
    if (written.status != CommandStatus::Success) {
        Log::Error(LogEditorFramework, "The self-test mesh material could not be changed ({Error})",
                   ErrorCodeName(written.error));
        return false;
    }

    return true;
}

} // namespace rocks::editor
