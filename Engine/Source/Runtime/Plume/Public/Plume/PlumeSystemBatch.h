#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeBatchTickArgs.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEmitterScripts.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumeParameterColumns.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <PlumeVm/PlumeVmProgram.h>

namespace rocks {

struct PlumeCompiledSystemData;

// 같은 컴파일 결과의 시스템 인스턴스 묶음이다(UE FNiagaraSystemSimulation — Docs/Design/Plume/
// 08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.6절). 시스템 생성·갱신 프로그램, 인스턴스
// 데이터셋(행 = Running 인스턴스), 매개변수 열 둘, 이미터마다 입자 스크립트(PlumeEmitterScripts),
// 인스턴스를 가진다. Tick은 프레임 값 모으기 → 매개변수 채우기 → 시스템 생성(새 인스턴스) → 시스템
// 갱신(새 행은 짧은 갱신) → 결과 옮기기 → 이미터 tick(입자 갱신·생성 — dt ≥ 1e-8일 때) → 완료
// 처리를 돈다. 호스트(PlumeSimulationHost)가 만든 묶음은 호스트 난수 stream을 쓴다.
//
// 사용 예:
//   auto batch = PlumeSystemBatch::Create(settings);
//   RandomStream stream(7, PlumeHostRandomStream);
//   PlumeSystemInstance* instance = batch.Value()->AddInstance({}, stream).Value();
//   PlumeBatchTickArgs args;
//   args.deltaTime = args.worldDeltaTime = 1.0f / 60.0f;
//   batch.Value()->Tick(args);
//   batch.Value()->RemoveInstance(instance);
//
// 오류(Create): compiled 없음·이미터 설정 수가 다름 InvalidArgument, 프로그램 적재 실패·데이터셋
// 수·uniform 수·매개변수 layout·인스턴스 열을 다 쓰지 않는 시스템 스크립트·제어 열이 어긋남
// CorruptData, 외부 함수가 있는 프로그램 Unsupported(PU7), 입력 계획 오류(PlumeScriptInputPlan),
// 입자 스크립트 오류(PlumeEmitterScripts::Load — Active로 시작하는 이미터만 읽는다), OutOfMemory.
// GPU·보간 생성 이미터는 Disabled로 두고 경고 로그를 한 번 낸다. 이미터 실행 실패는 그 이미터만
// Disabled와 경고 한 번이다(PlumeEmitterInstance).
// 실행 중 실패는 묶음 Disabled(모든 인스턴스 실제 Disabled·요청 Complete·이미터 강제 완료·묶음
// 밖, 데이터셋 행 0)와 경고 한 번이고 Tick은 성공이다.
// 수명: settings.compiled와 이미터 설정의 estimate는 묶음보다 오래 살아야 한다. 인스턴스 포인터는
// RemoveInstance나 묶음이 없어질 때까지 유효하다. 스레드: 한 스레드에서 쓴다.
class ROCKS_PLUME_API PlumeSystemBatch {
public:
    PlumeSystemBatch() noexcept;
    ~PlumeSystemBatch() noexcept;

    PlumeSystemBatch(const PlumeSystemBatch&) = delete;
    PlumeSystemBatch& operator=(const PlumeSystemBatch&) = delete;

    static Result<UniquePtr<PlumeSystemBatch>>
    Create(const PlumeSystemSimSettings& settings) noexcept;

    // 인스턴스를 만들어 활성한다(UE Init → Reset(ReInit) — 8.17.4절: PendingSpawn, 다음 Tick에
    // 생성). stream은 호스트 난수다(8.16.4절 — 이미터 InstanceSeed를 slot 차례로, 그다음 인스턴스
    // 시드). 인스턴스가 기억해 다시 활성할 때도 쓰므로 인스턴스보다 오래 살아야 한다. 모든 이미터가
    // Disabled면 곧바로 Complete이고 묶음 밖(None)이다. 오류: 묶음 Disabled WrongContext, User
    // 기본값 크기가 타입과 다름 InvalidArgument, OutOfMemory(모두 인스턴스를 만들지 않는다).
    Result<PlumeSystemInstance*> AddInstance(const PlumeInstanceSimSettings& instanceSettings,
                                             RandomStream& stream) noexcept;

    // 호스트 난수 stream으로 더한다(PlumeSimulationHost::AddSystem이 만든 묶음). 오류: 호스트 없이
    // 만든 묶음 WrongContext, 그 밖은 두 인자 꼴과 같다.
    //   auto instance = host.AddSystem(settings).Value()->AddInstance({});
    Result<PlumeSystemInstance*>
    AddInstance(const PlumeInstanceSimSettings& instanceSettings) noexcept;

