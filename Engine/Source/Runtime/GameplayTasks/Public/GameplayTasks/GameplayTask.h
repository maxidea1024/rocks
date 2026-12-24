#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GameplayTasks/GameplayResourceSet.h>
#include <GameplayTasks/GameplayTaskAllocator.h>
#include <GameplayTasks/GameplayTaskResourceId.h>
#include <GameplayTasks/GameplayTaskTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AiTask;
class GameplayTasksComponent;
class NamePool;
class IGameplayTaskOwner;
class World;

// gameplay task다(UE UGameplayTask — Docs/Design/AiRuntime 7.4절, AID32). 리플렉션하지 않은 C++
// 객체이고 SharedPtr로 산다: GameplayTasksComponent의 목록(우선순위 대기열·알려진 task·Tick task)과
// 만든 쪽이 쥐고, 마지막이 놓으면 소멸한다. 파생이 hook(Activate·TickTask·OnDestroy·Pause·Resume)을
// 재정의한다.
//
// 차례: Create(Uninitialized) → 설정(자원·Tick·정책) → InitTask(owner·우선순위 —
// AwaitingActivation) → ReadyForActivation(관리가 필요 없으면 바로 Active, 아니면 component 대기열)
// → EndTask· ExternalCancel·TaskOwnerEnded(Finished).
//
// 사용 예:
//   auto made = GameplayTask::Create<MyTask>();
//   if (!made) { return made.Error(); }
//   SharedPtr<MyTask> task = Move(made.Value());
//   task->AddClaimedResource(GameResourceWeapon);
//   if (auto init = task->InitTask(world, owner, GameplayTaskPriority::Default); !init) {
//       return init;
//   }
//   task->ReadyForActivation();
//
// 수명: InitTask가 World 포인터를 기억한다. component 해제는 남은 task를 끝내고(TaskOwnerEnded)
// 연결을 끊으므로 Finished가 아닌 task는 늘 살아 있는 component와 World를 가진다. 끊긴 task의
// ReadyForActivation은 EndTask로 가고, 끝내기는 상태만 Finished로 한다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAYTASKS_API GameplayTask : public EnableSharedFromThis<GameplayTask> {
public:
    // T(GameplayTask 파생, 생성자 (Allocator&, args...))를 CurrentGameplayTaskAllocator로 만든다.
    // 상태는 Uninitialized다.
    // 오류: 할당 실패는 그 오류다.
    template <class T, class... Args>
    static Result<SharedPtr<T>> Create(Args&&... args) noexcept {
        Allocator& allocator = CurrentGameplayTaskAllocator();
        return SharedPtr<T>::TryMake(allocator, allocator, static_cast<Args&&>(args)...);
    }

    // object가 IGameplayTaskOwner를 구현하면 그것, Actor면 그 GameplayTasksComponent, 아니면
    // null이다(UE ConvertToTaskOwner).
    static ObjectHandle ConvertToTaskOwner(World& world, ObjectHandle object) noexcept;

    explicit GameplayTask(Allocator& allocator) noexcept;
    virtual ~GameplayTask() noexcept;

    GameplayTask(const GameplayTask&) = delete;
    GameplayTask& operator=(const GameplayTask&) = delete;

    // --- 설정(InitTask 전 — 파생 생성자) ---

    void AddRequiredResource(GameplayTaskResourceId id) noexcept {
        requiredResources_.AddId(id);
    }

    void AddClaimedResource(GameplayTaskResourceId id) noexcept {
        claimedResources_.AddId(id);
    }

    void AddRequiredResourceSet(GameplayResourceSet set) noexcept {
        requiredResources_.AddSet(set);
    }

    void AddClaimedResourceSet(GameplayResourceSet set) noexcept {
        claimedResources_.AddSet(set);
    }

    void SetInstanceName(Name name) noexcept {
        instanceName_ = name;
    }

    // --- 실행(UE GameplayTask.cpp) ---

    // owner·우선순위를 정한다(UE InitTask): AwaitingActivation → claimRequiredResources면 필요
    // 자원을 주장에 더함 → owner OnGameplayTaskInitialized → owner의 component → component에 알림·
    // task id. 오류: owner가 없거나 IGameplayTaskOwner를 구현하지 않으면 InvalidArgument, 그 밖의
    // 접근 오류는 그대로(task는 그대로).
    Result<void> InitTask(World& world, ObjectHandle owner, uint8 priority) noexcept;

    // 실행을 요청한다(UE ReadyForActivation): component가 없으면 EndTask, 관리가 필요 없으면 바로
    // 활성화, 아니면 component 대기열.
    void ReadyForActivation() noexcept;

    // Finished가 아니면 OnDestroy(false)다(UE EndTask).
    void EndTask() noexcept;
    // owner가 끝났다(UE TaskOwnerEnded): Finished가 아니면 HasOwnerFinished를 켜고 OnDestroy(true).
    void TaskOwnerEnded() noexcept;
    // 외부 확인이다(UE ExternalConfirm — endTask면 EndTask).
    void ExternalConfirm(bool endTask) noexcept;
    // 외부 취소다(UE ExternalCancel — EndTask).
    void ExternalCancel() noexcept;
    // owner가 이 task를 더 보지 않는다(UE MarkOwnerFinished — HasOwnerFinished만 켠다). 그 뒤
    // 비활성 알림이 owner hook에 가지 않는다. 기다리지 않는 behavior tree 노드가 중단될 때 쓴다
    // (Docs/Design/AiRuntime 8.12절).
    //   task->MarkOwnerFinished();
    void MarkOwnerFinished() noexcept {
        ownerFinished_ = true;
    }

    // child를 이 task에 맡긴다. 이 task가 끝나면 나중에 맡긴 것부터 함께 끝난다. 이 task의 owner가
    // 끝나서 끝난 것이면 자식도 그렇게 끝난다. 자식의 owner와 component는 그대로다. UE의
    // ChildTask는 하나뿐이고 부모가 끝나도 끝나지 않는다(Docs/Design/Abilities 7.1절).
    //
    // 오류: null이나 자신이면 InvalidArgument, 이 task가 이미 끝났으면 NotReady(자식은 그대로다),
    // 할당 실패. 이미 끝난 자식이면 아무 일도 하지 않고 성공이다.
    //
    // 사용 예(움직이면서 시간도 잰다. 이 task를 끝내면 둘 다 끝난다):
    //   if (auto added = AddChildTask(move); !added) { move->EndTask(); }
    Result<void> AddChildTask(const SharedPtr<GameplayTask>& child) noexcept;

    // --- 조회 ---

    GameplayTaskState State() const noexcept {
        return state_;
    }

    bool IsActive() const noexcept {
        return state_ == GameplayTaskState::Active;
    }

    bool IsPaused() const noexcept {
        return state_ == GameplayTaskState::Paused;
    }

    bool IsFinished() const noexcept {
        return state_ == GameplayTaskState::Finished;
    }

    uint8 Priority() const noexcept {
        return priority_;
    }

    Name InstanceName() const noexcept {
        return instanceName_;
    }

    // component가 준 번호다(component가 없으면 InvalidGameplayTaskId).
    GameplayTaskId Id() const noexcept {
        return id_;
    }

    bool IsTickingTask() const noexcept {
        return tickingTask_;
    }

    bool IsPausable() const noexcept {
        return pausable_;
    }

    GameplayResourceSet RequiredResources() const noexcept {
        return requiredResources_;
    }

    GameplayResourceSet ClaimedResources() const noexcept {
        return claimedResources_;
    }

    TaskResourceOverlapPolicy ResourceOverlapPolicy() const noexcept {
        return overlapPolicy_;
    }

    // 우선순위 대기열이 필요한지다(UE RequiresPriorityOrResourceManagement).
    bool RequiresPriorityOrResourceManagement() const noexcept {
        return caresAboutPriority_ || !requiredResources_.IsEmpty() || !claimedResources_.IsEmpty();
    }

    ObjectHandle Owner() const noexcept {
        return owner_;
    }

    ObjectHandle TasksComponent() const noexcept {
        return component_;
    }

    bool IsOwnedByTasksComponent() const noexcept {
        return ownedByTasksComponent_;
    }

    bool HasOwnerFinished() const noexcept {
        return ownerFinished_;
    }

    // owner hook의 소유·몸 Actor다(UE GetOwnerActor·GetAvatarActor — owner가 없으면 component의
    // 것, 둘 다 없으면 null).
    ObjectHandle OwnerActor() const noexcept;
    ObjectHandle AvatarActor() const noexcept;

    // InitTask가 붙인 World가 있는지다(component 해제가 끊는다).
    bool HasWorld() const noexcept {
        return world_ != nullptr;
    }

    // 붙은 World다(HasWorld가 거짓이면 Fatal).
    World& GetWorld() const noexcept;

    // AI task면 그것이고 아니면 nullptr이다(UE Cast<UAITask> — task는 리플렉션 형식이 아니다).
    // owner가 task의 AI Controller를 알아야 할 때 쓴다.
    virtual const AiTask* AsAiTask() const noexcept {
        return nullptr;
    }

    // 로그·설명의 이름이다(UE GetName — 파생이 덮는다).
    virtual StringView DebugName() const noexcept {
        return "GameplayTask";
    }

    // 관리 task면 "{Name}:{Instance 또는 -} Pri:{P} Owner:{Owner handle} Res:{Required}", 아니면
    // 이름이다(UE GenerateDebugDescription). instance 이름은 names(그 이름을 발급한 pool)가 있으면
    // 글자로, 없으면 "?"다. 오류: 덧붙이기 실패는 그 오류다.
    Result<void> DescribeTo(String& out, NamePool* names = nullptr) const noexcept;

