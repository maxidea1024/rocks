#include <PrefabEditor/PrefabNodeTag.h>

namespace rocks {

Result<AssetTypeHookRegistration> RegisterPrefabNodeTag(AssetTypeHookTable& table, TypeId nodeType,
                                                        const PrefabNodeTag& tag) noexcept {
    if (nodeType == TypeId{} || tag.key.IsEmpty()) {
        return Result<AssetTypeHookRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTypeHooks hooks;
    hooks.extension = &tag;
    hooks.extensionKind = PrefabNodeTagExtension;
    return table.Register(nodeType, hooks);
}

} // namespace rocks
