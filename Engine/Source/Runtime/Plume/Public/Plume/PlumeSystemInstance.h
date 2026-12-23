#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Transform.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSystemInstanceState.h>

namespace rocks {

class PlumeSystemBatch;
class PlumeSystemInstance;

// 시스템 인스턴스 완료 알림이다(UE OnCompleteDelegate — 8.17.6절). external은 바깥 요청(즉시
// 비활성·돌 이미터 없는 활성)으로 끝났는가다.
using PlumeCompletionHandler = Delegate<void(PlumeSystemInstance& instance, bool external)>;

// 시스템 인스턴스 하나다(UE FNiagaraSystemInstance — Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.6절, 수명 조작은 08.17-Pu5cInstanceStateMachine.ko.md).
// 묶음(PlumeSystemBatch::AddInstance)이 만들고 소유한다. 인스턴스 데이터셋 행 하나, User 저장소,
// 변환, 이미터 인스턴스를 가진다. 완료돼도 객체는 남고 Activate로 다시 쓴다.
//
// 사용 예:
//   PlumeSystemInstance* instance = batch->AddInstance({}, stream).Value();
//   instance->Users().SetFloat("User.Rate", 30.0f);
//   instance->SetTransform(transform);
//   instance->SetCompletionHandler(PlumeCompletionHandler::CreateLambda(
//       [](PlumeSystemInstance& done, bool) noexcept {
//       (void)done.Activate(PlumeResetMode::ResetAll); }));
//   batch->Tick(args);
//   instance->Deactivate(false); // 남은 입자를 다 보낸 뒤 완료
//
// 수명: 묶음이 RemoveInstance로 지울 때까지 유효하다. 스레드: 묶음 스레드에서 쓴다.
class ROCKS_PLUME_API PlumeSystemInstance {
public:
    PlumeSystemInstance() noexcept;

    PlumeSystemInstance(const PlumeSystemInstance&) = delete;
    PlumeSystemInstance& operator=(const PlumeSystemInstance&) = delete;

    // 묶음 안 위치다(8.17.2절 전이 표).
    PlumeSystemInstanceState State() const noexcept;

    // 실제 실행 상태다(UE ActualExecutionState — 시스템 스크립트의 System.ExecutionState가 정한다.
    // Disabled는 Activate(ReInit) 전까지 벗어나지 않는다).
    PlumeExecutionState ActualExecutionState() const noexcept;

    // 요청 실행 상태다(Engine.Owner.ExecutionState — 활성하면 Active).
    PlumeExecutionState RequestedExecutionState() const noexcept;

    // 실제 상태가 Complete·Disabled다(UE IsComplete).
    bool IsComplete() const noexcept;

    // 활성한다(UE Activate → Reset(mode) — 8.17.4절): 일시정지를 풀고 묶음 목록에서 뺀 뒤 mode대로
    // 재설정하고(실제 Disabled면 ReInit), 요청 Active, 돌 이미터가 있으면 실제 Active·시드 다시
    // 뽑기·PendingSpawn(다음 Tick에 생성), 없으면 곧바로 완료(알림 external 참)다. User 값·변환·
    // 시드 offset·완료 처리기는 남는다. ReInit은 이미터 객체를 새로 만든다(Emitter(i) 참조 무효).
    // 오류: 묶음 Disabled·알림 안에서 지운 인스턴스 WrongContext(None 모드는 묶음 Disabled에도
    // 성공), ReInit 이미터 만들기 OutOfMemory
    // (인스턴스는 실제·요청 Disabled로 남는다). 행 지우기 실패는 묶음 Disabled로 알리고 성공이다.
    Result<void> Activate(PlumeResetMode mode) noexcept;

    // 비활성한다(UE Deactivate — 8.17.5절). immediate면 완료하지 않은 인스턴스를 곧바로 완료하고
    // (이미터 입자 비움, 알림 external 참), 아니면 요청 Inactive다(시스템 스크립트가 끝낸다).
    // 묶음 Disabled·알림 안에서 지운 인스턴스면 아무것도 하지 않는다.
    void Deactivate(bool immediate) noexcept;

    // 요청 실행 상태를 바꾼다(UE SetRequestedExecutionState — 8.17.3절). 요청이 Disabled면 바꾸지
    // 않는다. Disabled 요청은 곧바로 실제 Disabled·묶음 밖·이미터 입자 비움·Disabled이고 알리지
    // 않는다(PUD138 — 아직 알리지 않은 완료 알림도 빠진다). 묶음 Disabled·알림 안에서 지운
    // 인스턴스면 아무것도 하지 않는다.
    void SetRequestedExecutionState(PlumeExecutionState state) noexcept;

    // 완료 알림 처리기를 둔다(빈 delegate면 알리지 않는다 — 8.17.6절). 한 번 Active가 된 뒤
    // 완료마다 한 번 부른다. 알림은 묶음 대기열에서 상태를 다 바꾼 뒤 부르고, 처리기 안에서는 묶음
    // Tick· 소멸을 뺀 API를 부를 수 있다(다시 Activate, RemoveInstance 등).
    void SetCompletionHandler(PlumeCompletionHandler handler) noexcept;

