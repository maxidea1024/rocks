#include <Ai/AiSystemSwitch.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Tasks/AiTaskRunEqs.h>
#include <Core/Diagnostics/Log.h>
#include <GameplayTasks/GameplayTasksLog.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <World/World.h>

// AI 질의 task다(UE UAITask_RunEQS — Docs/Design/AiRuntime 13.9절).
namespace rocks {

AiTaskRunEqs::AiTaskRunEqs(Allocator& allocator) noexcept : AiTask(allocator) {
    // UE 생성자(AITask_RunEQS.cpp:10).
    SetPausable(false);
}

AiTaskRunEqs::~AiTaskRunEqs() noexcept = default;

Result<SharedPtr<AiTaskRunEqs>>
AiTaskRunEqs::RunEqs(World& world, ObjectHandle controller,
                     SharedPtr<const EnvQueryTemplate> query) noexcept {
    // UE RunEQS(AITask_RunEQS.cpp:16) — 질의·controller가 없으면 null이다.
    if (!query) {
        return Result<SharedPtr<AiTaskRunEqs>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = NewAiTask<AiTaskRunEqs>(world, controller, ObjectHandle{}, AiTaskPriority::High,
                                        rocks::Name());
    if (!made) {
        return made;
    }

    made.Value()->query_ = Move(query);
    return made;
}

void AiTaskRunEqs::Activate() noexcept {
    // UE Activate(AITask_RunEQS.cpp:33): 조건이 맞을 때만 기반을 부른다. UE는 조건이 맞지 않으면
    // 아무것도 하지 않아 task가 끝나지 않는다 — 원인을 남기고 끝낸다(13.12절 차이 6).
    StringView reason;
    ObjectHandle pawn;
    if (!query_) {
        reason = "no query";
    } else if (OwnerController().IsNull() || !HasWorld()) {
        reason = "no AI controller";
    } else {
        auto found =
            GetWorld().With<Controller>(OwnerController(), [](Controller& controller) noexcept {
                return controller.PawnHandle();
            });
        pawn = found ? found.Value() : ObjectHandle{};
        reason = pawn.IsNull() ? StringView("the controller has no pawn") : StringView();
    }

    if (reason.IsEmpty()) {
        AiTask::Activate();
        const WeakPtr<GameplayTask> weak = WeakFromThis();
        EnvQueryRequest request(TaskAllocator(), query_, pawn);
        queryId_ = request.Execute(
            GetWorld(), EnvQueryRunMode::SingleResult,
            EnvQueryFinishedDelegate::CreateLambda(
                [weak](const SharedPtr<EnvQueryResult>& result) noexcept {
                    SharedPtr<GameplayTask> task = weak.Lock();
                    if (task) {
                        static_cast<AiTaskRunEqs*>(task.Get())->OnEqsRequestFinished(result);
                    }
                }));
        if (queryId_ != EnvQueryInvalidId) {
            return;
        }

        // AI를 끈 맵이면 manager가 까닭을 알렸다.
        if (!IsAiSystemEnabled(GetWorld())) {
            EndTask();
            return;
        }

        reason = "the query did not start";
    }

    Log::Warning(LogGameplayTasks, "AiTaskRunEqs can't run: {Reason}", reason);
    EndTask();
}

void AiTaskRunEqs::OnEqsRequestFinished(const SharedPtr<EnvQueryResult>& result) noexcept {
    // UE OnEQSRequestFinished — 끝난 task(파괴 중 중단)는 무시한다.
    if (IsFinished()) {
        return;
    }

    queryId_ = EnvQueryInvalidId;
    result_ = result;
    if (notification_.IsBound()) {
        notification_.Execute(result);
    }

    EndTask();
}

void AiTaskRunEqs::OnDestroy(bool ownerFinished) noexcept {
    // AbortQuery는 완료를 동기로 부른다 — id·World를 지역 사본으로 두고 기반(task가 Finished가
    // 된다) 뒤에 중단한다. 기반 뒤에는 this를 쓰지 않는다(마지막 강한 참조가 놓였을 수 있다 —
    // 13.9절).
    const int32 running = queryId_;
    queryId_ = EnvQueryInvalidId;
    World* const world = HasWorld() ? &GetWorld() : nullptr;
    AiTask::OnDestroy(ownerFinished);
    if (running == EnvQueryInvalidId || world == nullptr) {
        return;
    }

    if (auto* manager = world->GetSubsystem<EnvQueryManager>()) {
        (void)manager->AbortQuery(running);
    }
}

} // namespace rocks
