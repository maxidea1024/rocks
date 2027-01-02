#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeBatchTickArgs.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEmitterScripts.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumeParameterColumns.h>
#include <Plume/PlumePortDeferredCalls.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortSpawnSink.h>
#include <Plume/PlumePortTickGroups.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeUserPortChange.h>
#include <Plume/PlumeUserPortView.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <Plume/PlumeTimeSource.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>

namespace rocks {

class PlumePortRuntime;
class PlumeSimulationHost;
struct PlumeCompiledScriptData;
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
// 오류(Create): compiled 없음·이미터 설정 수가 다름·User 선언 객체 칸이 타입 등급과 맞지
// 않음(PU7d3a) InvalidArgument, 프로그램 적재 실패·데이터셋 수·uniform 수·매개변수 layout·인스턴스
// 열을 다 쓰지 않는 시스템 스크립트·제어 열이 어긋남·emitterOrder가 켜진 이미터의 순열이
// 아님(08.21.4절)·외부 함수 선언이 컴파일 externals와 어긋남·포트 근원 타입이 등록표에 없음
// (09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.5절) CorruptData, 포트 테이블(settings.ports)의
// 수·자리가 틀림 InvalidArgument, 시스템 스크립트 공유 포트 결합 실패(Bind 오류 — Error 로그),
// 입력 계획 오류(PlumeScriptInputPlan), 입자 스크립트 오류(PlumeEmitterScripts::Load — Active로
// 시작하는 이미터만 읽는다), OutOfMemory.
//
// 포트(9.10절): 인스턴스마다 포트 데이터 블록을 두고 결합 재설정(활성)에서 초기화·결합, 완료·꺼짐·
// 제거·묶음 파괴에서 해제한다. 초기화·결합·tick 재초기화 실패는 Error 로그와 인스턴스 완료다
// (PUD269). GPU·보간 생성 이미터는 Disabled로 두고 경고 로그를 한 번 낸다.
// 이미터 실행 실패는 그 이미터만 Disabled와 경고 한 번이다(PlumeEmitterInstance).
//
// 실행 중 실패는 묶음 Disabled(모든 인스턴스 실제 Disabled·요청 Complete·이미터 강제 완료·묶음
// 밖, 데이터셋 행 0)와 경고 한 번이고 Tick은 성공이다.
//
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
    // Disabled면 곧바로 Complete이고 묶음 밖(None)이다. 인스턴스 설정의 처음 변환·User 값·warmup
    // override는 활성 전에 둔다(PUD153). 쓸 warmup이 있으면 활성 안에서 warmup하므로 돌아올 때
    // Running·나이 0·tick 수 0이다(08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절).
    // 오류: 묶음 Disabled·solo 묶음 WrongContext, 호스트 없는 묶음에 쓸 warmup이 있음
    // WrongContext, 인스턴스 설정(User 이름·형식·크기, warmup 수 −1 미만·간격 비유한, 변환
    // 비유한, userPorts 수·null — 9.10.3절)이 틀림 InvalidArgument, 처음 값의 Object 원소에 값
    // byte가 있음·DataPort 원소(PU15 전)·값 타입 원소에 object가 있음 InvalidArgument(PU7d3a), User
    // 기본값 크기가 타입과 다름 InvalidArgument, OutOfMemory, warmup 옮기기 오류(모두 인스턴스를
    // 만들지 않는다).
    Result<PlumeSystemInstance*> AddInstance(const PlumeInstanceSimSettings& instanceSettings,
                                             RandomStream& stream) noexcept;

    // 호스트 난수 stream으로 더한다(PlumeSimulationHost::AddSystem이 만든 묶음). 오류: 호스트 없이
    // 만든 묶음 WrongContext, 그 밖은 두 인자 꼴과 같다.
    //   auto instance = host.AddSystem(settings).Value()->AddInstance({});
    Result<PlumeSystemInstance*>
    AddInstance(const PlumeInstanceSimSettings& instanceSettings) noexcept;