    // 인스턴스를 지운다(Running이면 데이터셋 행을 마지막 행과 바꿔 지운다). 알리지 않고, 대기 중인
    // 알림도 빠진다. 완료 알림 안에서 부르면 객체 소멸은 알림이 끝난 뒤다(포인터는 곧바로 무효로
    // 본다). 행 지우기가 실패하면 묶음 Disabled(경고 한 번 — 다른 인스턴스는 마무리·알림)이고
    // 인스턴스는 그래도 지운다(8.17.8절). 오류: 이 묶음 것이 아님·이미 지움 NotFound.
    Result<void> RemoveInstance(PlumeSystemInstance* instance) noexcept;

    // 프레임 하나를 돈다. 완료 처리는 앞 행부터 보고, 끝난 행 자리로 마지막 행을 옮겨 같은 번호로
    // 다시 본다(인스턴스의 행 번호가 바뀐다). 실제 상태가 Complete·Disabled이거나 이미터가 모두
    // Complete·Disabled인 인스턴스가 끝난다(실제·요청 Complete, 이미터 강제 완료, 묶음 밖).
    // 상태를 다 바꾼 뒤 완료 알림을 생긴 차례로 부른다(8.17.6절).
    // 오류: deltaTime·worldDeltaTime이 음수·NaN·무한 InvalidArgument(아무것도 바꾸지 않는다), 완료
    // 알림 안에서 부름·호스트가 다른 묶음을 도는 중(호스트 묶음) WrongContext. 실행 실패는 오류가
    // 아니라 묶음 Disabled로 알린다.
    Result<void> Tick(const PlumeBatchTickArgs& args) noexcept;

    // 실행 실패로 묶음이 꺼졌는가(그 뒤 Tick은 아무것도 하지 않고 AddInstance는 WrongContext다.
    // 다시 켜는 길은 없다 — 새 묶음을 만든다).
    bool IsDisabled() const noexcept;

    // 이 묶음이 돈 프레임 수다(인스턴스가 있어 시스템 스크립트를 돈 프레임 — 시스템 VM seed).
    uint32 TickCount() const noexcept;

    // Running 인스턴스(데이터셋 행 차례)와 PendingSpawn 수다. Running(row)의 전제: row <
    // RunningCount()(행 번호는 완료 처리·RemoveInstance가 바꾼다 — Tick이나 RemoveInstance 뒤에
    // 다시 읽는다).
    //   for (usize row = 0; row < batch->RunningCount(); ++row) { batch->Running(row)->Age(); }
    usize RunningCount() const noexcept;
    PlumeSystemInstance* Running(usize row) const noexcept;
    usize PendingCount() const noexcept;

    // 일시정지 인스턴스 수다(Paused + PendingSpawnPaused — 8.17.7절).
    usize PausedCount() const noexcept;

    // 인스턴스 데이터셋이다(현재 버퍼 행 = Running 차례 — 시험·디버거가 열 값을 읽는다). 참조는
    // 묶음과 같이 산다. 버퍼 포인터는 Tick과 행을 빼거나 붙이는 API(RemoveInstance·Activate·
    // Deactivate(true)·Disabled 요청·SetPaused)에서 바뀔 수 있다 — 그 뒤 다시 읽는다. 묶음 Disabled
    // 때 빈 버퍼를 잡지 못했으면(읽는 쪽이 버퍼를 다 쥠 — 경고) 현재 버퍼가 없다(nullptr).
    const ParticleSet& InstanceData() const noexcept;

    // 일시정지 셋이다(Paused 인스턴스 행 — 열 layout은 InstanceData와 같다. 시험·디버거용). 참조는
    // 묶음과 같이 산다. 버퍼 포인터는 SetPaused와 Paused 인스턴스를 빼는 API에서 바뀐다. 묶음
    // Disabled 때 빈 버퍼를 잡지 못했으면(경고) 현재 버퍼가 없다(nullptr).
    const ParticleSet& PausedData() const noexcept;

    // 만들 때 받은 컴파일 결과다(settings.compiled — 묶음보다 오래 산다).
    const PlumeCompiledSystemData& Compiled() const noexcept;

private:
    friend class PlumeSimulationHost;
    friend class PlumeSystemInstance;