protected:
    // --- 설정(파생 생성자) ---

    void SetTickingTask(bool ticking) noexcept {
        tickingTask_ = ticking;
    }

    // UE bIsPausable이다(표지로만 둔다 — UE도 대기열이 보지 않는다).
    void SetPausable(bool pausable) noexcept {
        pausable_ = pausable;
    }

    void SetCaresAboutPriority(bool cares) noexcept {
        caresAboutPriority_ = cares;
    }

    // InitTask가 필요 자원을 주장 자원에 더할지다(기본 참 — UE bClaimRequiredResources).
    void SetClaimRequiredResources(bool claim) noexcept {
        claimRequiredResources_ = claim;
    }

    void SetResourceOverlapPolicy(TaskResourceOverlapPolicy policy) noexcept {
        overlapPolicy_ = policy;
    }

    // --- hook ---

    // 활성화됐다(UE Activate — 기반은 Info 로그만).
    virtual void Activate() noexcept;
    // Tick task의 Tick이다(UE TickTask).
    virtual void TickTask(float deltaSeconds) noexcept {
        (void)deltaSeconds;
    }

    // 끝낸다(UE OnDestroy): 기반은 Finished로 하고 component에 비활성을 알린다. 이미 Finished면
    // 계약 위반 Error 뒤 반환한다. 재정의는 기반을 먼저 부른다.
    virtual void OnDestroy(bool ownerFinished) noexcept;
    // 자원을 빼앗겨 멈춘다(UE Pause — 기반은 Paused와 component 비활성 알림).
    virtual void Pause() noexcept;
    // 다시 활성화한다(UE Resume — 기반은 Active와 component 활성 알림).
    virtual void Resume() noexcept;

    Allocator& TaskAllocator() const noexcept {
        return *allocator_;
    }

