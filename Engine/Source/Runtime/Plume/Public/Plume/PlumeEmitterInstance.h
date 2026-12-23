#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEngineEmitterFrame.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSpawnRequest.h>
#include <PlumeVm/PlumeVmExecution.h>

namespace rocks {

class PlumeEmitterScripts;
struct PlumeEmitterBoundsInputs;

// 시스템 인스턴스 안 이미터 하나다(UE FNiagaraEmitterInstanceImpl — Docs/Design/Plume/
// 08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.6·8.16.7·8.16.8절). 실행 상태·생성 요청·엔진
// 프레임 값과 CPU 입자 데이터셋을 가진다. 묶음이 프레임마다 결과 옮기기 뒤 PreTick → Tick(입자 갱신
// → 생성 → 버퍼 교체)을 돈다.
//
// 사용 예:
//   const PlumeEmitterInstance& emitter = instance->Emitter(0);
//   const ParticleBuffer* particles = emitter.Particles().CurrentData(); // 지난 tick 결과
//   for (int32 row = 0; row < emitter.NumParticles(); ++row) { ... }
//
// 수명: 시스템 인스턴스가 소유한다. 상태를 바꾸는 함수는 묶음·시스템 인스턴스만 부른다(호스트가
// Disabled를 풀거나 생성 요청 수를 생성 정보 열 수와 다르게 두지 못하게). 처음부터 Disabled인
// 이미터(꺼짐·GPU·보간 생성 설정과 컴파일 결과 불일치)는 입자 데이터셋이
// 없다(Particles().CurrentData()가 nullptr, 입자 수 0). 스레드: 시스템 인스턴스와 같은 스레드에서
// 쓴다.
class ROCKS_PLUME_API PlumeEmitterInstance {
public:
    PlumeEmitterInstance() noexcept;
    ~PlumeEmitterInstance() noexcept;

    PlumeEmitterInstance(const PlumeEmitterInstance&) = delete;
    PlumeEmitterInstance& operator=(const PlumeEmitterInstance&) = delete;

    // 실행 상태다. Disabled는 인스턴스 ReInit(PlumeSystemInstance::Activate) 전까지 벗어나지
    // 않는다(UE SetExecutionState).
    PlumeExecutionState ExecutionState() const noexcept;

    // Complete 또는 Disabled다(UE IsComplete — 결과 옮기기가 건너뛴다).
    bool IsComplete() const noexcept;

    // 생성 요청이다(생성 정보 열 수만큼 — 결과 옮기기가 채우고 완료하면 0이다).
    Span<const PlumeSpawnRequest> SpawnRequests() const noexcept;

    // 엔진 값(Engine.Emitter.*·Emitter.*)이다. age·totalSpawnedParticles·numParticles는 마지막
    // tick 끝 값이다.
    const PlumeEngineEmitterFrame& Frame() const noexcept;

    // 입자 데이터셋이다(현재 버퍼 = 지난 tick 결과. 렌더러는 읽기 참조를 잡고 읽는다 —
    // ParticleBuffer). 참조는 이미터와 같이 산다.
    const ParticleSet& Particles() const noexcept;

    // 현재 버퍼 입자 수다(데이터셋이 없으면 0).
    int32 NumParticles() const noexcept;

    // PreTick 수다(UE TickCount — 입자 VM seed·acquire tag. 첫 tick 뒤 1).
    uint32 TickCount() const noexcept;

    // 이미터 경계다(UE CachedBounds — Docs/Design/Plume/08-Simulation/
    // 08.19-Pu5eSpaceAndBounds.ko.md 8.19.4절). 끝까지 돈 Tick마다 우선순위(실행 중 이미터 고정
    // 경계 → 시스템 고정 경계 → Fixed 모드 경계 → Dynamic 계산 → Programmable 무효)로 다시
    // 정한다. 소유자 로컬 공간이다(세계 공간 Dynamic 결과는 소유자 WorldToLocal로 옮김). 조기
    // return한 Tick(완료·입자 없음 등)은 지난 값을 두고, 재설정이 지운다(무효).
    const PlumeBounds& Bounds() const noexcept;

    // Bounds()가 Dynamic 계산 결과다(UE bCachedBoundsDynamic — 시스템 경계 합치기가 동적·고정을
    // 나눈다).
    bool BoundsDynamic() const noexcept;

private:
    friend class PlumeSystemBatch;
    friend class PlumeSystemInstance;

    void SetExecutionState(PlumeExecutionState state) noexcept;

