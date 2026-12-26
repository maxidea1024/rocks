#include <Base/Compiler.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/LevelSavingFixture.h>

#if ROCKS_WITH_EDITOR_DATA

// 저장 알림 시험 fixture의 본문이다(Docs/Design/LevelPackage 6.3절).
namespace rocks::world_fixture {

Result<void> LevelSavingComponent::OnLevelSaving() noexcept {
    ++notices;
    switch (act) {
    case LevelSavingAct::Count:
        break;
    case LevelSavingAct::Fail:
        return Result<void>::Failure(ErrorCode::NotReady);
    case LevelSavingAct::DestroyOwner:
        (void)GetWorld().DestroyActor(GetOwner());
        break;
    case LevelSavingAct::Spawn:
        (void)GetWorld().SpawnActor<Actor>();
        break;
    case LevelSavingAct::AddComponent:
        (void)GetWorld().AddComponent<SceneComponent>(GetOwner());
        break;
    }

    return Result<void>::Success();
}

} // namespace rocks::world_fixture

#endif