    Result<void> Initialize(const PlumeSystemSimSettings& settings) noexcept;
    Result<void> InitializeUsers(PlumeSystemInstance& instance) noexcept;
    Result<void> BuildEmitters(PlumeSystemInstance& instance) noexcept;
    Result<void> ActivateInstance(PlumeSystemInstance& instance, PlumeResetMode mode) noexcept;
    // ActivateInstance의 상태 부분이다(알림을 돌리지 않는다 — tick 안 tile 재설정이 쓴다).
    Result<void> ResetInstance(PlumeSystemInstance& instance, PlumeResetMode mode) noexcept;
    void DeactivateInstance(PlumeSystemInstance& instance, bool immediate) noexcept;
    void RequestInstanceState(PlumeSystemInstance& instance, PlumeExecutionState state) noexcept;
    Result<void> PauseInstance(PlumeSystemInstance& instance, bool paused) noexcept;
    // Running 행 index를 지우고(마지막 행이 옮겨 온다) 그 인스턴스 위치를 next로 둔다. 오류:
    // RemoveRowSwap 오류(아무것도 바꾸지 않는다).
    Result<void>
    RemoveRunningRow(usize index,
                     PlumeSystemInstanceState next = PlumeSystemInstanceState::None) noexcept;
    // 행 목록 rows의 index를 지우고 마지막 원소를 그 자리로 옮긴다(데이터셋 RemoveRowSwap과 같은
    // 차례 — 옮겨 온 인스턴스의 행 번호를 고친다). 지운 인스턴스를 돌려준다.
    static PlumeSystemInstance* RemoveListRow(Array<PlumeSystemInstance*>& rows,
                                              usize index) noexcept;
    // 행 없는 목록(대기·대기 일시정지)에서 instance를 바꿔 지운다(UE RemoveAtSwap).
    static void RemoveFromList(Array<PlumeSystemInstance*>& list,
                               const PlumeSystemInstance& instance) noexcept;
    // 일시정지 셋 행 index를 지운다(RemoveRunningRow와 같은 규칙).
    Result<void>
    RemovePausedRow(usize index,
                    PlumeSystemInstanceState next = PlumeSystemInstanceState::None) noexcept;
    // 묶음 목록에서 뺀다(None으로). 행 지우기가 실패하면 묶음 Disabled로 두고 거짓이다.
    bool LeaveLists(PlumeSystemInstance& instance) noexcept;
    void TickFrame(const PlumeBatchTickArgs& args) noexcept;
    Result<void> GatherFrame(PlumeSystemInstance& instance, const PlumeBatchTickArgs& args,
                             int32 runningBefore) noexcept;
    // 공간 값(PlumeSystemBatchSpace.cpp — Docs/Design/Plume/08-Simulation/
    // 08.19-Pu5eSpaceAndBounds.ko.md). 모으기의 소유자 부분(첫 모으기 tile 포함, 8.19.2절).
    // 오류는 ShiftTile 오류다(묶음 Disabled로 둔다).
    Result<void> GatherOwner(PlumeSystemInstance& instance, float deltaTime) noexcept;
    // 지금 tile로 상대 변환과 frame_ 소유자 변환·tile 값을 다시 쓴다(속도·이전 위치는 그대로).
    void WriteOwnerTransform(PlumeSystemInstance& instance) noexcept;
    // tile 옮기기 루틴(8.19.2절 — 이전 위치·이전 프레임 사본·User 원점·인스턴스 행·세계 공간
    // 입자 position 열, tile ← newTile). 읽기 참조가 있는 버퍼는 먼저 새 버퍼로 바꾼다.
    // 오류: ParticleSet::MakeCurrentWritable 오류(이때는 아무것도 옮기지 않는다).
    Result<void> ShiftTile(PlumeSystemInstance& instance, const Vec3& newTile) noexcept;
    // Running 인스턴스의 tile 판정 패스와 그 뒤 재설정(8.19.3절).
    void RecacheTiles(const PlumeBatchTickArgs& args) noexcept;
    // 인스턴스 tick 끝 시스템 경계(8.19.4절).
    void UpdateSystemBounds(PlumeSystemInstance& instance, const PlumeBatchTickArgs& args) noexcept;
    // ReInit 활성화 경계(UE InitEmitters).
    PlumeBounds InitialBounds() const noexcept;
    Result<void> FillParameters() noexcept;
    Result<void> RunSpawn(int32 existing, int32 spawnCount) noexcept;
    Result<void> RunUpdate(int32 existing, int32 spawnCount) noexcept;
    Result<void> Execute(const PlumeVmProgram& program, Span<const uint32> uniforms,
                         const PlumeVmDataSetBinding& instances,
                         const PlumeParameterColumns& parameters, bool hasParameters,
                         int32 inputOffset, int32 rowCount, uint32 run) noexcept;
    void TransferResults() noexcept;
    void TickEmitters(const PlumeBatchTickArgs& args) noexcept;
    Result<void> CompleteInstances() noexcept;
    static bool InstanceFinished(const PlumeSystemInstance& instance) noexcept;
    // 인스턴스 위치를 바꾼다(8.17.2절 전이 표 — 표 밖 전이는 Fatal).
    static void SetInstanceState(PlumeSystemInstance& instance,
                                 PlumeSystemInstanceState state) noexcept;
    // UE Complete(external)의 목록 밖 부분(8.17.6절): 상태·이미터 완료·알림 대기열에 넣기.
    void FinishInstance(PlumeSystemInstance& instance, bool external) noexcept;
    void CancelNotification(PlumeSystemInstance& instance) noexcept;
    // 알림 대기열을 비운다(이미 비우는 중이면 아무것도 하지 않는다). 알림 중 지운 인스턴스를
    // 없앤다.
    void DispatchNotifications() noexcept;
    void Disable(StringView reason, ErrorCode error) noexcept;

