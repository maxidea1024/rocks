#include <Core/Module/ModuleEntry.h>
#include <GameplayTasks/GameplayResourceSet.generated.h>
#include <GameplayTasks/GameplayTaskTypes.h>
#include <GameplayTasks/GameplayTasks.module.generated.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksModule.h>
#include <GameplayTasks/IGameplayTaskOwner.generated.h>

// GameplayTasks 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, GameplayTasks)

namespace rocks {

Result<void> RegisterGameplayTasksTypes(ModuleRegistration& registration) noexcept {
    return generated::GameplayTasks::RegisterModuleTypes(registration);
}

StringView GameplayTaskStateName(GameplayTaskState state) noexcept {
    switch (state) {
    case GameplayTaskState::Uninitialized:
        return "Uninitialized";
    case GameplayTaskState::AwaitingActivation:
        return "AwaitingActivation";
    case GameplayTaskState::Paused:
        return "Paused";
    case GameplayTaskState::Active:
        return "Active";
    case GameplayTaskState::Finished:
        return "Finished";
    }

    return "Unknown";
}

} // namespace rocks
