#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumeEngineEmitterFrame.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeSpawnRequest.h>

namespace rocks {

// 시스템 인스턴스 안 이미터 하나다(UE FNiagaraEmitterInstanceImpl — Docs/Design/Plume/
// 08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.6·8.16.7절). PU5b2는 시스템 묶음이 쓰는 부분
// (실행 상태·생성 요청·엔진 프레임 값)이고, 입자 데이터와 tick은 PU5b3가 더한다.
//
// 사용 예:
//   const PlumeEmitterInstance& emitter = instance->Emitter(0);
//   if (emitter.ExecutionState() == PlumeExecutionState::Active) {
//       for (const PlumeSpawnRequest& request : emitter.SpawnRequests()) { ... }
//   }
//
// 수명: 시스템 인스턴스가 소유한다. 상태를 바꾸는 함수는 묶음·시스템 인스턴스만 부른다(호스트가
// Disabled를 풀거나 생성 요청 수를 생성 정보 열 수와 다르게 두지 못하게). 스레드: 시스템 인스턴스와
// 같은 스레드에서 쓴다.
class ROCKS_PLUME_API PlumeEmitterInstance {
public:
    PlumeEmitterInstance() noexcept;

    PlumeEmitterInstance(const PlumeEmitterInstance&) = delete;
    PlumeEmitterInstance& operator=(const PlumeEmitterInstance&) = delete;

    // 실행 상태다. Disabled는 재초기화(PU5c) 전까지 벗어나지 않는다(UE SetExecutionState).
    PlumeExecutionState ExecutionState() const noexcept;

    // Complete 또는 Disabled다(UE IsComplete — 결과 옮기기가 건너뛴다).
    bool IsComplete() const noexcept;

    // 생성 요청이다(생성 정보 열 수만큼 — 결과 옮기기가 채우고 완료하면 0이다).
    Span<const PlumeSpawnRequest> SpawnRequests() const noexcept;

    // 엔진 값(Engine.Emitter.*·Emitter.*)이다.
    const PlumeEngineEmitterFrame& Frame() const noexcept;

private:
    friend class PlumeSystemBatch;
    friend class PlumeSystemInstance;

    void SetExecutionState(PlumeExecutionState state) noexcept;

    // 처음 상태를 정한다(초기화 — Disabled도 바꿀 수 있다).
    void InitializeState(PlumeExecutionState state) noexcept;

    Span<PlumeSpawnRequest> MutableSpawnRequests() noexcept;

    // 생성 요청 수를 정하고 모두 0으로 둔다. 오류: OutOfMemory.
    Result<void> ResetSpawnRequests(usize count) noexcept;

    PlumeEngineEmitterFrame& MutableFrame() noexcept;

    // 강제 완료다(UE HandleCompletion(true)): Complete로 두고 생성 요청을 비운다. 입자 버퍼
    // 비우기는 PU5b3가 더한다. Disabled는 그대로 둔다.
    void HandleCompletion() noexcept;

    PlumeExecutionState state_ = PlumeExecutionState::Active;
    Array<PlumeSpawnRequest> spawnRequests_;
    PlumeEngineEmitterFrame frame_;
};

} // namespace rocks