    // 인스턴스를 지운다(Running이면 데이터셋 행을 마지막 행과 바꿔 지운다). 알리지 않고, 대기 중인
    // 알림도 빠진다. 완료 알림·묶음 프레임 도중·전진 중에 부르면 객체 소멸은 그 끝 뒤다(포인터는
    // 곧바로 무효로 본다). solo 인스턴스는 instance->Batch()로 지운다(home은 NotFound). 행 지우기가
    // 실패하면 묶음 Disabled(경고 한 번 — 다른 인스턴스는 마무리·알림)이고 인스턴스는 그래도
    // 지운다(8.17.8절). 오류: 이 묶음 것이 아님·이미 지움 NotFound.
    Result<void> RemoveInstance(PlumeSystemInstance* instance) noexcept;

    // 프레임 하나를 돈다(UE Tick_GameThread — Docs/Design/Plume/08-Simulation/
    // 08.20-Pu5fTimeAndDeterminism.ko.md 8.20.2절). 고정 틱 시스템은 budget(지난 남은 시간 + dt)을
    // 고정 간격 step으로 나눠(상한 maxTickSubsteps) 돌고, 아니면 step 하나다(최대 dt로 clamp). step
    // 마다 완료 처리는 앞 행부터 보고, 끝난 행 자리로 마지막 행을 옮겨 같은 번호로 다시
    // 본다(인스턴스의 행 번호가 바뀐다). 실제 상태가 Complete·Disabled이거나 이미터가 모두
    // Complete·Disabled인 인스턴스가 끝난다(실제·요청 Complete, 이미터 강제 완료, 묶음 밖).
    // step마다 상태를 다 바꾼 뒤 완료 알림을 생긴 차례로 부른다(8.17.6절).
    //   PlumeBatchTickArgs args;
    //   args.deltaTime = args.worldDeltaTime = 1.0f / 60.0f;
    //   (void)batch->Tick(args);
    // 오류: args가 PlumeBatchTickArgsValid를 어김 InvalidArgument(아무것도 바꾸지 않는다), 완료
    // 알림 안에서 부름·호스트가 다른 묶음을 도는 중(호스트 묶음)·호스트의 열린 프레임 중(무리
    // tick만 돌린다 — 8.22.2절)·solo 묶음(호스트 ManualTick으로 돈다) WrongContext. 실행 실패는
    // 오류가 아니라 묶음 Disabled로 알린다.
    Result<void> Tick(const PlumeBatchTickArgs& args) noexcept;

    // 실행 실패로 묶음이 꺼졌는가(그 뒤 Tick은 아무것도 하지 않고 AddInstance는 WrongContext다.
    // 다시 켜는 길은 없다 — 새 묶음을 만든다).
    bool IsDisabled() const noexcept;

    // 이 묶음이 돈 step 수다(인스턴스가 있어 시스템 스크립트를 돈 step — 시스템 VM seed. 고정 틱
    // substep마다 1, solo 묶음은 0부터 — 8.20.2절).
    uint32 TickCount() const noexcept;

    // solo 묶음인가(PlumeSimulationHost::SetSolo·전진이 만든 인스턴스 하나짜리 쌍 — 8.20.3절).
    bool IsSolo() const noexcept;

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

    // 고정 틱 간격이다(settings.fixedTick — 없으면 프레임 dt로 돈다, 8.20.2절).
    const Optional<float>& FixedTick() const noexcept;

    // 호스트 무리 번호다(settings.tickGroup — solo 묶음은 home 값, 8.22.2절).
    uint32 TickGroup() const noexcept;

    // 뒤 tick 포트가 미룬 호출을 넣는 보관함이다(Docs/Design/Plume/09-DataPorts/
    // 09.15-Pu8f4ExportPort.ko.md 9.15.5절). 차례: 호스트가 만든 묶음은 호스트 보관함, 아니면
    // settings.deferredCalls, 그것도 없으면 이 묶음의 보관함(묶음과 함께 없어진다 — 남은 호출도
    // 버린다).
    PlumePortDeferredCalls& DeferredCalls() noexcept;

private:
    friend class PlumeSimulationHost;
    friend class PlumeSystemInstance;

