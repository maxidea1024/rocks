#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeCollectionRead.h>
#include <Plume/PlumeCollectionSnapshot.h>
#include <Plume/PlumeCollectionSource.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeInstanceDataRow.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumePortTickGroups.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeUserPortChange.h>
#include <Plume/PlumeUserPortView.h>
#include <Plume/PlumeSystemInstanceState.h>
#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

class IPlumeInstanceOwner;
class PlumePortRuntime;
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
//   (void)instance->SetTransform(transform); // 다음 Tick 모으기에 들어간다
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

    ~PlumeSystemInstance() noexcept;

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
    // 성공), ReInit 이미터 만들기 OutOfMemory(인스턴스는 실제·요청 Disabled로 남는다). 행 지우기
    // 실패는 묶음 Disabled로 알리고 성공이다.
    // warmup(08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절): 쓸 warmup이 있으면 재설정 뒤 잠시 solo
    // 묶음에서 그 수만큼 tick하고(그동안 Batch()가 바뀐다) 나이·tick 수를 0으로 둔다. 호스트 없는
    // 묶음이면 WrongContext(아무것도 바꾸지 않는다), 호스트 설정이 tick 인자 조건을 어기면
    // InvalidArgument, solo 만들기·옮기기 오류(옮기기 실패면 인스턴스는 solo에 남는다). warmup 중
    // 처리기가 인스턴스를 지우면 돌아온 뒤 이 객체는 없을 수 있다.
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

    // 소유자 세계 변환(double — cm)을 둔다. 엔진 프레임에 곧바로 쓰지 않고, 다음 Tick 모으기가
    // tile 기준 상대 변환으로 Engine.Owner.* 값을 쓴다(Docs/Design/Plume/08-Simulation/
    // 08.19-Pu5eSpaceAndBounds.ko.md 8.19.2절 — 그래서 Frame()에는 다음 Tick 뒤에 보인다).
    //   if (auto set = instance->SetTransform(transform); !set) { ... }
    // 오류: 이동·회전·크기에 NaN·무한 InvalidArgument(지난 값을 둔다).
    Result<void> SetTransform(const Transform& transform) noexcept;
    // 마지막으로 받은 세계 변환이다.
    const Transform& GetTransform() const noexcept;

    // 소유 actor 속도(cm/s)를 둔다(UE 소유 actor GetVelocity — 기본 0). 이전 위치가 없는 첫
    // 활성화 첫 Tick의 Engine.Owner.Velocity다(나머지 Tick은 이전 위치 차 — 8.19.1절).
    // 오류: NaN·무한 InvalidArgument(지난 값을 둔다).
    Result<void> SetOwnerVelocity(const Vec3d& velocity) noexcept;
    // 이전 위치가 있는가다(첫 Tick — warmup 포함 — 뒤 true, 인스턴스 수명 동안 그대로). false인
    // 동안은 다음 Tick이 SetOwnerVelocity 값을 쓴다(쓰는 쪽은 그 전에 소유자 속도를 다시 넣는다).
    bool HasPreviousLocation() const noexcept;

    // 지금 LWC tile이다(Engine.Owner.LWCTile xyz — 활성화 뒤 첫 Tick 모으기에서 정하고 tile
    // 다시 정하기가 바꾼다. 시스템이 LWC를 쓰지 않으면 늘 0).
    Vec3 LwcTile() const noexcept;

    // 인스턴스 설정의 시스템 자산이다(PlumeInstanceSimSettings::systemAsset — 비면 null).
    AssetId SystemAsset() const noexcept;

    // 인스턴스 설정의 소유자와 tag다(PlumeInstanceSimSettings::owner·ownerTag — Docs/Design/Plume/
    // 09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절). 엔진 객체 포트가 World·소유
    // 컴포넌트에 닿는 길이다. 소유자가 없으면 null·0이다.
    const IPlumeInstanceOwner* Owner() const noexcept;
    uint64 OwnerTag() const noexcept;

    // 실행 중 이미터 고정 경계를 둔다(UE SetEmitterFixedBounds — 8.19.4절 우선순위 1). 무효
    // 경계를 주면 지운다. 값은 API 칸과 실행 칸에 함께 쓴다(Docs/Design/Plume/09-DataPorts/
    // 09.12-Pu8fDataPorts.ko.md 9.12.4절). API 칸은 모든 Activate 모드에서 남고(인스턴스를 지우면
    // 없어진다), 경계 계산이 읽는 실행 칸은 포트 VM 함수 SetFixedBounds가 다음 ReInit까지 덮을 수
    // 있다(ReInit이 API 값으로 다시 채운다).
    //   const Vec3d extent(50.0, 50.0, 50.0);
    //   (void)instance->SetEmitterFixedBounds(0, PlumeBounds::FromMinMax(-extent, extent));
    // 오류: emitter가 범위 밖이거나 bounds가 IsWellFormed가 아니면 InvalidArgument.
    Result<void> SetEmitterFixedBounds(int32 emitter, const PlumeBounds& bounds) noexcept;

    // 실행 중 시스템 고정 경계를 둔다(UE SetSystemFixedBounds — 시스템 경계 우선순위 1). 무효면
    // 지운다. Activate 모드와 상관없이 남는다. 오류: IsWellFormed가 아니면 InvalidArgument.
    Result<void> SetSystemFixedBounds(const PlumeBounds& bounds) noexcept;

    // 시스템 경계다(UE LocalBounds — 소유자 로컬 공간, 렌더러가 세계로 옮긴다). 인스턴스 Tick
    // 끝마다 다시 정하고(완료·일시정지 인스턴스는 그대로), ReInit·AddInstance가 활성화 경계로
    // 둔다(8.19.4절).
    const PlumeBounds& LocalBounds() const noexcept;

    // User 포트 실행 객체를 바꾼다(효과 컴포넌트 override — Docs/Design/Plume/09-DataPorts/
    // 09.10-Pu8dPortRuntime.ko.md 9.10.3절). userPorts(User 근원 차례)는 복사한다. change는 바꾼
    // 이유다(9.13.5절).
    // - Replace: 포트 데이터가 있는 인스턴스는 다시 초기화한다. 실행·생성 대기면 ReInit 재설정(UE
    //   override 변경 — 끄는 중이면 요청이 Active로 돌아온다), 일시정지면 그 자리에서 포트만(해제 →
    //   바꿈 → 초기화 → 다시 결합).
    // - ValuesOnly: 바뀐 User 근원(초기화 기록과 포인터가 다른 자리)이 없으면 아무것도 하지 않는다.
    //   모두 RefreshInPlace class면 그 근원만 제자리에서 다시 만든다(목록·상태·나이 그대로 — 실행·
    //   생성 대기·일시정지 모두). 하나라도 flag가 없으면 Replace와 같다.
    // 포트 데이터가 없는 인스턴스(Inactive·Complete·Disabled)는 change와 상관없이 바꾸기만 하고
    // 활성하지 않는다.
    //   const PlumePortRuntime* const ports[] = {overrideRuntime.Get()};
    //   (void)instance->SetUserPorts(ports, PlumeUserPortChange::ValuesOnly);
    // 오류: 수·null InvalidArgument(바꾸지 않는다), 지운 인스턴스·꺼진 묶음 WrongContext, ReInit
    // 재설정 오류(그 인스턴스는 완료된다). 할당하지 않는다(User 칸은 AddInstance가 잡았다). 포트
    // 초기화·결합 실패는 오류가 아니라 Error 로그와 인스턴스 완료다(9.10.4절, 제자리 갱신도 같다).
    // 수명: 돌아온 뒤 옛 실행 객체를 놓아도 된다(해제는 초기화에 쓴 객체로 했다).
    Result<void> SetUserPorts(Span<const PlumePortRuntime* const> userPorts,
                              PlumeUserPortChange change = PlumeUserPortChange::Replace) noexcept;

    // 묶인 컬렉션 값 저장소를 바꾼다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.12-Pu11a2CollectionRuntime.ko.md 12.12.8절 — UE RebindParameterCollection). collections는
    // 형식 컬렉션 표 차례이고(PlumeInstanceSimSettings::collections와 같은 규칙) 인스턴스가
    // SharedPtr로 쥔다. 읽기 풀이와 묶을 때 값을 다시 만들고 재설정하지 않는다(입자 수·나이 그대로
    // — 다음 채우기부터 새 값이다). 옛 저장소는 돌아올 때까지 쥐고 있다.
    //   SharedPtr<PlumeCollectionStore> stores[] = {weather};
    //   if (auto set = instance->SetCollections(stores); !set) { ... }
    // 오류(아무것도 바꾸지 않음): 수·null·asset InvalidArgument, 형식 이름이 없거나 타입이 다름
    // CorruptData(Error 로그), 지운 인스턴스·꺼진 묶음 WrongContext, OutOfMemory.
    Result<void> SetCollections(Span<const SharedPtr<PlumeCollectionStore>> collections) noexcept;

    // 묶인 컬렉션 값 저장소다(형식 컬렉션 표 차례).
    Span<const SharedPtr<PlumeCollectionStore>> Collections() const noexcept;

    // User 포트 근원 하나의 실행 상태다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
    // 9.13.6절 — 게임 쪽 배열 읽기). userIndex는 User 근원 차례(SetUserPorts 표 차례)다. 포트
    // 데이터가 있으면 runtime은 초기화 기록이고 data는 그 근원 인스턴스 데이터, 없으면
    // (Inactive·Complete·Disabled·활성 전) runtime은 지금 표이고 data는 null이다.
    //   auto view = instance->UserPortData(0);
    //   if (view) { auto values = PlumeReadArrayPort<FloatArrayPort>(view.Value()); }
    // 오류: userIndex가 범위 밖이면 InvalidArgument.
    // 수명: 돌려준 view는 이 인스턴스의 다음 tick·SetUserPorts·재설정 전까지 유효하다.
    Result<PlumeUserPortView> UserPortData(uint32 userIndex) const noexcept;

    // 포트 tick 그룹 요구의 교집합이다(flag TickGroups 근원들 — first 최대, last 최소, 9.10.8절).
    // 그런 근원이 없거나 포트 데이터가 없으면(Complete·Disabled) 제한 없음이다.
    PlumePortTickGroups PortTickGroups() const noexcept;

    // User 저장소다(userRedirection 켬 — 설정 userParameters로 만든다). 매개변수를 더하거나 빼면
    // RefreshUserIndices를 부른다(값만 바꾸면 부르지 않아도 된다).
    PlumeParameterStore& Users() noexcept;
    const PlumeParameterStore& Users() const noexcept;
    void RefreshUserIndices() noexcept;

    // 이미터 수와 이미터 하나다(읽기 전용 — 상태는 묶음이 바꾼다). 전제: index < EmitterCount().
    usize EmitterCount() const noexcept;
    const PlumeEmitterInstance& Emitter(usize index) const noexcept;

    // 지금 묶음의 시스템 이름이다(경고 글 — solo·다른 묶음으로 옮기면 새 묶음의 이름). 쥐지 말고
    // 쓸 때마다 읽는다(옮긴 뒤 옛 묶음을 지우면 옛 글은 사라진다).
    //   Log::Warning(LogPlume, "Plume system {System} ...", instance.SystemName());
    StringView SystemName() const noexcept;

    // 나이·tick 수다(프레임 값을 모은 뒤 나이 += dt, tick 수 += 1 — 첫 프레임 값은 0·0).
    float Age() const noexcept;
    int32 TickCount() const noexcept;

    // 되돌리지 않는 tick 표지다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4절
    // — TickCount와 함께 늘지만 reset·warmup이 0으로 되돌리지 않는다). 값은 인스턴스마다 다른
    // 시작점(상위 32 bit)에서 시작하므로 다른 인스턴스·같은 주소에 다시 만든 인스턴스와 겹치지
    // 않는다. 장면 표현이 "지난 알림 뒤 tick했는가"를 이 값이 바뀌었는지로 판단한다.
    //   if (instance->TickSerial() != seenSerial) { seenSerial = instance->TickSerial(); ... }
    uint64 TickSerial() const noexcept;

    // 인스턴스 시드(8.16.4절)와 지금 실행의 시드 offset이다. Engine.System.RandomSeed = 시드 +
    // offset.
    int32 RandomSeed() const noexcept;
    int32 RandomSeedOffset() const noexcept;

    // 시드 offset을 바꾼다(08.22-Pu5hWorldAndComponent.ko.md 8.22.2절 — UE SetRandomSeedOffset이
    // 시스템 인스턴스 값을 바로 바꾸는 것과 같다). 시스템 시드(Engine.System.RandomSeed)는 다음
    // 모으기부터, 이미터 시드는 다음 재설정(Activate의 ResetSystem·ResetAll·ReInit, tile 재설정
    // 포함)부터 새 값이다. 완료 처리기 안에서도 부를 수 있다.
    //   instance->SetRandomSeedOffset(42);
    //   (void)instance->Activate(PlumeResetMode::ResetAll);
    void SetRandomSeedOffset(int32 offset) noexcept;

    // 다음 재설정부터 쓸 warmup override를 둔다(UE SetWarmupSettings — tickCount −1이면 시스템
    // 값). 지금 실행에는 영향이 없다(warmup은 재설정 때만 돈다). 완료 처리기 안에서도 부를 수
    // 있다.
    //   (void)instance->SetWarmupOverride(30, 1.0f / 30.0f);
    // 오류: tickCount < −1이거나 tickDelta가 유한하지 않으면 InvalidArgument(값 그대로 —
    // AddInstance 검사와 같다).
    Result<void> SetWarmupOverride(int32 tickCount, float tickDelta) noexcept;

    // 지금 묶음이다(solo면 solo 묶음 — 08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절. 옮기기가
    // 바꾼다).
    PlumeSystemBatch* Batch() const noexcept;

    // solo 묶음에 있는가(PlumeSimulationHost::SetSolo·전진 중). IsForcedSolo는 SetSolo(참)로 둔
    // 오래 가는 solo다(UE bForceSolo — ReInit 뒤에도 남는다).
    bool IsSolo() const noexcept;
    bool IsForcedSolo() const noexcept;

    // 인스턴스 데이터셋 행이다(렌더러 매개변수 리더용 — Docs/Design/Plume/10-Renderers/
    // 10.16-Pu7cLightGather.ko.md 10.16.2절). Running이면 묶음 InstanceData() 현재 버퍼와 행,
    // Paused면 PausedData() 현재 버퍼와 행, 그 밖(None·PendingSpawn·PendingSpawnPaused·묶음 없음·
    // 현재 버퍼 없음)이면 {nullptr, −1}이다. 버퍼 수명은 PlumeInstanceDataRow 주석을 따른다.
    //   const PlumeInstanceDataRow at = instance->InstanceDataRow();
    PlumeInstanceDataRow InstanceDataRow() const noexcept;

    // 마지막으로 모은 프레임 값이다(엔진 값 공급이 읽은 값 — 시험·디버거용).
    const PlumeEngineFrame& Frame() const noexcept;
    // 이전 프레임 값이다(보간 생성 엔진 이전 값 — 08.18.4절). 묶음 tick이 이 인스턴스의 이미터
    // tick까지 끝낸 뒤 Frame()의 깊은 복사로 바뀐다. 결합 재설정(AddInstance·ReInit·ResetAll,
    // Complete·Disabled였던 인스턴스의 재설정) 뒤 첫 복사 전에는 Frame()이다(UE ParametersValid —
    // 첫 프레임 이전 = 지금). 일시정지 동안과 돌고 있는 인스턴스의 ResetSystem은 그대로다.
    const PlumeEngineFrame& PreviousFrame() const noexcept;

