#include "EditorLevelSessionTestSupport.h"

#include <Base/Compiler.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편집 레벨 세션 시험 장면의 fixture 등록이다(EditorLevelSessionTestSupport.h).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_level_session_test {

bool RegisterLevelSceneFixtures(ModuleRegistration& modules) noexcept {
    return static_cast<bool>(generated::WorldTestFixtures::RegisterModuleTypes(modules));
}

} // namespace rocks::editor_level_session_test

#endif