    Result<void> Initialize(const PlumeSystemSimSettings& settings) noexcept;
    Result<void> InitializeUsers(PlumeSystemInstance& instance) noexcept;
    // 인스턴스를 컬렉션 저장소에 묶는다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절 — 읽기 풀이·묶을 때 값). 실패하면 인스턴스를
    // 바꾸지 않는다. AddInstance와 SetCollections가 쓴다.
    Result<void>
    BindInstanceCollections(PlumeSystemInstance& instance,
                            Span<const SharedPtr<PlumeCollectionStore>> stores) noexcept;
    // 인스턴스 하나의 채우기 근원이다(엔진 값·User·인스턴스 행·컬렉션 — 컬렉션 근원 byte를 먼저
    // 정한다).
    static PlumeScriptInputSources InstanceSources(PlumeSystemInstance& instance,
                                                   const PlumeEngineFrame& frame,
                                                   Span<const int32> userIndices,
                                                   Span<uint8> userWarnings) noexcept;
    Result<void> BuildEmitters(PlumeSystemInstance& instance) noexcept;
    Result<void> ActivateInstance(PlumeSystemInstance& instance, PlumeResetMode mode) noexcept;
    // ActivateInstance의 상태 부분이다(이 묶음 알림은 돌리지 않는다 — warmup은 solo 묶음 알림을
    // 돌린다). 쓸 warmup이 있으면 solo 묶음을 먼저
    // 만들고 재설정 뒤 내부 전진으로 warmup한다(8.20.3절 — 처리기가 인스턴스를 지우면 돌아온 뒤
    // instance는 없을 수 있다).
    Result<void> ResetInstance(PlumeSystemInstance& instance, PlumeResetMode mode) noexcept;
    // warmup 없는 재설정 본체다(8.17.4절 1–7단계 — tile 재설정은 판정 패스 뒤 warmup을 따로 한다).
    Result<void> ResetInstanceCore(PlumeSystemInstance& instance, PlumeResetMode mode) noexcept;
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
    // 한 프레임이다(TickFrameBody를 TickFrame 깊이로 감싼다 — 깊이 동안 이 묶음의 Tick은 거절,
    // 알림·소멸은 TickStep 끝으로 미룬다, 8.20.3절).
    void TickFrame(const PlumeBatchTickArgs& args) noexcept;
    void TickFrameBody(const PlumeBatchTickArgs& args) noexcept;
    // 인스턴스 하나의 이번 프레임 값을 모은다. stamp는 이 프레임 표지다(tile 재설정 warmup 뒤 아직
    // 모으지 않은 인스턴스를 가린다).
    Result<void> GatherFrame(PlumeSystemInstance& instance, const PlumeBatchTickArgs& args,
                             int32 runningBefore, uint32 stamp) noexcept;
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
    // Running 인스턴스의 tile 판정 패스와 그 뒤 재설정·warmup(8.19.3절, 8.20.3절 — warmup으로
    // Running이 된 인스턴스는 TickFrame이 이어서 모은다).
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
    // 포트 생성 항목을 이미터마다 모은다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.15-Pu11c1ChannelPorts.ko.md 12.15.7절 — 결과 옮기기 뒤, 이미터 tick 앞, step마다). 먼저
    // 모든 이미터의 목록을 비운다. 한 이미터의 모으기가 실패하면 그 목록을 비우고 Error 한 줄이다.
    void CollectPortSpawns() noexcept;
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
    // 시스템 프로그램·입력 계획·매개변수 열·데이터셋·uniform을 compiled_에서 만든다(Initialize와
    // CreateSolo가 같이 쓴다).
    Result<void> InitializeSystemScripts() noexcept;

