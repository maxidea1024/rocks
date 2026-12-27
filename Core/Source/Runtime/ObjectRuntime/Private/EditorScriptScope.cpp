#include <Object/EditorScriptScope.h>

#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

namespace rocks {

EditorScriptScope::EditorScriptScope(ObjectRegistry& registry) noexcept : registry_(registry) {
    if (!registry.VerifyAccess(registry.OwnerAccess())) {
        platform::Fatal("EditorScriptScope opened off the registry's owner thread");
    }

    ++registry_.editorScriptScopes_;
}

EditorScriptScope::~EditorScriptScope() noexcept {
    if (!registry_.VerifyAccess(registry_.OwnerAccess())) {
        platform::Fatal("EditorScriptScope closed off the registry's owner thread");
    }

    --registry_.editorScriptScopes_;
}

} // namespace rocks
