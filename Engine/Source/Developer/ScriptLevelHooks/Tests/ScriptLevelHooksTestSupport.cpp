#include "ScriptLevelHooksTestSupport.h"

#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

namespace rocks::test::script_level_hooks {

bool HookTypes::Prepare() noexcept {
    if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
        !RegisterScriptWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
        !generated::ReflectionTestFixtures::RegisterModuleTypes(env.modules)) {
        return FailWith("register", "types");
    }

    if (!script_runtime::ExpandSchema(env.types, Span<const script_runtime::NamedTypeId>(),
                                      SchemaText, schema)) {
        return FailWith("schema", schema.View());
    }

    return true;
}

} // namespace rocks::test::script_level_hooks