    // 포트(PlumeSystemBatchPorts.cpp — Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md).
    // User·컬렉션 차례가 없는 근원(Object — 묶음 포트 테이블의 실행 객체를 쓴다)이다.
    static constexpr int32 NoUserIndex = -1;
    // 근원 하나의 인스턴스 데이터 자리(블록 안 offset·크기)·실행 bit·User 차례(User 근원만)·컬렉션
    // 차례와 읽기 풀이 번호(Collection 근원만 — Docs/Design/Plume/12-GameplayIntegration/
    // 12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절, 형식 collectionParameters 번호)다. 둘 다
    // 없으면 Object다.
    struct PortSource {
        uint32 offset = 0;
        uint32 size = 0;
        PlumePortRuntimeFlags runtime = PlumePortRuntimeFlags::None;
        int32 userIndex = NoUserIndex;
        int32 collectionIndex = NoUserIndex;
        int32 collectionRead = NoUserIndex;
    };
    // 시스템 스크립트 인스턴스별 포트 함수 하나의 서술이다(감싸기 CallInstancePort의 userData —
    // 9.10.5절). rows·firstRow는 실행마다 Execute가 둔다(실행 행 r의 인스턴스 = rows[firstRow +
    // r]).
    struct PortCall {
        bool spawn = false;
        uint32 decl = 0;
        PlumeSystemInstance* const* rows = nullptr;
        int32 firstRow = 0;
    };
    // settings.ports를 검사·복사하고 근원 자리·시스템 스크립트 결합 테이블(공유 결합·인스턴스별
    // 서술)을 만든다(Initialize·CreateSolo). 오류: Create 오류 목록의 포트 항목.
    Result<void> InitializePorts(Span<const PlumePortRuntime* const> ports) noexcept;
    // 시스템 스크립트 하나의 결합 테이블을 만든다(공유 결합은 Bind(info, nullptr) — 9.10.5절).
    Result<void> InitializeSystemPortCalls(const PlumeCompiledScriptData& script,
                                           const PlumeVmProgram& program, bool spawn,
                                           Array<PlumeVmBoundExternal>& externals,
                                           Array<PortCall>& calls) noexcept;
    // userPorts의 수·null을 본다(InvalidArgument).
    Result<void> CheckUserPorts(Span<const PlumePortRuntime* const> userPorts) const noexcept;
    // AddInstance가 인스턴스 포트 칸을 잡는다(User 실행 객체 복사·블록·결합 테이블 크기).
    Result<void> PrepareInstancePorts(PlumeSystemInstance& instance,
                                      Span<const PlumePortRuntime* const> userPorts) noexcept;
    // 근원 source의 실행 객체다(Object는 묶음 테이블, User·Collection은 인스턴스의 초기화 기록).
    const PlumePortRuntime* PortRuntime(uint32 source,
                                        const PlumeSystemInstance& instance) const noexcept;
    // 인스턴스의 지금 컬렉션 포트 실행 객체(collectionPorts_)를 묶인 저장소에서 다시 모은다(칸은
    // PrepareInstancePorts가 잡았다 — 잡기 전이면 아무것도 하지 않는다).
    void CollectCollectionPorts(PlumeSystemInstance& instance) const noexcept;
    // 근원 entry의 지금 실행 객체가 초기화 기록과 다른가(User·Collection만 — Object는 거짓).
    bool PortSourceChanged(const PlumeSystemInstance& instance,
                           const PortSource& entry) const noexcept;
    // 지금 실행 객체를 초기화 기록에 옮긴다(User·Collection).
    static void RecordInitPorts(PlumeSystemInstance& instance) noexcept;
    // 실행 객체를 바꾼 뒤 포트 데이터를 맞춘다(SetUserPorts·SetCollections의 공용 뒤처리 —
    // 9.13.5절·12.12.8절). 포트 데이터가 없으면 아무것도 하지 않는다.
    Result<void> ApplyPortChange(PlumeSystemInstance& instance,
                                 PlumeUserPortChange change) noexcept;
    // 근원 source의 인스턴스 데이터다(크기 0이면 null).
    void* PortData(const PlumeSystemInstance& instance, uint32 source) const noexcept;
    // 근원 source의 문맥이다(실행 고정 경계 칸을 쓰기로 내놓으므로 인스턴스는 non-const
    // — 9.12.4절).
    PlumePortInstanceContext PortContext(PlumeSystemInstance& instance,
                                         uint32 source) const noexcept;
    // 포트 데이터를 초기화하고 결합한다(9.10.4절 — 해제된 인스턴스에만). 실패면 Error 로그를
    // 남기고 초기화한 근원을 역순으로 해제한 뒤 거짓이다(인스턴스를 끝내는 것은 부르는 쪽).
    bool InitInstancePorts(PlumeSystemInstance& instance) noexcept;
    // 근원 하나를 0으로 채우고 초기화한다(실패면 Error 로그·거짓, 그 근원은 초기화 안 됨).
    bool InitPortSource(PlumeSystemInstance& instance, uint32 source) noexcept;
    // 인스턴스의 결합(이미터 스크립트·시스템 인스턴스별)을 다시 만든다(실패면 Error 로그·거짓).
    bool BindInstancePorts(PlumeSystemInstance& instance) noexcept;
    Result<PlumeVmBoundExternal> BindPortExternal(PlumeSystemInstance& instance,
                                                  const PlumeCompiledScriptData& script,
                                                  const PlumeVmProgram& program,
                                                  uint32 decl) noexcept;
    // 초기화한 근원을 역순으로 해제하고(User는 초기화 기록의 객체로) 결합을 비운다. 데이터가
    // 없으면 아무것도 하지 않는다.
    void ReleaseInstancePorts(PlumeSystemInstance& instance) noexcept;
    // 인스턴스 하나의 앞·뒤 tick(재초기화 요청 처리 포함 — 9.10.6절). 실패면 Error 로그·거짓.
    bool TickInstancePorts(PlumeSystemInstance& instance, float deltaTime, bool post) noexcept;
    // 앞 tick(실행·생성 대기) 또는 뒤 tick(실행) 한 번이다. 실패한 인스턴스는 모았다가 반복 뒤
    // 목록에서 빼고 끝낸다(external 참). 묶음이 꺼지면 거짓이다.
    bool TickPorts(float deltaTime, bool post) noexcept;
    // 프레임 끝 호출이다(호스트 RunPortFrameEnd — 9.22.4절). 꺼진 묶음·FrameEnd 근원이 없는 묶음은
    // 아무것도 하지 않는다. 실행·생성 대기·일시정지 인스턴스의 살아 있는 FrameEnd 근원을 근원
    // 차례로 부른다(지운 인스턴스·포트 데이터가 없는 인스턴스는 건너뛴다).
    void RunPortFrameEnd() noexcept;
    void FrameEndInstancePorts(PlumeSystemInstance& instance) noexcept;
    // 이미터 하나의 포트 생성 실행을 그 항목을 낸 근원에 알리는 곳이다(12.15.7절). TickEmitters가
    // 이미터 tick 동안만 둔다.
    class PortSpawnSink final : public PlumePortSpawnSink {
    public:
        PortSpawnSink(const PlumeSystemBatch& batch, PlumeSystemInstance& instance,
                      int32 emitter) noexcept
            : batch_(&batch), instance_(&instance), emitter_(emitter) {
        }

