#include "GameplayStateTreeTestSupport.h"

#include <Ai/AiModule.h>
#include <AiTestFixtures/AiTestFixtures.module.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <GameplayStateTree/GameplayStateTreeModule.h>
#include <GameplayStateTreeTestFixtures/GameplayStateTreeTestFixtures.module.generated.h>

// 모듈 타입 등록 함수(모듈 생성 헤더에 선언)를 부르므로 번역 단위에 둔다 — 손으로 쓴 헤더는 모듈
// 생성 헤더를 include하지 않는다(Docs/Design/ReflectionGeneratedSources.ko.md 8절).
namespace rocks::gameplay_state_tree_test {

bool RegisterActorTreeTypes(ModuleRegistration& modules) noexcept {
    return RegisterWorldTypes(modules).IsOk() && RegisterGameplayTypes(modules).IsOk() &&
           RegisterAiTypes(modules).IsOk() && RegisterGameplayStateTreeTypes(modules).IsOk() &&
           generated::AiTestFixtures::RegisterModuleTypes(modules).IsOk() &&
           generated::GameplayStateTreeTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::gameplay_state_tree_test
