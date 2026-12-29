#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputActionAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr usize GuidInlineBytes = 40;

} // namespace

Result<ObjectHandle> OpenAssetObject(EditorPackageSet& packages, AssetId id, TypeId type) noexcept {
    using Opened = Result<ObjectHandle>;
    auto package = packages.Open(id);
    if (!package) {
        return Opened::Failure(package.Error());
    }

    ObjectRegistry& registry = packages.Registry();
    auto object = registry.FindChild(packages.Access(), package.Value(), StringView());
    if (!object) {
        return Opened::Failure(object.Error());
    }

    const auto actual = registry.AcquireType(packages.Access(), object.Value());
    if (!actual) {
        return Opened::Failure(actual.Error());
    }

    return actual.Value().IsA(type) ? Opened::Success(object.Value())
                                    : Opened::Failure(ErrorCode::TypeMismatch);
}

Result<ObjectHandle> OpenInputAction(EditorPackageSet& packages, AssetId id) noexcept {
    return OpenAssetObject(packages, id, ObjectTypeIdOf<input::InputAction>());
}

Text AssetNameText(EditorAssetSession& session, AssetId id) noexcept {
    const auto entry = session.Service().Index().FindById(id);
    if (!entry) {
        return {};
    }

    SystemAllocator scratch;
    const auto path = ParseLogicalPath(scratch, entry.Value()->path.View());
    return Text::FromValue(path ? path.Value().Name() : entry.Value()->path.View());
}

Result<AssetId> OwnerAssetOf(EditorPackageSet& packages, ObjectHandle object) noexcept {
    auto package = packages.Registry().GetOutermost(packages.Access(), object);
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    const EditorPackageInfo* info = packages.FindByPackage(package.Value());
    return info != nullptr ? Result<AssetId>::Success(info->id)
                           : Result<AssetId>::Failure(ErrorCode::NotFound);
}

Text ActionIdText(const Guid& id) noexcept {
    SystemAllocator scratch;
    StringBuilder<GuidInlineBytes> text(scratch);
    return text.TryAppendFormat("{}", id) ? Text::FromValue(text.View()) : Text();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