    const PlumeCompiledSystemData* compiled_ = nullptr;
    bool determinism_ = false;
    int32 randomSeed_ = 0;
    String name_;
    bool supportLargeWorld_ = true;
    PlumeLwcTileUpdateMode lwcTileUpdateMode_ = PlumeLwcTileUpdateMode::Rebase;
    bool initialOwnerVelocityFromActor_ = true;
    PlumeBounds systemFixedBounds_;
    Array<PlumeSystemInstance*> tileResets_; // tile 판정이 재설정할 인스턴스(RecacheTiles 안에서만)
    Array<String> userNames_;
    Array<PlumeTypeId> userTypes_;
    Array<Array<uint8>> userValues_;
    Array<PlumeEmitterSimSettings> emitterSettings_;
    Array<PlumeExecutionState> emitterInitialStates_;
    PlumeVmProgram spawnProgram_;
    PlumeVmProgram updateProgram_;
    Array<PlumeScriptInputPlan> plans_; // 0 생성, 1 갱신
    Array<uint32> spawnUniforms_;
    Array<uint32> updateUniforms_;
    Array<uint32> shortUniforms_;
    PlumeParameterColumns spawnParameters_;
    PlumeParameterColumns updateParameters_;
    ParticleSet instanceData_;
    // 이미터마다 입자 스크립트다(Active로 시작하지 않는 이미터는 비어 있다). 인스턴스의 이미터가
    // 가리키므로 instances_보다 앞에 두어 나중에 없어지게 한다.
    Array<UniquePtr<PlumeEmitterScripts>> emitterScripts_;
    Array<UniquePtr<PlumeSystemInstance>> instances_;
    Array<PlumeSystemInstance*> running_;
    Array<PlumeSystemInstance*> pending_;
    // 일시정지 인스턴스다(Paused는 일시정지 셋 행 차례, PendingSpawnPaused는 일시정지한 차례).
    ParticleSet pausedData_;
    Array<PlumeSystemInstance*> paused_;
    Array<PlumeSystemInstance*> pendingPaused_;
    uint32 tickCount_ = 0;
    bool disabled_ = false;
    // Tick 동안의 VM 실행 옵션이다(PlumeBatchTickArgs에서 옮긴다).
    PlumeVmExecuteOptions vmOptions_;
    WorkerScheduler* scheduler_ = nullptr;
    // 호스트 난수 stream이다(호스트가 만든 묶음 — 호스트가 묶음보다 오래 산다).
    RandomStream* hostRandom_ = nullptr;
    // 이 묶음을 가진 호스트다(호스트가 만든 묶음 — 호스트 Tick 중 다른 묶음의 Tick을 막는다).
    const PlumeSimulationHost* host_ = nullptr;
    PlumeSystemInstance* notifyHead_ = nullptr; // 알림 대기열(인스턴스를 잇는 이중 연결 목록)
    PlumeSystemInstance* notifyTail_ = nullptr;
    bool dispatching_ = false;
    usize removedCount_ = 0; // 알림 중 지워 소멸을 미룬 인스턴스 수
};

} // namespace rocks
