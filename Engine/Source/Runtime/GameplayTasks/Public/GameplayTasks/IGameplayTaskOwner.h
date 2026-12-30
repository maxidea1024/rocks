#pragma once

#include <Base/Types.h>
#include <GameplayTasks/GameplayTaskTypes.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameplayTask;

// gameplay task의 owner다(UE IGameplayTaskOwnerInterface — Docs/Design/AiRuntime 7.3절, AID33).
// World 객체(Actor·Component)가 구현한다. task는 owner를 ObjectHandle로 쥐고 부를 때 Borrow와
// ObjectCast로 이 interface를 찾는다. hook은 task component가 빌린 동안 owner를 다시 빌려 부른다.
// owner가 사라졌으면 부르지 않는다.
//
// 사용 예(구현):
//   ObjectHandle GameplayTasksComponentFor(const GameplayTask&) const noexcept override {
//       return tasks_;
//   }
//   ObjectHandle GameplayTaskOwnerActor(const GameplayTask*) const noexcept override {
//       return Handle();
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_GAMEPLAYTASKS_API IGameplayTaskOwner {
    ROCKS_GENERATED_BODY()

public:
    // task를 돌릴 GameplayTasksComponent다(UE GetGameplayTasksComponent — 없으면 null).
    virtual ObjectHandle GameplayTasksComponentFor(const GameplayTask& task) const noexcept = 0;

    // task의 소유 Actor다(UE GetGameplayTaskOwner). task가 null이면 owner 자체의 Actor다.
    virtual ObjectHandle GameplayTaskOwnerActor(const GameplayTask* task) const noexcept = 0;

    // task가 몸으로 쓰는 Actor다(UE GetGameplayTaskAvatar — 기본은 소유 Actor).
    virtual ObjectHandle GameplayTaskAvatarActor(const GameplayTask* task) const noexcept {
        return GameplayTaskOwnerActor(task);
    }

    // 우선순위를 주지 않고 만든 task의 우선순위다(UE GetGameplayTaskDefaultPriority).
    virtual uint8 GameplayTaskDefaultPriority() const noexcept {
        return GameplayTaskPriority::Default;
    }

    // task가 InitTask에서 이 owner를 받았다(UE OnGameplayTaskInitialized — component를 묻기 전).
    virtual void OnGameplayTaskInitialized(GameplayTask& task) noexcept {
        (void)task;
    }

    // task가 활성화됐다(UE OnGameplayTaskActivated — 다시 시작 포함).
    virtual void OnGameplayTaskActivated(GameplayTask& task) noexcept {
        (void)task;
    }

    // task가 멈췄거나 끝났다(UE OnGameplayTaskDeactivated — owner가 끝내서 끝난 task는 부르지
    // 않는다).
    virtual void OnGameplayTaskDeactivated(GameplayTask& task) noexcept {
        (void)task;
    }

protected:
    ~IGameplayTaskOwner() = default;
};

} // namespace rocks
