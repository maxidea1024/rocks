#include "ScriptLevelTryoutScene.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::test::script_level_tryout {

TryoutTypes::TryoutTypes() noexcept : types(allocator), modules(types, allocator) {
    registered = RegisterWorldTypes(modules).IsOk() && RegisterScriptWorldTypes(modules).IsOk() &&
                 RegisterLevelAssetsTypes(modules).IsOk() &&
                 generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
}

TryoutTypes::~TryoutTypes() {
    CHECK(modules.Unregister().IsOk());
}

} // namespace rocks::test::script_level_tryout
