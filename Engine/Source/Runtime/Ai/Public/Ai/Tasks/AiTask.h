#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GameplayTasks/GameplayTask.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// AI controller의 gameplay task다(UE UAITask, abstract — Docs/Design/AiRuntime 7.7절). 기본
// 우선순위는 AiTaskPriority::AutonomousAi(= GameplayTaskPriority::Default)다. AutonomousAi로
// 초기화하면 Logic 자원을 필요 자원으로 가진다(같은 자원을 주장한 task가 있으면 기다린다).
//
// 사용 예:
//   auto made = AiTask::NewAiTask<MyAiTask>(world, controller, {}, AiTaskPriority::High, Name());
//   if (made) { made.Value()->ReadyForActivation(); }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiTask : public GameplayTask {
public:
    // actor가 AiController면 그것, Pawn이고 그 Controller가 AiController면 그것, 아니면 null이다(UE
    // GetAIControllerForActor).
    static ObjectHandle AiControllerForActor(World& world, ObjectHandle actor) noexcept;

    // T(AiTask 파생)를 만들고 instance 이름을 둔 뒤 InitAiTask한다(UE NewAITask). taskOwner가
    // 비었으면 controller가 owner다. priority가 비었으면 owner의 GameplayTaskDefaultPriority다.
    // 오류: aiController가 AiController가 아니면 InvalidArgument, 그 밖에 만들기·InitAiTask 오류.
    template <class T>
    static Result<SharedPtr<T>> NewAiTask(World& world, ObjectHandle aiController,
                                          ObjectHandle taskOwner, Optional<uint8> priority,
                                          Name instanceName) noexcept {
        if (!IsAiController(world, aiController)) {
            return Result<SharedPtr<T>>::Failure(ErrorCode::InvalidArgument);
        }

        auto made = Create<T>();
        if (!made) {
            return made;
        }

        SharedPtr<T> task = Move(made.Value());
        task->SetInstanceName(instanceName);
        const ObjectHandle owner = taskOwner.IsNull() ? aiController : taskOwner;
        auto initialized = priority.HasValue()
                               ? task->InitAiTask(world, aiController, owner, priority.Value())
                               : task->InitAiTask(world, aiController, owner);
        if (!initialized) {
            return Result<SharedPtr<T>>::Failure(initialized.Error());
        }

        return Result<SharedPtr<T>>::Success(Move(task));
    }

    explicit AiTask(Allocator& allocator) noexcept;
    ~AiTask() noexcept override;

    // controller를 두고 InitTask한다(UE InitAITask). 성공했고 priority가 AutonomousAi면 필요 자원에
    // Logic을 더한다(InitTask 뒤라 주장에는 들어가지 않는다 — UE 그대로).
    // 오류: InitTask 오류.
    Result<void> InitAiTask(World& world, ObjectHandle aiController, ObjectHandle taskOwner,
                            uint8 priority) noexcept;
    // owner의 GameplayTaskDefaultPriority로 InitAiTask한다. 오류: owner가 IGameplayTaskOwner가
    // 아니면 InvalidArgument, 그 밖에 InitTask 오류.
    Result<void> InitAiTask(World& world, ObjectHandle aiController,
                            ObjectHandle taskOwner) noexcept;

    // 주장 자원에 Logic을 더한다(UE RequestAILogicLocking — 활성 동안 brain을 잠근다). InitTask
    // 전에 부른다.
    void RequestAiLogicLocking() noexcept;

    // 이 task의 AI controller다(UE GetAIController — 없으면 null).
    ObjectHandle OwnerController() const noexcept {
        return ownerController_;
    }

    const AiTask* AsAiTask() const noexcept override {
        return this;
    }

    StringView DebugName() const noexcept override {
        return "AiTask";
    }

protected:
    // 기반 뒤 controller가 비었으면 owner Actor에서 찾는다(UE Activate). 못 찾으면 Error다.
    void Activate() noexcept override;

    void SetOwnerController(ObjectHandle controller) noexcept {
        ownerController_ = controller;
    }

private:
    static bool IsAiController(World& world, ObjectHandle object) noexcept;

    ObjectHandle ownerController_;
};

} // namespace rocks