        void BeginPortSpawnRun(const PlumePortSpawnEntry* entry) noexcept override;

    private:
        const PlumeSystemBatch* batch_;
        PlumeSystemInstance* instance_;
        int32 emitter_;
        // 실행 중인 항목의 근원이다(−1이면 없음 — 끝 알림을 같은 근원에 준다).
        int64 source_ = -1;
    };

    // 실행마다 인스턴스별 포트 함수 서술의 행 표를 둔다.
    void SetPortCallRows(bool spawn, int32 firstRow) noexcept;
    // 시스템 스크립트 인스턴스별 포트 함수 감싸기다(UE PerInsFn — 행마다 그 인스턴스 결합으로
    // PlumeVmCallRows).
    static ErrorCode CallInstancePort(const PlumeVmExternalContext& context) noexcept;
    // PlumeSystemInstance::SetUserPorts·PortTickGroups의 본체다(instance.batch_가 부른다).
    Result<void> SetInstanceUserPorts(PlumeSystemInstance& instance,
                                      Span<const PlumePortRuntime* const> userPorts,
                                      PlumeUserPortChange change) noexcept;
    // ValuesOnly 판정이다(9.13.5절·12.12.8절): 바뀐 User·Collection 근원(지금 실행 객체와 초기화
    // 기록이 다른 자리)이 없으면 None, 모두 RefreshInPlace면 InPlace, 아니면 Replace.
    enum class UserPortRefresh : uint8 {
        None,
        InPlace,
        Replace
    };
    UserPortRefresh PlanUserPortRefresh(const PlumeSystemInstance& instance) const noexcept;
    // 바뀐 User·Collection 근원만 기록 객체로 해제하고 기록을 새 객체로 바꿔 다시 초기화한 뒤
    // 결합을 다시 만든다. 실패면 거짓이다(부르는 쪽이 FinishPortFailure).
    bool RefreshUserPortsInPlace(PlumeSystemInstance& instance) noexcept;
    PlumePortTickGroups InstancePortTickGroups(const PlumeSystemInstance& instance) const noexcept;
    // PlumeSystemInstance::UserPortData의 본체다.
    Result<PlumeUserPortView> InstanceUserPortData(const PlumeSystemInstance& instance,
                                                   uint32 userIndex) const noexcept;
    // 포트 실패로 인스턴스를 끝낸다(목록에서 빼고 FinishInstance(external 참)). 행 지우기가
    // 실패하면 묶음이 꺼지고 거짓이다.
    bool FinishPortFailure(PlumeSystemInstance& instance) noexcept;

