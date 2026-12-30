#include "BehaviorTreeTestSupport.h"

#include <AiTestFixtures/AiTestFixtures.module.generated.h>

// TreeEnv의 생성자다. 모듈 타입 등록 함수(모듈 생성 헤더에 선언)를 부르므로 번역 단위에 둔다 —
// 손으로 쓴 헤더는 모듈 생성 헤더를 include하지 않는다(Docs/Design/ReflectionGeneratedSources.ko.md
// 8절).
namespace rocks::ai_bt_test {

TreeEnv::TreeEnv() noexcept
    : registry(*env.source), access(registry.OwnerAccess()), packages(env.allocator) {
    registered = env.Ready() && RegisterAiTypes(env.modules).IsOk() &&
                 generated::AiTestFixtures::RegisterModuleTypes(env.modules).IsOk();
}

} // namespace rocks::ai_bt_test
