#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionStandIn.h"

#include "../EditorMaterialLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 임시 머티리얼의 id를 만드는 값이다. 화면에 보이는 사본의 id와 달라야 함께 있을 수 있다.
constexpr StringView FunctionStandInDomain = "rocks.material-function-stand-in";

} // namespace

MaterialFunctionStandIn::~MaterialFunctionStandIn() noexcept {
    const ObjectHandle package = package_.Handle();
    if (package.IsNull()) {
        return;
    }

    EditorPackageSet& packages = sources_.packages;
    if (auto discarded = packages.Registry().Discard(packages.Access(), package); !discarded) {
        Log::Error(
            LogEditorMaterial,
            "The temporary material of the function {Asset} could not be discarded ({Error})",
            sources_.asset, ErrorCodeName(discarded.Error()));
    }
}

Result<ObjectHandle> MaterialFunctionStandIn::Refresh() noexcept {
    using Out = Result<ObjectHandle>;
    if (material_.IsNull()) {
        if (auto made = Make(); !made) {
            return Out::Failure(made.Error());
        }
    }

    EditorPackageSet& packages = sources_.packages;
    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, sources_.applied, sources_.asset);
    const MaterialCookGatherContext gather{
        .registry = &packages.Registry(), .access = packages.Access(), .opener = &opener};
    if (auto filled = BuildFunctionPreviewMaterial(gather, sources_.function, material_); !filled) {
        return Out::Failure(filled.Error());
    }

    return Out::Success(material_);
}

Result<void> MaterialFunctionStandIn::Make() noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    ConstructionContext transaction(registry, access);
    auto package = NewPackage(
        transaction, AssetId{DeriveGuid(FunctionStandInDomain, sources_.asset.value, Guid{})},
        PackageKind::Editor);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto object =
        NewRepresentativeAsset(transaction, package.Value(), GeneratedType<Material>::Id());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    package_ = Move(root.Value());
    material_ = object.Value();
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