private:
    friend class GameplayTasksComponent;

    // owner interface로 function(IGameplayTaskOwner&)을 부른다(owner가 없거나 구현하지 않으면
    // 부르지 않고 거짓).
    template <class Function>
    bool WithOwner(Function&& function) const noexcept;
    // 붙은 component로 function(GameplayTasksComponent&)을 부른다(없으면 거짓).
    template <class Function>
    bool WithComponent(Function&& function) const noexcept;

    // Active로 하고 Activate, 바로 끝나지 않았으면 component 활성 알림(UE PerformActivation).
    void PerformActivation() noexcept;
    // 대기열이 활성화한다(UE ActivateInTaskQueue).
    void ActivateInTaskQueue() noexcept;
    // 대기열이 멈춘다(UE PauseInTaskQueue).
    void PauseInTaskQueue() noexcept;
    // component 해제가 끊는다(World·component를 비운다).
    void DetachFromComponent() noexcept;
    // Tick 목록이 부른다.
    void CallTickTask(float deltaSeconds) noexcept {
        TickTask(deltaSeconds);
    }

    void LogCall(StringView call) const noexcept;
    void EndChildren(bool ownerFinished) noexcept;

    Allocator* allocator_ = nullptr;
    // 맡은 순서다. 끝난 것이 섞여 있을 수 있다.
    Array<SharedPtr<GameplayTask>> children_;
    World* world_ = nullptr;
    ObjectHandle owner_;
    ObjectHandle component_;
    Name instanceName_;
    GameplayResourceSet requiredResources_;
    GameplayResourceSet claimedResources_;
    GameplayTaskId id_ = InvalidGameplayTaskId;
    GameplayTaskState state_ = GameplayTaskState::Uninitialized;
    TaskResourceOverlapPolicy overlapPolicy_ = TaskResourceOverlapPolicy::StartOnTop;
    uint8 priority_ = GameplayTaskPriority::Default;
    bool tickingTask_ = false;
    bool pausable_ = false;
    bool caresAboutPriority_ = false;
    bool claimRequiredResources_ = true;
    bool ownedByTasksComponent_ = false;
    bool ownerFinished_ = false;
};

} // namespace rocks
