#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEngineEmitterFrame.h>
#include <Plume/PlumeEventSpawnEntry.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumePortSpawnEntry.h>
#include <Plume/PlumePortSpawnSink.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSpawnRequest.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

class PlumeEmitterScripts;
struct PlumeEmitterBoundsInputs;

// 시스템 인스턴스 안 이미터 하나다(UE FNiagaraEmitterInstanceImpl — Docs/Design/Plume/
// 08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.6·8.16.7·8.16.8절). 실행 상태·생성 요청·엔진
// 프레임 값과 CPU 입자 데이터셋, 이벤트 생성기마다 이벤트 데이터셋(08.21.5절)을 가진다. 묶음이
// 프레임마다 결과 옮기기 뒤 PreTick → Tick(입자 갱신 → 생성 → 이벤트 생성 → 버퍼 교체 → 이벤트
// 처리기)을 컴파일 실행 순서(emitterOrder)로 돈다.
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

    // 이벤트 생성기 수와 생성기 하나의 이벤트 데이터셋이다(컴파일 eventGenerators 차례 —
    // 08.21.5절). 현재 버퍼가 지난 Tick에 쓴 이벤트다(쉬는 이미터는 비운다). 받는 이미터의 처리기가
    // 읽기 참조를 잡고 읽는다. 전제: index < EventGeneratorCount(). 참조는 이미터와 같이 산다.
    // 예: `for (usize i = 0; i < emitter.EventGeneratorCount(); ++i) { const ParticleSet& events =
    // emitter.Events(i); }` — 디버거·시험이 이번 tick에 쓴 이벤트 수를 본다.
    usize EventGeneratorCount() const noexcept;
    const ParticleSet& Events(usize index) const noexcept;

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

    // 묶은 입자 스크립트를 같은 컴파일 결과의 다른 묶음 것으로 바꾼다(PlumeSimulationHost::
    // MoveInstance — 원래 묶음이 먼저 없어져도 가리키지 않게, 8.22.2절). 입자·uniform은 그대로다.
    // 할당 추정이 다르면 옛 추정의 기록을 지우고 새 추정에 지금까지의 최대 할당을 알린다.
    void RebindScripts(const PlumeEmitterScripts& scripts) noexcept;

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

    // UE Tick(8.16.7절 3–8단계, 이벤트는 08.21.5절 1–8단계). emitters는 같은 시스템 인스턴스의
    // 이미터 전부(slot 차례 — 처리기가 원천 생성기를 컴파일 slot으로 찾는다)다. sources.frame은
    // 시스템 인스턴스 프레임 값이고 slot은 그 안 이 이미터 원소다(실행마다 고쳐 쓴다). 실행 실패는
    // 이 이미터 Disabled·버퍼 비움·경고 한 번이다. bounds는 끝까지 돈 Tick 끝의 경계 계산 값이다(UE
    // PostTick).
    void Tick(float deltaTime, Span<const UniquePtr<PlumeEmitterInstance>> emitters,
              const PlumeScriptInputSources& sources, PlumeEngineEmitterFrame& slot,
              const PlumeVmExecuteOptions& options, WorkerScheduler* scheduler,
              const PlumeEmitterBoundsInputs& bounds) noexcept;

    // 생성기 이벤트 데이터셋을 모두 비운다(행 0 — 이번 tick Tick하지 않는 이미터와 입자 비우기
    // 자리, 08.21.5절 지우기). 이미 비었으면 아무것도 하지 않는다.
    void ClearEvents() noexcept;

    // UE PostTick 경계 부분(8.19.4절 우선순위). frame은 이번 프레임 시스템 인스턴스 값이다.
    void UpdateBounds(const PlumeEmitterBoundsInputs& inputs,
                      const PlumeEngineFrame& frame) noexcept;

    // 입자 스크립트 script(PlumeEmitterSpawnScript 등)의 프로그램을 bindings(데이터셋 번호 차례)와
    // 그 스크립트의 포트 결합(PortBindings)으로 실행하고 입자 데이터셋 0에 남긴 행 수를 돌려준다.
    // report가 있으면 실행 보고(이벤트 데이터셋 남긴 수)를 둔다.
    Result<int32> Execute(usize script, Span<const uint32> uniforms,
                          Span<const PlumeVmDataSetBinding> bindings, int32 rowCount, uint32 run,
                          const PlumeVmExecuteOptions& options, WorkerScheduler* scheduler,
                          PlumeVmExecutionReport* report = nullptr) noexcept;

    // 이벤트(PlumeEmitterInstanceEvents.cpp — 08.21.5절):
    // 생성기 이벤트 데이터셋·처리기 uniform을 만든다. 오류: OutOfMemory.
    Result<void> InitializeEvents(const PlumeEmitterScripts& scripts) noexcept;
    // 2단계: 처리기마다 원천 생성기 현재 버퍼를 잡고(읽기 참조) SpawnedParticles 생성 목록을
    // 만든다. 반환은 이벤트 생성 합계(Capped)다.
    int64 GrabEventSources(Span<const UniquePtr<PlumeEmitterInstance>> emitters) noexcept;
    // 8단계: 잡은 원천 버퍼의 읽기 참조를 놓는다(모든 return 길에서 부른다).
    void ReleaseEventSources() noexcept;
    // 4단계: 생성기마다 새 쓰기 버퍼를 연다(크기 = 생성에서 씀 spawnRows + 갱신에서 씀 updateRows).
    // 오류: BeginSimulate·Allocate 오류(연 버퍼는 닫는다).
    Result<void> BeginEvents(int32 updateRows, int32 spawnRows) noexcept;
    // 쓰기 버퍼를 닫는다. commit이면 모은 행 수로 현재가 되고, 아니면 버린다.
    void EndEvents(bool commit) noexcept;
    // 생성(spawn)·갱신 실행 바인딩 bindings_를 만든다: 0은 particle, 그 스크립트가 쓰는 생성기
    // 데이터셋은 지금까지 모은 행 뒤.
    void BindWriterEvents(const PlumeVmProgram& program, bool spawn,
                          const PlumeVmDataSetBinding& particle) noexcept;
    // 실행 보고의 생성기 데이터셋 남긴 수를 모은다. 오류: CorruptData(실행 행 수 초과).
    Result<void> CountWriterEvents(bool spawn, const PlumeVmExecutionReport& report,
                                   int32 rowCount) noexcept;
    // 처리기 실행 바인딩 bindings_를 만든다: 0은 particle, ReadEvent가 있으면 1은 원천 버퍼 row행.
    void BindHandler(usize handler, const PlumeVmDataSetBinding& particle, int32 row) noexcept;
    // 처리기 uniform에 이번 실행 엔진 값(ExecutionCount = count, 생성 값 0)을 다시 채운다.
    Span<uint32> RefillHandlerUniforms(usize handler, int32 count,
                                       const PlumeScriptInputSources& sources,
                                       PlumeEngineEmitterFrame& slot) noexcept;
    // 6단계(SpawnedParticles 처리기)·7단계(EveryParticle 처리기)다. eventSpawnStart는 이벤트 생성
    // 입자의 첫 행이다. 오류: 버퍼·실행 오류(이미터는 호출자가 끈다).
    Result<void> RunSpawnedHandlers(int32 eventSpawnStart, const PlumeScriptInputSources& sources,
                                    PlumeEngineEmitterFrame& slot,
                                    const PlumeVmExecuteOptions& options,
                                    WorkerScheduler* scheduler) noexcept;
    Result<void> RunEveryParticleHandlers(const PlumeScriptInputSources& sources,
                                          PlumeEngineEmitterFrame& slot,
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
    // 이벤트(08.21.5절): 생성기마다 데이터셋과 이번 tick 모은 행 수, 처리기 uniform(처리기 차례로
    // 이어 붙임 — handlerUniformStarts_가 처리기마다 첫 slot, 끝에 전체 수), 처리기마다 잡은 원천
    // 버퍼(없으면 nullptr), 생성 목록, 실행 바인딩 scratch다.
    Array<UniquePtr<ParticleSet>> eventSets_;
    Array<int32> eventCounts_;
    Array<uint32> handlerUniforms_;
    Array<usize> handlerUniformStarts_;
    Array<ParticleBuffer*> grabbed_;
    Array<PlumeEventSpawnEntry> eventSpawns_;
    // 포트 생성 목록과 그 실행을 알릴 곳이다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.15-Pu11c1ChannelPorts.ko.md 12.15.7절 — 묶음이 step마다 채우고 tick 동안 sink를 둔다).
    Array<PlumePortSpawnEntry> portSpawns_;
    PlumePortSpawnSink* portSpawnSink_ = nullptr;
    bool eventSpawnWarned_ = false; // 생성 목록 메모리 부족 경고를 냈다(이미터 객체마다 한 번)
    Array<PlumeVmDataSetBinding> bindings_;
    bool eventsOpen_ = false;
    // 입자 스크립트마다(PlumeEmitterSpawnScript 등 번호) 포트 결합 테이블이다(외부 함수 선언 차례 —
    // Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.5절). 시스템 묶음이 포트
    // 데이터를 초기화한 뒤 채우고 해제 때 비운다(UE FNiagaraScriptExecutionContext::FunctionTable).
    Array<Array<PlumeVmBoundExternal>> portBindings_;
};

} // namespace rocks
