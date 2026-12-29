#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellScene.h"

#include <CurveAssetsTestFixtures/CurveAssetsTestFixtures.module.generated.h>

namespace rocks::curve_cell_test {

bool RegisterCurveFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::CurveAssetsTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::curve_cell_test

#endif // ROCKS_WITH_EDITOR_DATA
