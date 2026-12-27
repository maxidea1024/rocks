#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputActionAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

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

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