    // 처음 상태를 정한다(초기화 — Disabled도 바꿀 수 있다).
    void InitializeState(PlumeExecutionState state) noexcept;

    // 입자 스크립트를 묶고 입자 데이터셋·uniform을 만든다(처음 상태가 Active인 이미터만).
    // 최대 할당 기록은 추정값으로 시작한다. 오류: OutOfMemory.
    Result<void> InitializeParticles(const PlumeEmitterScripts& scripts) noexcept;

    Span<PlumeSpawnRequest> MutableSpawnRequests() noexcept;

    // 생성 요청 수를 정하고 모두 0으로 둔다. 오류: OutOfMemory.
    Result<void> ResetSpawnRequests(usize count) noexcept;

    PlumeEngineEmitterFrame& MutableFrame() noexcept;

    // 강제 완료다(UE HandleCompletion(true)): Disabled면 아무것도 하지 않고, 아니면 Complete로 두고
    // 생성 요청과 입자 버퍼를 비운다.
    void HandleCompletion() noexcept;

    // 재설정이다(UE ResetSimulation — 8.17.4절): 나이·tick 수 0, InstanceSeed = instanceSeed.
    // Disabled면 거기까지다. 아니면 Active로 두고, killExisting이면 입자를 비우고 생성 누계를 0으로
    // 둔다.
    void ResetSimulation(bool killExisting, int32 instanceSeed) noexcept;

    // Disabled 요청의 정리다(PUD138 — UE Cleanup은 이미터를 없앤다): 입자와 생성 요청을 비우고
    // Disabled로 둔다.
    void DisableAndClear() noexcept;

    // 이번 프레임 tick할 이미터인가(UE ShouldTick — Active이거나 입자가 있다. 입자 데이터셋이
    // 없으면 거짓).
    bool ShouldTick() const noexcept;

    // UE PreTick: Complete·Disabled가 아니면 tick 수 += 1, acquire tag = tick 수.
    void PreTick() noexcept;

    // UE Tick(8.16.7절 3–8단계). sources.frame은 시스템 인스턴스 프레임 값이고 slot은 그 안 이
    // 이미터 원소다(실행마다 고쳐 쓴다). 실행 실패는 이 이미터 Disabled·버퍼 비움·경고 한 번이다.
    // bounds는 끝까지 돈 Tick 끝의 경계 계산 값이다(UE PostTick).
    void Tick(float deltaTime, const PlumeScriptInputSources& sources,
              PlumeEngineEmitterFrame& slot, const PlumeVmExecuteOptions& options,
              WorkerScheduler* scheduler, const PlumeEmitterBoundsInputs& bounds) noexcept;

    // UE PostTick 경계 부분(8.19.4절 우선순위). frame은 이번 프레임 시스템 인스턴스 값이다.
    void UpdateBounds(const PlumeEmitterBoundsInputs& inputs,
                      const PlumeEngineFrame& frame) noexcept;

    Result<int32> Execute(const PlumeVmProgram& program, Span<const uint32> uniforms,
                          const PlumeVmDataSetBinding& binding, int32 rowCount, uint32 run,
                          const PlumeVmExecuteOptions& options,
                          WorkerScheduler* scheduler) noexcept;
    void FailTick(StringView reason, ErrorCode error) noexcept;
    // 입자 생성 uniform을 이전 값 사본으로 복사한다(보간 생성 — UE CopyCurrToPrev).
    void CopySpawnUniformsToPrevious() noexcept;
    void ResetParticles() noexcept;
    uint64 ReporterKey() const noexcept;

    PlumeExecutionState state_ = PlumeExecutionState::Active;
    Array<PlumeSpawnRequest> spawnRequests_;
    PlumeEngineEmitterFrame frame_;
    const PlumeEmitterScripts* scripts_ = nullptr;
    ParticleSet particles_;
    Array<uint32> spawnUniforms_;
    Array<uint32> updateUniforms_;
    // 보간 생성의 이전 uniform 사본(spawnUniforms_ slot 차례 — 엔진이 아닌 이전 값이 있을 때만).
    Array<uint32> previousSpawnUniforms_;
    uint32 tickCount_ = 0;
    int32 maxAllocation_ = 0;
    bool limitWarned_ = false;
    PlumeBounds bounds_;
    bool boundsDynamic_ = false;
    bool programmableWarned_ = false; // Programmable 경계 경고를 냈다(이미터 객체마다 한 번)
};

} // namespace rocks