private:
    friend class PlumeSimulationHost;
    friend class PlumeSystemBatch;

    // UE SetActualExecutionState: Disabled면 바꾸지 않고, Active로 바뀌는 순간 Disabled 아닌
    // 이미터를 모두 Active로 두고 완료 알림 표시를 켠다.
    void SetActualExecutionState(PlumeExecutionState state) noexcept;

    // 요청 상태 규칙(UE SetRequestedExecutionState의 상태 부분): 요청이 Disabled면 바꾸지 않는다.
    void SetRequestedRaw(PlumeExecutionState state) noexcept;
    // 컬렉션마다 이번 채우기가 읽을 byte를 정한다(묶을 때 사본이 아직 유효하면 사본, 아니면
    // published — 12.12.6절). 채우기 근원을 만들기 전에 부른다.
    void RefreshCollectionSources() noexcept;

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
    // 모으기가 만든 tile 기준 상대 변환이다(Mesh 경계 계산기 offset).
    Transform relativeTransform_;
    Vec3d ownerVelocityInput_ = Vec3d::Zero(); // SetOwnerVelocity 값
    Vec3d ownerVelocity_ = Vec3d::Zero();      // 마지막으로 낸 소유자 속도(dt 0이면 그대로)
    // 이전 위치(tile 기준 — UE PreviousLocation). 재설정은 지우지 않는다.
    Vec3d previousLocation_ = Vec3d::Zero();
    bool hasPreviousLocation_ = false;
    Vec3 lwcTile_ = Vec3::Zero();
    bool tilePending_ = false; // 활성화 뒤 첫 모으기에서 tile을 정한다(PUD147)
    // 이미터 고정 경계 두 칸(이미터 slot 차례 — 09.12-Pu8fDataPorts.ko.md 9.12.4절): API 칸
    // (SetEmitterFixedBounds — 모든 Activate에서 남음)과 실행 칸(경계 계산·포트가 읽고 VM이 쓴다,
    // BuildEmitters가 API 값으로 채움). 둘 다 AddInstance에서 한 번 크기를 정한다(주소 고정).
    Array<PlumeBounds> emitterFixedBounds_;
    Array<PlumeBounds> emitterRuntimeFixedBounds_;
    PlumeBounds systemFixedBounds_; // 실행 중 시스템 고정 경계
    PlumeBounds localBounds_;
    PlumeEngineFrame frame_;
    PlumeEngineFrame previousFrame_;
    // previousFrame_이 한 번 이상 복사되었다(거짓이면 이전 값 읽기는 frame_ — UE
    // ParametersValid).
    bool previousValid_ = false;
    PlumeParameterStore users_;
    Array<int32> userIndices_;
    Array<uint8> userWarnings_;
    // 묶인 컬렉션 저장소·읽기 풀이·묶을 때 값·이번 채우기 근원이다(12.12.6절 — 저장소 차례).
    Array<SharedPtr<PlumeCollectionStore>> collections_;
    Array<PlumeCollectionRead> collectionReads_;
    Array<PlumeCollectionSnapshot> collectionSnapshots_;
    Array<PlumeCollectionSource> collectionSources_;
    Array<UniquePtr<PlumeEmitterInstance>> emitters_;
    Array<PlumeEngineEmitterFrame> emitterFrames_;
    Array<PlumeEngineEmitterFrame> previousEmitterFrames_;
    float age_ = 0.0f;
    int32 tickCount_ = 0;
    uint64 tickSerial_ = 0; // 되돌리지 않는 tick 표지(만들 때 고유 시작점)
    int32 randomSeed_ = 0;
    int32 randomSeedOffset_ = 0;
    AssetId systemAsset_{};
    const IPlumeInstanceOwner* owner_ = nullptr;
    uint64 ownerTag_ = 0;
    int32 row_ = -1;
    // warmup override(8.20.3절 — 수 −1이면 시스템 값).
    int32 warmupTickCount_ = -1;
    float warmupTickDelta_ = 0.0f;
    bool forcedSolo_ = false;     // SetSolo(참)
    int32 pinned_ = 0;            // 전진이 붙잡은 깊이(지워도 소멸을 미룬다)
    int32 warmingUp_ = 0;         // warmup 전진 깊이(포트 문맥 warmingUp — 12.15.8절)
    bool handlerRunning_ = false; // 완료 처리기가 도는 중(그 동안 난 알림은 뒤로 미룬다)
    uint32 gatherStamp_ = 0;      // 마지막으로 모은 묶음 프레임 표지(0 = 모은 적 없음)
    // 포트(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.3·9.10.4절): User 실행
    // 객체, 포트 데이터를 초기화할 때 쓴 User 실행 객체(해제는 늘 이 기록으로), 근원마다 초기화됨,
    // 인스턴스 데이터 블록(묶음 portBlockSize_ byte, 16 byte 정렬 — 인스턴스와 같이 산다), 포트
    // 데이터가 있음, 시스템 생성·갱신 스크립트의 인스턴스별 결합(외부 함수 선언 차례 — 공유 결합
    // 자리는 비어 있다). 컬렉션 포트 실행 객체도 같은 꼴이다(지금 묶인 저장소의 것·초기화 기록 —
    // 묶음 collectionIndex 차례, 12.12.6절).
    Array<const PlumePortRuntime*> userPorts_;
    Array<const PlumePortRuntime*> portInitUserPorts_;
    Array<const PlumePortRuntime*> collectionPorts_;
    Array<const PlumePortRuntime*> portInitCollectionPorts_;
    Array<uint8> portLive_;
    void* portBlock_ = nullptr;
    bool portsReady_ = false;
    Array<PlumeVmBoundExternal> spawnPortBindings_;
    Array<PlumeVmBoundExternal> updatePortBindings_;
};

} // namespace rocks
