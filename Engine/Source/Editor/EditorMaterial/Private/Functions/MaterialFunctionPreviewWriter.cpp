#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionPreviewWriter.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

struct FunctionPreviewFill {
    CookDependencyOpener& opener;
    const material::MaterialNodeSnapshot& nodes;
    ObjectHandle function{};
};

Result<void> FillFunctionPreview(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle made, void* user) noexcept {
    const FunctionPreviewFill& fill = *static_cast<const FunctionPreviewFill*>(user);
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = access, .opener = &fill.opener, .nodes = &fill.nodes};
    return BuildFunctionPreviewMaterial(gather, fill.function, made);
}

Result<void> WriteFunctionPreview(EditorPackageSet& packages, AssetId asset, AssetId preview,
                                  StringView path, AppliedAssetReader* applied) noexcept {
    const EditorPackageInfo* package = packages.Find(asset);
    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto function =
        packages.Registry().FindChild(packages.Access(), package->package, StringView());
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    const auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, asset);
    FunctionPreviewFill fill{
        .opener = opener, .nodes = *nodes.Value(), .function = function.Value()};
    return packages.WriteDerivedCopy(asset, preview, GeneratedType<Material>::Id(),
                                     &FillFunctionPreview, &fill, path);
}

} // namespace

AssetPreviewWriter MakeMaterialFunctionPreviewWriter(AppliedAssetReader* applied) noexcept {
    return AssetPreviewWriter::CreateLambda([applied](EditorPackageSet& packages, AssetId asset,
                                                      AssetId preview, StringView path) noexcept {
        return WriteFunctionPreview(packages, asset, preview, path, applied);
    });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
