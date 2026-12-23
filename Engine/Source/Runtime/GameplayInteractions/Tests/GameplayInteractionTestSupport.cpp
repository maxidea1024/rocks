#include "GameplayInteractionTestSupport.h"

#include <GameplayInteractions/GameplayInteractionsModule.h>
#include <SmartObjectsTestFixtures/SmartObjectsTestFixtures.module.generated.h>

// 모듈 타입 등록 함수(모듈 생성 헤더에 선언)를 부르므로 번역 단위에 둔다 — 손으로 쓴 헤더는 모듈
// 생성 헤더를 include하지 않는다(Docs/Design/ReflectionGeneratedSources.ko.md 8절).
namespace rocks::interaction_test {

bool RegisterInteractionTypes(ModuleRegistration& modules) noexcept {
    return RegisterGameplayInteractionsTypes(modules).IsOk() &&
           generated::SmartObjectsTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::interaction_test