    // 묶음 시간(PlumeSystemBatchTime.cpp — 08.20-Pu5fTimeAndDeterminism.ko.md 8.20.2절). step
    // 하나의 엔진 dt·시스템 dt·번호·수·비율이다(UE FNiagaraTickInfo).
    struct TickStepInfo {
        float engineDeltaTime = 0.0f;
        float systemDeltaTime = 0.0f;
        int32 number = 0;
        int32 count = 1;
        float fraction = 1.0f;
    };
    // 검사 없는 Tick 본체다(UE Tick_GameThread — 고정 틱 budget·step). Tick·호스트 ManualTick·
    // warmup이 부른다(warmup은 알림 안·다른 묶음 TickFrame 안에서도 — 8.20.3절).
    void TickInternal(const PlumeBatchTickArgs& args) noexcept;
    // UE MultiTick_GameThread 본체다(전제: ticks > 0, deltaPerTick > 0). 끝까지 못 돌았으면 참이다.
    bool MultiTickInternal(const PlumeBatchTickArgs& args, int32 ticks, float deltaPerTick,
                           float maxSimTime, const PlumeTimeSource& timeSource) noexcept;
    // UE Tick_GameThread_Internal: 빈 묶음·건너뛰기·최대 dt clamp 뒤 TickFrame과 알림이다.
    void TickStep(const PlumeBatchTickArgs& args, const TickStepInfo& step) noexcept;
    // 최대 dt가 있는가(limitDeltaTime ∧ enabled 컴파일 이미터가 하나라도 있음 — UE MaxDeltaTime).
    bool HasMaxDeltaTime(const PlumeBatchTickArgs& args) const noexcept;

