#include "ScriptLevelPackageScene.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::test::script_level_package {

bool PackageTypes::Prepare() noexcept {
    if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
        !RegisterScriptWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
        !generated::WorldTestFixtures::RegisterModuleTypes(env.modules)) {
        return FailWith("register", "types");
    }

    if (!script_runtime::ExpandSchema(env.types, Span<const script_runtime::NamedTypeId>(),
                                      PackageSchemaText, schema)) {
        return FailWith("schema", schema.View());
    }

    return true;
}

} // namespace rocks::test::script_level_package
