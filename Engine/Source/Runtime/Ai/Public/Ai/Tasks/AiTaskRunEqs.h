#pragma once

#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Ai/Tasks/AiTask.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EnvQueryResult;
class World;

// AI controller의 Pawn으로 EQS 질의를 한 번 돌리고 끝나는 task다(UE UAITask_RunEQS —
// Docs/Design/AiRuntime 13.9절). run mode는 SingleResult다. 결과를 두고 알림 delegate를 부른 뒤
// 끝난다. 조건(질의·Pawn)이 맞지 않으면 Warning 뒤 바로 끝난다(UE는 끝나지 않는다).
//
// 사용 예:
//   auto task = AiTaskRunEqs::RunEqs(world, controller, query);
//   if (task) {
//       task.Value()->SetNotificationDelegate(EnvQueryFinishedDelegate::CreateLambda(
//           [](const SharedPtr<EnvQueryResult>& result) noexcept { ... }));
//       task.Value()->ReadyForActivation();
//   }
//
// 수명: 질의 delegate는 task의 약한 참조라 task가 먼저 사라져도 된다. 끝나기 전에 파괴하면 질의를
// 중단한다(알림 없음).
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiTaskRunEqs final : public AiTask {
public:
    // controller의 질의 task를 AiTaskPriority::High로 만든다(UE RunEQS). 실행은 부른 쪽이
    // ReadyForActivation한다. 오류: query가 null이거나 controller가 AiController가 아니면
    // InvalidArgument(UE는 null 반환), 그 밖에 만들기·초기화 오류.
    static Result<SharedPtr<AiTaskRunEqs>> RunEqs(World& world, ObjectHandle controller,
                                                  SharedPtr<const EnvQueryTemplate> query) noexcept;

    // pausable이 아니다(UE bIsPausable = false).
    explicit AiTaskRunEqs(Allocator& allocator) noexcept;
    ~AiTaskRunEqs() noexcept override;

    // 돌릴 질의를 바꾼다(UE SetQueryTemplate — 활성화 전에 부른다).
    void SetQueryTemplate(SharedPtr<const EnvQueryTemplate> query) noexcept {
        query_ = Move(query);
    }

    // 끝날 때 부를 delegate를 둔다(UE SetNotificationDelegate).
    void SetNotificationDelegate(EnvQueryFinishedDelegate notification) noexcept {
        notification_ = Move(notification);
    }

    // 끝난 질의 결과다(UE QueryResult — 끝나기 전 null).
    const SharedPtr<EnvQueryResult>& QueryResult() const noexcept {
        return result_;
    }

    StringView DebugName() const noexcept override {
        return "AiTaskRunEqs";
    }

protected:
    // 질의·controller의 Pawn이 있으면 기반 뒤 질의를 낸다. 없거나 질의를 내지 못하면 Warning 뒤
    // EndTask다(UE Activate — blackboard는 요구하지 않는다, 13.12절 차이 6).
    void Activate() noexcept override;

    // 끝나지 않은 질의를 중단한다(UE는 끝까지 돌린다 — 차이 7). 기반 뒤에 중단한다(13.9절).
    void OnDestroy(bool ownerFinished) noexcept override;

private:
    // 질의가 끝났다(UE OnEQSRequestFinished).
    void OnEqsRequestFinished(const SharedPtr<EnvQueryResult>& result) noexcept;

    SharedPtr<const EnvQueryTemplate> query_;
    EnvQueryFinishedDelegate notification_;
    SharedPtr<EnvQueryResult> result_;
    int32 queryId_ = EnvQueryInvalidId;
};

} // namespace rocks
