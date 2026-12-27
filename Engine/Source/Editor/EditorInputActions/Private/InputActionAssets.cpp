#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputActionAssets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<ObjectHandle> OpenInputAction(EditorPackageSet& packages, AssetId id) noexcept {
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

    const auto type = registry.AcquireType(packages.Access(), object.Value());
    if (!type) {
        return Opened::Failure(type.Error());
    }

    return type.Value().IsA(ObjectTypeIdOf<input::InputAction>())
               ? Opened::Success(object.Value())
               : Opened::Failure(ErrorCode::TypeMismatch);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