    // solo·옮기기·warmup(PlumeSystemBatchSolo.cpp — 8.20.3절). home 상태를 복사한 solo 쌍을
    // 만든다(이미터 스크립트는 빌려 쓴다 — home보다 오래 살 수 없다).
    static Result<UniquePtr<PlumeSystemBatch>> CreateSolo(PlumeSystemBatch& home) noexcept;
    // instance를 지금 묶음(instance.batch_)에서 이 묶음으로 옮긴다(UE TransferInstance — 상태
    // 다섯). 오류: 행 붙이기·지우기·목록 늘리기 실패(아무것도 바꾸지 않는다 — 붙인 행은 되돌린다).
    Result<void> TransferInstance(PlumeSystemInstance& instance) noexcept;
    // 같은 컴파일 결과 묶음 사이로 옮긴 instance의 이미터가 이 묶음 입자 스크립트를 가리키게
    // 한다(PlumeSimulationHost::MoveInstance — 8.22.2절).
    void RebindEmitterScripts(PlumeSystemInstance& instance) noexcept;
    // 이미터 index의 입자 스크립트다(solo는 home 것 — Active로 시작하지 않는 이미터는 nullptr).
    const PlumeEmitterScripts* EmitterScripts(usize index) const noexcept;
    // instance가 활성할 때 쓸 warmup이다(인스턴스 override −1이면 시스템 값). 돌 warmup이 있으면
    // 참이다(수 > 0 ∧ 간격 > 1e-8 — UE ActivateInternal 조건).
    bool ResolveWarmup(const PlumeSystemInstance& instance, int32& ticks,
                       float& deltaTime) const noexcept;
    // AddInstance의 처음 변환·User 값을 인스턴스에 둔다(PUD153). 오류: InvalidArgument.
    static Result<void> ApplyInstanceSettings(PlumeSystemInstance& instance,
                                              const PlumeInstanceSimSettings& settings) noexcept;
    // 붙잡기가 풀린 뒤 지운 인스턴스(removed_)를 없앤다(알림·전진 중이면 아무것도 하지 않는다).
    void DestroyRemovedInstances() noexcept;
    // 알림 대기열 끝에 넣는다(이미 있으면 그대로).
    void QueueNotification(PlumeSystemInstance& instance) noexcept;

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
    Array<ObjectHandle> userObjects_; // Object 타입 기본 객체(그 밖 타입은 빈 handle — PU7d3a)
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
    // 이 묶음을 가진 호스트다(호스트가 만든 묶음 — 호스트 Tick 중 다른 묶음의 Tick을 막고, solo·
    // warmup을 만든다).
    PlumeSimulationHost* host_ = nullptr;
    PlumeSystemInstance* notifyHead_ = nullptr; // 알림 대기열(인스턴스를 잇는 이중 연결 목록)
    PlumeSystemInstance* notifyTail_ = nullptr;
    bool dispatching_ = false;
    usize removedCount_ = 0; // 알림 중 지워 소멸을 미룬 인스턴스 수
    // 묶음 시간(8.20.2절): 고정 틱 간격, 고정 틱 누적(UE FixedDeltaTickAge — 지우지 않는다),
    // enabled 컴파일 이미터 있음(최대 dt), 지금 step 값(모으기가 Engine.System 시간 단계 값으로
    // 쓴다).
    Optional<float> fixedTick_;
    float fixedTickAge_ = 0.0f;
    bool hasEnabledEmitter_ = false;
    TickStepInfo step_;
    // warmup 시스템 값(8.20.3절).
    int32 warmupTickCount_ = 0;
    float warmupTickDelta_ = 0.0f;
    // 호스트 무리 번호와, 열린 프레임의 무리 tick 안에서 더해져 그 프레임에 돌지 않는 표시다
    // (8.22.2절 — EndFrame이 지운다).
    uint32 tickGroup_ = 0;
    bool skipFrame_ = false;
    // solo 묶음의 home이다(없으면 home 묶음).
    PlumeSystemBatch* home_ = nullptr;
    // 호스트 ManualTick·MultiTick·전진이 이 묶음을 쥐고 있는 깊이다(RemoveSystem·Tick이 거절한다).
    int32 advancing_ = 0;
    // TickFrame 깊이와 프레임 표지다(8.20.3절 — 깊이 동안 Tick 거절, 알림·소멸은 미룬다).
    int32 frameDepth_ = 0;
    uint32 frameStamp_ = 0;
    // 포트(9.10.3–9.10.5절): 근원마다 실행 객체(User 자리 null), 근원 자리, 인스턴스 블록 크기,
    // User 근원 수, 앞·뒤 tick 근원이 있음, 시스템 생성·갱신 스크립트 결합 테이블(외부 함수 선언
    // 차례 — 공유 결합 또는 감싸기), 인스턴스별 포트 함수 서술(주소가 결합 userData라 만든 뒤
    // 크기를 바꾸지 않는다), tick 실패 인스턴스 모음.
    Array<const PlumePortRuntime*> ports_;
    Array<PortSource> portSources_;
    uint32 portBlockSize_ = 0;
    usize userPortCount_ = 0;
    usize collectionPortCount_ = 0;
    bool portPreTick_ = false;
    bool portPostTick_ = false;
    bool portFrameEnd_ = false;
    bool portSpawnSources_ = false;
    Array<PlumeVmBoundExternal> spawnExternals_;
    Array<PlumeVmBoundExternal> updateExternals_;
    Array<PortCall> spawnPortCalls_;
    Array<PortCall> updatePortCalls_;
    Array<PlumeSystemInstance*> portFailed_;
    // 미룬 호출 보관함(9.15.5절): 설정이 준 바깥 보관함(호스트 없는 묶음)과 자기 보관함.
    PlumePortDeferredCalls* externalDeferred_ = nullptr;
    PlumePortDeferredCalls ownDeferred_;
};

} // namespace rocks
