#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialTemporaryAsset.h"

#include "../EditorMaterialLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

MaterialTemporaryAsset::~MaterialTemporaryAsset() noexcept {
    if (auto discarded = Discard(); !discarded) {
        Log::Error(LogEditorMaterial,
                   "The temporary asset {Asset} could not be discarded ({Error})", id_,
                   ErrorCodeName(discarded.Error()));
    }
}

Result<void> MaterialTemporaryAsset::Make(AssetId id, TypeId type) noexcept {
    if (!object_.IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ConstructionContext transaction(packages_.Registry(), packages_.Access());
    auto package = NewPackage(transaction, id, PackageKind::Editor);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto object = NewRepresentativeAsset(transaction, package.Value(), type);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    package_ = Move(root.Value());
    object_ = object.Value();
    id_ = id;
    return Result<void>::Success();
}

Result<void> MaterialTemporaryAsset::Discard() noexcept {
    const ObjectHandle package = package_.Handle();
    if (package.IsNull()) {
        return Result<void>::Success();
    }

    // 버린 뒤에만 루트를 놓는다.
    if (auto discarded = packages_.Registry().Discard(packages_.Access(), package); !discarded) {
        return discarded;
    }

    package_ = {};
    object_ = {};
    id_ = {};
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
