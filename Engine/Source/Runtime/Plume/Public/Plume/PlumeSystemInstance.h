#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeSystemInstanceState.h>

namespace rocks {

class PlumeSystemBatch;

// 시스템 인스턴스 하나다(UE FNiagaraSystemInstance — Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.6절). 묶음(PlumeSystemBatch::AddInstance)이 만들고 소유한다.
// 인스턴스 데이터셋 행 하나, User 저장소, 변환, 이미터 인스턴스를 가진다.
//
// 사용 예:
//   PlumeSystemInstance* instance = batch->AddInstance({}, stream).Value();
//   instance->Users().SetFloat("User.Rate", 30.0f);
//   instance->SetTransform(transform);
//   batch->Tick(args);
//   if (instance->ActualExecutionState() == PlumeExecutionState::Complete) { ... }
//
// 수명: 묶음이 RemoveInstance로 지울 때까지 유효하다. 스레드: 묶음 스레드에서 쓴다.
class ROCKS_PLUME_API PlumeSystemInstance {
public:
    PlumeSystemInstance() noexcept;

    PlumeSystemInstance(const PlumeSystemInstance&) = delete;
    PlumeSystemInstance& operator=(const PlumeSystemInstance&) = delete;

    // 묶음 안 위치(None·PendingSpawn·Running)다.
    PlumeSystemInstanceState State() const noexcept;

    // 실제 실행 상태다(UE ActualExecutionState — 시스템 스크립트의 System.ExecutionState가 정한다.
    // Disabled는 재초기화(PU5c) 전까지 벗어나지 않는다).
    PlumeExecutionState ActualExecutionState() const noexcept;

    // 요청 실행 상태다(Engine.Owner.ExecutionState — 기본 Active. 요청 API는 PU5c).
    PlumeExecutionState RequestedExecutionState() const noexcept;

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

private:
    friend class PlumeSystemBatch;

    // UE SetActualExecutionState: Disabled면 바꾸지 않고, Active로 바뀌는 순간 Disabled 아닌
    // 이미터를 모두 Active로 둔다.
    void SetActualExecutionState(PlumeExecutionState state) noexcept;

    PlumeSystemBatch* batch_ = nullptr;
    PlumeSystemInstanceState state_ = PlumeSystemInstanceState::None;
    PlumeExecutionState actual_ = PlumeExecutionState::Active;
    PlumeExecutionState requested_ = PlumeExecutionState::Active;
    Transform transform_;
    PlumeEngineFrame frame_;
    PlumeParameterStore users_;
    Array<int32> userIndices_;
    Array<uint8> userWarnings_;
    Array<UniquePtr<PlumeEmitterInstance>> emitters_;
    Array<PlumeEngineEmitterFrame> emitterFrames_;
    float age_ = 0.0f;
    int32 tickCount_ = 0;
    int32 randomSeed_ = 0;
    int32 randomSeedOffset_ = 0;
    int32 row_ = -1;
};

} // namespace rocks