    // 일시정지한다(UE SetPaused — 8.17.7절). Running ↔ Paused(인스턴스 행을 일시정지 셋으로
    // 옮긴다), PendingSpawn ↔ PendingSpawnPaused다. 일시정지 인스턴스는 tick하지 않는다(나이·tick
    // 수·이미터· 입자 그대로, Engine.NumSystemInstances에 세지 않는다). 같은 값·None·묶음
    // Disabled면 아무것도 하지 않는다.
    //   instance->SetPaused(true); batch->Tick(args); instance->SetPaused(false);
    // 오류: 알림 안에서 지운 인스턴스 WrongContext, 행 옮기기(붙이기) OutOfMemory·CapacityExceeded
    // (읽는 쪽이 버퍼를 다 쥠 — 상태는 그대로다). 옮긴 뒤 원래 셋에서 행 지우기가 실패하면 묶음
    // Disabled(경고 한 번)이고 성공이다(8.17.8절).
    Result<void> SetPaused(bool paused) noexcept;

    // 상태가 Paused·PendingSpawnPaused다(UE IsPaused).
    bool IsPaused() const noexcept;

    // 소유자 변환이다(Engine.Owner.* 값 — 다음 Tick의 프레임 값에 들어간다).
    void SetTransform(const Transform& transform) noexcept;
    const Transform& GetTransform() const noexcept;

    // User 저장소다(userRedirection 켬 — 설정 userParameters로 만든다). 매개변수를 더하거나 빼면
    // RefreshUserIndices를 부른다(값만 바꾸면 부르지 않아도 된다).
    PlumeParameterStore& Users() noexcept;
    const PlumeParameterStore& Users() const noexcept;
    void RefreshUserIndices() noexcept;

    // 이미터 수와 이미터 하나다(읽기 전용 — 상태는 묶음이 바꾼다). 전제: index < EmitterCount().
    usize EmitterCount() const noexcept;
    const PlumeEmitterInstance& Emitter(usize index) const noexcept;

    // 나이·tick 수다(프레임 값을 모은 뒤 나이 += dt, tick 수 += 1 — 첫 프레임 값은 0·0).
    float Age() const noexcept;
    int32 TickCount() const noexcept;

    // 인스턴스 시드(8.16.4절)와 시드 offset이다. Engine.System.RandomSeed = 시드 + offset.
    int32 RandomSeed() const noexcept;
    int32 RandomSeedOffset() const noexcept;

    // 마지막으로 모은 프레임 값이다(엔진 값 공급이 읽은 값 — 시험·디버거용).
    const PlumeEngineFrame& Frame() const noexcept;
    // 이전 프레임 값이다(보간 생성 엔진 이전 값 — 08.18.4절). 묶음 tick이 이 인스턴스의 이미터
    // tick까지 끝낸 뒤 Frame()의 깊은 복사로 바뀐다. 결합 재설정(AddInstance·ReInit·ResetAll,
    // Complete·Disabled였던 인스턴스의 재설정) 뒤 첫 복사 전에는 Frame()이다(UE ParametersValid —
    // 첫 프레임 이전 = 지금). 일시정지 동안과 돌고 있는 인스턴스의 ResetSystem은 그대로다.
    const PlumeEngineFrame& PreviousFrame() const noexcept;

private:
    friend class PlumeSystemBatch;

    // UE SetActualExecutionState: Disabled면 바꾸지 않고, Active로 바뀌는 순간 Disabled 아닌
    // 이미터를 모두 Active로 두고 완료 알림 표시를 켠다.
    void SetActualExecutionState(PlumeExecutionState state) noexcept;

    // 요청 상태 규칙(UE SetRequestedExecutionState의 상태 부분): 요청이 Disabled면 바꾸지 않는다.
    void SetRequestedRaw(PlumeExecutionState state) noexcept;
    // frame_(이미터 값 배열 포함)을 previousFrame_으로 깊이 복사하고 이전 값을 유효로 둔다(UE
    // FlipParameterBuffers).
    void CopyPreviousFrame() noexcept;

    PlumeSystemBatch* batch_ = nullptr;
    RandomStream* stream_ = nullptr; // 시드를 뽑는 stream(AddInstance에 준 것)
    PlumeCompletionHandler completionHandler_;
    bool handlerChanged_ = false; // 알림 중 처리기를 바꿨다(되돌리지 않는다)
    bool notifyOnCompletion_ = false;
    bool notifyExternal_ = false;
    bool notifyQueued_ = false;
    bool removed_ = false; // 알림 중 지웠다(알림이 끝나면 없앤다)
    PlumeSystemInstance* notifyPrevious_ = nullptr;
    PlumeSystemInstance* notifyNext_ = nullptr;
    PlumeSystemInstanceState state_ = PlumeSystemInstanceState::None;
    PlumeExecutionState actual_ = PlumeExecutionState::Inactive;
    PlumeExecutionState requested_ = PlumeExecutionState::Inactive;
    Transform transform_;
    PlumeEngineFrame frame_;
    PlumeEngineFrame previousFrame_;
    // previousFrame_이 한 번 이상 복사되었다(거짓이면 이전 값 읽기는 frame_ — UE
    // ParametersValid).
    bool previousValid_ = false;
    PlumeParameterStore users_;
    Array<int32> userIndices_;
    Array<uint8> userWarnings_;
    Array<UniquePtr<PlumeEmitterInstance>> emitters_;
    Array<PlumeEngineEmitterFrame> emitterFrames_;
    Array<PlumeEngineEmitterFrame> previousEmitterFrames_;
    float age_ = 0.0f;
    int32 tickCount_ = 0;
    int32 randomSeed_ = 0;
    int32 randomSeedOffset_ = 0;
    int32 row_ = -1;
};

} // namespace rocks
