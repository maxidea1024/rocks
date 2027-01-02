#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <EnginePlume/PlumeEditorView.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <EnginePlume/PlumeEffectOwner.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Object/ObjectHandle.h>
#include <Plume/IPlumeInstanceOwner.h>
#include <Plume/ParticleAllocationEstimate.h>
#include <Plume/PlumeAgeDriver.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/TickScheduler.h>
#include <World/World.h>

namespace rocks {

class PlumeCollectionStore;
class PlumeDebugLineSource;
class PlumeSceneBridge;
class PlumeSkinningDataCache;
class PlumeUvMappingCache;

// Plume phase 수다(PrePhysics·PostPhysics·LateUpdate·PreRender — Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.3절).
inline constexpr uint32 PlumePhaseCount = 4;

// Plume phase 번호다(묶음 키·AddEffect·SetEffectPhase의 phase 인자).
inline constexpr uint32 PlumePrePhysicsPhase = 0;
inline constexpr uint32 PlumePostPhysicsPhase = 1;
inline constexpr uint32 PlumeLateUpdatePhase = 2;
inline constexpr uint32 PlumePreRenderPhase = 3;

// Plume phase 번호(0–3)의 World tick 단계다. 범위 밖이면 PreRender다.
constexpr TickPhase PlumePhaseTickPhase(uint32 phase) noexcept {
    switch (phase) {
    case PlumePrePhysicsPhase:
        return TickPhase::PrePhysics;
    case PlumePostPhysicsPhase:
        return TickPhase::PostPhysics;
    case PlumeLateUpdatePhase:
        return TickPhase::LateUpdate;
    default:
        return TickPhase::PreRender;
    }
}

// 선행 tick 단계보다 늦은 첫 Plume phase다(끝을 넘으면 PreRender — UE clamp, 08.22.6절). 효과
// 컴포넌트의 부착 부모 선행과 SkeletalMeshPort의 스킨 메시 컴포넌트 선행(09.21.5절 tick 차례)이
// 같이 쓴다.
//   PlumeNextPhaseAfter(TickPhase::LateUpdate) == PlumePreRenderPhase
constexpr uint32 PlumeNextPhaseAfter(TickPhase prerequisite) noexcept {
    for (uint32 phase = PlumePrePhysicsPhase; phase < PlumePhaseCount; ++phase) {
        if (static_cast<uint32>(PlumePhaseTickPhase(phase)) > static_cast<uint32>(prerequisite)) {
            return phase;
        }
    }

    return PlumePreRenderPhase;
}

// World 하나의 Plume 효과를 Plume phase마다 묶음으로 도는 World subsystem이다(UE
// FNiagaraWorldManager — 8.22.3·8.22.11절). 호스트(PlumeSimulationHost) 하나를 갖고, phase 넷마다
// subsystem tick 함수를 걸어 phase 항목 0에서 프레임을 열고(BeginFrame) 항목마다 그 phase 무리를
// 돈 뒤(TickGroup) 마지막 항목에서 닫는다(EndFrame). 묶음 표의 키는 (공유 실행 데이터, phase)다.
//
// EnginePlume 모듈이 시작 때 WorldSubsystemCatalog에 올린다(모듈을 적재한 대상의 World에 생긴다).
// 전용 서버 World에는 만들지 않는다(PUD454 — 서버에도 모듈은 실릴 수 있다). subsystem이 없으면
// 효과는 활성되지 않는다.
// 모듈을 적재하지 않는 시험·도구는 World 설명에 직접 넣는다:
//   desc.subsystems = Span<const WorldSubsystemType>(types);   // PlumeWorldSubsystem::Type() 포함
//
// 사용 예(효과 컴포넌트가 활성할 때):
//   PlumeWorldSubsystem* plume = world.GetSubsystem<PlumeWorldSubsystem>();
//   auto effect = plume->AddEffect(data, phase, owner, instanceSettings);
//   PlumeSystemInstance* instance = plume->FindInstance(effect.Value());
//
// solo 효과(08.23-Pu5h3cPhaseSoloTime.ko.md)는 묶음 phase 항목이 돌리지 않고 소유 컴포넌트의 보조
// tick이 TickSoloEffect로 돌린다. solo 옮기기는 프레임 경계에서 한다(PUD188).
//
// 프레임 규칙:
// - phase 항목 0이 프레임 처음이다: 소유자 phaseOf로 원하는 phase를 다시 정하고, solo 표지를
//   맞추고, 원하는 phase와 놓인 phase가 다른 효과를 옮긴 뒤 BeginFrame을 부른다(시간은 World
//   배율이 들어간 delta). pause 프레임에는 어느 항목도 돌지 않는다.
// - 각 항목은 그 phase 효과에 소유자 변환을 넣고, 무리를 돌고, 무리 안에서 모은 완료 알림을 보낸다.
// - 마지막 항목(PreRender)이 EndFrame 뒤 solo 표지를 맞추고 효과를 옮긴 뒤 효과가 0인 묶음을
//   지운다.
// - 이미 돌았거나 도는 phase에 더하는 효과는 아직 돌지 않은 다음 phase 묶음에 놓인다(남은 phase가
//   없으면 PrePhysics — 다음 프레임에 돈다).
//
// 인스턴스 소유자(Docs/Design/Plume/09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절 —
// PUD325): 이 subsystem이 더한 인스턴스의 소유자(IPlumeInstanceOwner)다. tag는 효과 handle(번호는
// 위 32 bit, 세대는 아래 32 bit)이다. 엔진 객체 포트는 FromInstance로 subsystem을, OwnerComponent로
// 소유 컴포넌트를 찾는다.
//
// 스레드: World 게임 스레드 전용이다.
class ROCKS_ENGINEPLUME_API PlumeWorldSubsystem final : public WorldSubsystem,
                                                        public IPlumeInstanceOwner {
public:
    explicit PlumeWorldSubsystem(Allocator& allocator) noexcept;
    ~PlumeWorldSubsystem() override;

    PlumeWorldSubsystem(const PlumeWorldSubsystem&) = delete;
    PlumeWorldSubsystem& operator=(const PlumeWorldSubsystem&) = delete;

    // World subsystem 목록에 넣을 생성 정보다(이름 "Plume", Game·Editor·Tryout·Preview World —
    // PUD166, 전용 서버 World 제외 — PUD454).
    static WorldSubsystemType Type() noexcept;

    // 호스트를 만든다(호스트 난수 seed 0 — PUD167). 오류: 할당 실패.
    Result<void> Initialize(World& world) noexcept override;
    // phase 넷의 subsystem tick 함수를 건다(함수 번호 = phase 번호, pause 중 돌지 않음, priority는
    // phase 0만 −2이고 나머지는 0 — 프레임 처음은 효과 solo 보조 tick(−1)보다 먼저, 다른 항목은
    // 뒤에 돈다, PUD188). 실패는 Error 로그다(phase 0이 없으면 프레임이 열리지 않아 아무 효과도
    // 돌지 않고, 다른 phase가 없으면 그 phase 효과가 돌지 않는다 — phase 3이 없으면 프레임 끝 일은
    // 다음 phase 0 처음에 한다).
    void PostInitialize(World& world) noexcept override;
    // 정리한다(phase 항목을 풀고 모든 효과·묶음·호스트를 지운다 — UE OnWorldCleanup). 뒤로 효과를
    // 더할 수 없다.
    void OnWorldEndPlay(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;
    void OnTickFunction(World& world, uint8 function, const TickContext& context) noexcept override;
    // 포트 프레임 끝 호출을 돌린다(PlumeSimulationHost::RunPortFrameEnd — Docs/Design/Plume/
    // 09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.4절: 그 프레임의 모든 Plume step·다른
    // tick·파괴 정리 뒤). pause 중에도 돈다(쌓인 일이 없으면 아무것도 하지 않는다).
    void OnFrameEnd(World& world, const TickContext& context) noexcept override;

    // 효과 하나를 더한다: (data, 놓을 phase) 묶음을 찾거나 만들고 인스턴스를 더해 활성한 뒤
    // (PlumeSystemBatch::AddInstance — 다음 무리 tick에 생성) 완료 처리기를 건다. phase는 원하는
    // phase다(실효 phase — 8.22.6절). 놓을 phase는 위 프레임 규칙을 따른다. 새 효과의 활성 번호는
    // 1이다(더하기가 첫 활성이다). 더하는 동안 끝난 인스턴스(돌 이미터 없음, warmup 중 완료)는
    // AddEffect 안에서 완료 함수를 부른다(활성 번호 1 — 받는 쪽은 AddEffect가 돌아오기 전에 그
    // handle을 본다, UE ActivateInternal의 동기 완료와 같다).
    // 오류(효과를 만들지 않는다): 정리됨·초기화 전 ShuttingDown, 무리 tick 안(완료 처리기)
    // WrongContext, 빈 data·phase ≥ 4 InvalidArgument, 묶음 만들기·인스턴스 더하기 오류
    // (PlumeSimulationHost::AddSystem·PlumeSystemBatch::AddInstance), 컬렉션 고르기 오류
    // (ResolveCollections), 할당 실패.
    Result<PlumeEffectHandle> AddEffect(SharedPtr<const PlumeSystemRuntimeData> data, uint32 phase,
                                        const PlumeEffectOwner& owner,
                                        const PlumeInstanceSimSettings& instanceSettings) noexcept;

    // 효과의 컬렉션 저장소를 다시 고르고 묶는다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.12-Pu11a2CollectionRuntime.ko.md 12.12.8절 — 컴포넌트 override가 바뀐 뒤). 소유자
    // collectionsOf → 시스템 override → World 값 차례다. 호스트가 알림 중이면 다음 경계(phase 항목
    // 0 처음·프레임 끝)에서 하고 성공이다. 컬렉션을 읽지 않는 시스템이면 아무것도 하지 않는다.
    // 고르기·묶기 실패는 Error 로그 뒤 인스턴스를 곧바로 완료하고 그 오류를 돌려준다.
    // 오류: 낡은 handle StaleHandle, 무리 tick 안 WrongContext, 고르기 오류(ResolveCollections),
    // PlumeSystemInstance::SetCollections 오류.
    Result<void> RebindEffectCollections(PlumeEffectHandle effect) noexcept;

    // data의 형식 컬렉션 표 차례로 저장소를 고른다(12.12.5절 — overrides는 컴포넌트 override 값
    // 객체, 그 뒤 시스템 override, World 값). AddEffect는 instanceSettings.collections가 비고
    // data가 컬렉션을 읽으면 소유자 collectionsOf의 목록으로 이것을 부른다. 오류: World에
    // PlumeCollectionSubsystem이 없으면 NotReady와 Error(PUD555), 값 만들기 오류.
    Result<void> ResolveCollections(const PlumeSystemRuntimeData& data,
                                    Span<const ObjectHandle> overrides,
                                    Array<SharedPtr<PlumeCollectionStore>>& out) noexcept;

    // 효과를 지운다(인스턴스를 지우고 handle을 무효로 만든다 — 늘 바로, PUD169). 빈 묶음은 프레임
    // 끝 정리가 지운다. 프레임이 닫혀 있으면(프레임 사이·편집 World) 바로 지운다(알림 중인 묶음은
    // 다음 기회에). 무리 밖 완료 함수 안에서 불러도 된다(객체 소멸은 알림 끝 뒤). 오류: 낡은 handle
    // StaleHandle, 무리 tick 안 WrongContext.
    Result<void> RemoveEffect(PlumeEffectHandle effect) noexcept;

    // 효과의 인스턴스다(낡은 handle이면 nullptr). 다음 RemoveEffect·정리까지 유효하다.
    PlumeSystemInstance* FindInstance(PlumeEffectHandle effect) const noexcept;

    // 원하는 phase를 바꾼다. 늦어지고 놓인 phase가 이번 프레임에 아직 돌지 않았으면 바로 옮기고,
    // 아니면 다음 경계(phase 항목 0 처음·프레임 끝)에서 옮긴다(PUD168). solo 인스턴스는 옮기지
    // 않는다(PU5h3이 보조 tick phase를 바꾼다). 옮기는 동안 생긴 완료(꺼진 묶음으로 옮김)는
    // 모았다가 옮긴 뒤 보낸다. 오류: 낡은 handle StaleHandle, phase ≥ 4 InvalidArgument, 무리 tick
    // 안 WrongContext, 옮기기 오류(호스트 알림 중의 WrongContext는 다음 경계로 미루고 성공이다).
    Result<void> SetEffectPhase(PlumeEffectHandle effect, uint32 phase) noexcept;

    // 활성 번호를 올리고 돌려준다(완료 알림 중복 막기 — 8.22.7절). 오류: 낡은 handle StaleHandle.
    Result<uint64> BeginEffectActivation(PlumeEffectHandle effect) noexcept;

    // 원하는 phase와 놓인 phase다. 오류: 낡은 handle StaleHandle.
    Result<uint32> EffectPhase(PlumeEffectHandle effect) const noexcept;
    Result<uint32> PlacedPhase(PlumeEffectHandle effect) const noexcept;

    // ---- solo·전진(08.23-Pu5h3cPhaseSoloTime.ko.md — UE UpdateInstanceSoloMode·컴포넌트 solo
    // tick) ----
    // 효과의 원하는 solo 표지를 둔다. 호스트 프레임이 닫혀 있고 호스트가 알림 중이 아니면 바로
    // 옮기고(PlumeSimulationHost::SetSolo — solo가 풀려 home으로 돌아오면 원하는 phase로도 옮긴다),
    // 프레임이 열려 있으면 프레임 끝, 알림 중이면 다음 경계(phase 항목 0 처음·프레임 끝)에서
    // 옮긴다(PUD188). 경계에서 옮기지 못하면 효과마다 한 번 경고하고 표지를 실제 값으로 되돌린다.
    //   (void)plume->SetEffectSolo(effect, true);
    // 오류(표지 그대로): 무리 tick 안 WrongContext, 낡은 handle StaleHandle, 바로 옮긴 SetSolo의
    // 오류(꺼진 묶음의 인스턴스를 solo로 — WrongContext).
    Result<void> SetEffectSolo(PlumeEffectHandle effect, bool solo) noexcept;

    // 원하는 solo 표지다(낡은 handle은 거짓 — 시험·디버거·컴포넌트).
    bool IsEffectSolo(PlumeEffectHandle effect) const noexcept;

    // solo 인스턴스의 나이 갱신 한 번이다(PlumeTickAgeDriver — 8.20.4절, 컴포넌트 보조 tick이
    // 부른다). 완료는 무리 밖이라 그 안에서 바로 완료 함수를 부른다(호스트 알림 안 — 거기서
    // SetEffectSolo는 다음 경계로 미뤄지고 TickSoloEffect·AdvanceEffect는 WrongContext다).
    //   (void)plume->TickSoloEffect(effect, driver, 1.0f / 60.0f);
    // 오류: 무리 tick 안 WrongContext, 낡은 handle StaleHandle, PlumeTickAgeDriver 오류(solo가
    // 아니면 WrongContext). 수명: 완료 함수가 효과를 지울 수 있다(돌아온 뒤 handle을 다시 본다).
    Result<void> TickSoloEffect(PlumeEffectHandle effect, PlumeAgeDriver& driver,
                                float deltaTime) noexcept;

    // 효과를 dt로 ticks번 전진한다(PlumeSimulationHost::AdvanceSimulation·
    // AdvanceSimulationByTime — 8.20.3절, solo가 아니면 잠시 solo 묶음에서 돈다). 완료 알림은
    // TickSoloEffect와 같다. 오류: 무리 tick 안 WrongContext, 낡은 handle StaleHandle, 호스트 오류.
    Result<void> AdvanceEffect(PlumeEffectHandle effect, int32 ticks, float deltaTime) noexcept;
    Result<void> AdvanceEffectByTime(PlumeEffectHandle effect, float seconds,
                                     float deltaTime) noexcept;

    // 포트가 미룬 호출(Export 포트 handler 호출 — Docs/Design/Plume/09-DataPorts/
    // 09.15-Pu8f4ExportPort.ko.md 9.15.5절)을 호스트 보관함에서 꺼내 넣은 차례대로 부른다. 부르는
    // 동안 들어온 호출도 이어 부른다. 이 subsystem이 phase 항목 끝(완료 알림 앞)·무리 밖 API
    // 끝·프레임 끝에서 부르고, 효과 컴포넌트가 다시 활성(warmup)한 뒤 부른다.
    //   (void)plume->DeliverDeferredCalls();
    // 오류: 무리 tick 안 WrongContext. 전달 중(handler가 부른 API의 끝)이면 아무것도 하지 않고
    // 성공이다(바깥 전달이 이어 받는다). 정리 뒤에는 아무것도 하지 않는다. handler가 정리를
    // 일으키면 남은 호출을 부르지 않고 버린다(Info 로그).
    Result<void> DeliverDeferredCalls() noexcept;

    // ---- 인스턴스 소유자(9.17.2절) ----
    // 이 subsystem 종류의 key다(PlumeWorldSubsystem.cpp 파일 정적 변수의 주소).
    const void* Kind() const noexcept override;

    // instance의 소유자가 PlumeWorldSubsystem이면 그 subsystem이다(소유자가 없거나 다른 종류면
    // null). 포트 실행 객체가 tick에서 World에 닿는 길이다.
    //   if (const PlumeWorldSubsystem* plume =
    //   PlumeWorldSubsystem::FromInstance(*context.instance))
    static const PlumeWorldSubsystem* FromInstance(const PlumeSystemInstance& instance) noexcept;

    // instance의 효과 소유 컴포넌트다(UE GetAttachComponent). tag의 효과 기록이 살아 있거나 더하는
    // 중(첫 warmup)이고 세대가 같을 때만이다. 아니면(이 subsystem의 인스턴스가 아님·지워짐·세대
    // 다름) null handle이다.
    ObjectHandle OwnerComponent(const PlumeSystemInstance& instance) const noexcept;

    // 이 subsystem이 붙은 World다(초기화 전·정리 뒤 null).
    World* GetWorld() const noexcept {
        return world_;
    }

    // 이 World의 Plume 디버그 선 공급자다(EnginePlume 내부 — DebugDrawPort가 뒤 tick 선을 등록한다,
    // Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.8절). Initialize가 만들고
    // subsystem이 없어질 때까지 산다(초기화 전 null). 정리는 LineBatchSubsystem에서 뗀다.
    PlumeDebugLineSource* DebugLines() const noexcept;

    // 이 World의 UV 매핑 캐시다(EnginePlume 내부 — StaticMesh 포트 tick이 매핑을 연다,
    // Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "World 캐시"). Initialize가
    // 만들고 phase 0 시작마다 캐시만 쥔 항목을 지운다. 정리는 모두 놓는다(초기화 전 null).
    PlumeUvMappingCache* UvMappings() const noexcept;

    // 이 World의 공유 skinning 캐시다(EnginePlume 내부 — SkeletalMesh 포트가 항목을 얻는다,
    // Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절). Initialize가
    // 만들고 phase 1–3 tick 맨 앞에서 항목을 tick한다. 정리는 약한 목록을 비운다(초기화 전 null).
    PlumeSkinningDataCache* SkinningData() const noexcept;

    // 마지막 phase 0이 받은 World 프레임 번호와 dt다(9.21.5절 tick 2 — 처음 프레임 전 0).
    uint64 FrameIndex() const noexcept {
        return frameIndex_;
    }

    float FrameDeltaSeconds() const noexcept {
        return frameDeltaSeconds_;
    }

    // 지금 도는 Plume phase다: 묶음 일(phase tick) 안이면 그 phase, solo 보조 tick 안이면 그 효과의
    // phase, 아니면(무리 밖 API·phase 밖) −1이다(9.21.5절 tick 3).
    int32 ActivePhase() const noexcept {
        return inGroupTick_ ? phaseCursor_ : soloPhase_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // ---- 편집기 시점(Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.7절) ----
    // 이 World를 보는 편집기 viewport의 시점을 둔다(Strata가 프레임마다 넣는다). player 카메라가
    // 없을 때 CameraPort가 읽는다. 오류: 위치·회전·fov·viewport 크기에 NaN·무한
    // InvalidArgument(지난 값을 둔다).
    Result<void> SetEditorView(const PlumeEditorView& view) noexcept;
    // 편집기 시점을 지운다(없으면 아무 일도 없다).
    void ClearEditorView() noexcept;
    // 편집기 시점이다(없으면 null).
    const PlumeEditorView* EditorView() const noexcept;
#endif

    // 렌더 장면 표현을 건다(null이면 뗀다 — 10.18.4절). 건 쪽이 뗄 때까지 bridge가 살아 있어야
    // 한다. 효과 컴포넌트의 Render 상태는 bridge가 있을 때만 만든다. 인스턴스 tick이 끝날 때마다
    // (phase 끝 — 묶음 tick·미룬 호출·완료 알림 뒤 호스트가 남아 있을 때, solo tick·전진 뒤)
    // OnInstancesTicked를 부른다.
    void SetSceneBridge(PlumeSceneBridge* bridge) noexcept {
        sceneBridge_ = bridge;
    }

    PlumeSceneBridge* SceneBridge() const noexcept {
        return sceneBridge_;
    }

    // 정리됐는가(UE bIsTearingDown).
    bool IsCleanedUp() const noexcept {
        return cleanedUp_;
    }

    // 조회(시험·디버거): 묶음 수, 묶음 하나와 그 phase(전제: index < BatchCount()), 효과 수,
    // 호스트(정리 뒤 nullptr).
    usize BatchCount() const noexcept {
        return batches_.Size();
    }

    PlumeSystemBatch* Batch(usize index) const noexcept {
        return batches_[index].batch;
    }

    uint32 PhaseOf(usize index) const noexcept {
        return batches_[index].phase;
    }

    usize EffectCount() const noexcept {
        return liveEffects_;
    }

    const PlumeSimulationHost* Host() const noexcept {
        return host_.Get();
    }

    // data의 이미터 emitter 할당 추정이다(그 data의 묶음이 없으면 nullptr — 시험·디버거).
    const ParticleAllocationEstimate* FindEstimate(const PlumeSystemRuntimeData& data,
                                                   usize emitter) const noexcept;

private:
    // 남은 미룬 호출을 버리고 호스트·묶음 표·추정 기록을 놓는다(정리의 끝 — 전달 중이면 전달
    // 끝에서 부른다). taken은 전달이 꺼냈다가 부르지 못한 수다. 버린 수의 합이 0이 아니면 Info 로그
    // 하나를 남긴다.
    void ReleaseHost(usize taken = 0) noexcept;
    // bridge가 있고 호스트가 남아 있으면 OnInstancesTicked·OnEffectTicked를 부른다.
    void NotifyInstancesTicked() noexcept;
    void NotifyEffectTicked(ObjectHandle component) noexcept;

    // 공유 값 하나의 이미터 할당 추정이다(8.22.4절 — 실행 중 바뀌므로 공유 값 밖).
    struct EstimateRecord {
        explicit EstimateRecord(Allocator& allocator) noexcept : estimates(allocator) {
        }

        const PlumeSystemRuntimeData* key = nullptr;
        Array<UniquePtr<ParticleAllocationEstimate>> estimates;
        // 이 공유 값의 묶음 수다(0이 되면 기록을 지운다).
        uint32 batches = 0;
    };

    // 묶음 표 항목이다.
    struct BatchEntry {
        SharedPtr<const PlumeSystemRuntimeData> data;
        uint32 phase = 0;
        PlumeSystemBatch* batch = nullptr;
        EstimateRecord* estimates = nullptr;
        // 이 묶음(과 그 solo 묶음)의 효과 수다.
        uint32 effects = 0;
    };

    // 효과 기록이다(번호 = handle index).
    struct EffectRecord {
        uint32 generation = 1;
        bool live = false;
        // AddInstance 안(첫 warmup)이다. 번호·세대·owner는 정했고 인스턴스는 아직 없다(9.17.2절 —
        // OwnerComponent만 찾는다).
        bool adding = false;
        PlumeSystemInstance* instance = nullptr;
        // 인스턴스의 home 묶음이다(solo여도 home).
        PlumeSystemBatch* home = nullptr;
        SharedPtr<const PlumeSystemRuntimeData> data;
        uint32 phase = 0;
        uint32 placed = 0;
        PlumeEffectOwner owner;
        uint64 activation = 0;
        bool transformWarned = false;
        bool velocityWarned = false;
        // 원하는 solo 표지다(실제 값은 instance->IsForcedSolo — 다르면 경계가 맞춘다).
        bool solo = false;
        bool soloWarned = false;
        // 알림 중에 미룬 컬렉션 다시 묶기가 있다(경계가 한다 — 12.12.8절).
        bool collectionsPending = false;
    };

    // 무리 tick 안에서 모은 완료 알림이다.
    struct PendingNotice {
        PlumeEffectHandle effect;
        uint64 activation = 0;
    };

    EffectRecord* Find(PlumeEffectHandle effect) noexcept;
    const EffectRecord* Find(PlumeEffectHandle effect) const noexcept;
    // phase에 지금 더하면 놓일 phase다(강등 규칙).
    uint32 Placement(uint32 phase) const noexcept;
    BatchEntry* FindEntry(const PlumeSystemBatch* batch) noexcept;
    Result<BatchEntry*> FindOrAddEntry(const SharedPtr<const PlumeSystemRuntimeData>& data,
                                       uint32 phase) noexcept;
    Result<EstimateRecord*> FindOrAddEstimates(const PlumeSystemRuntimeData& data) noexcept;
    // 효과를 phase 묶음으로 옮긴다(옮기는 동안 완료 알림은 모은다 — 보내기는 부르는 쪽).
    Result<void> MoveEffect(PlumeEffectHandle effect, uint32 phase) noexcept;
    // solo 표지와 실제 solo가 다른 효과를 맞추고, 원하는 phase와 놓인 phase가 다른 효과를 옮긴다
    // (프레임 경계).
    void RelocateEffects() noexcept;
    // 표지대로 호스트 SetSolo를 부른다(실패는 효과마다 한 번 경고하고 표지를 되돌린다).
    void ReconcileSolo(PlumeEffectHandle effect) noexcept;
    // 프레임 처음에 소유자 phaseOf로 원하는 phase를 다시 정한다(PUD183 — solo 효과는 건너뛴다).
    void RefreshPhases() noexcept;
    // 효과 하나의 원하는 phase를 다시 정한다(phaseOf 없으면 그대로 — solo가 풀릴 때도 부른다).
    void RefreshPhase(PlumeEffectHandle effect) noexcept;
    void RemoveEmptyEntries() noexcept;
    void SupplyTransforms(uint32 phase) noexcept;
    void OnInstanceComplete(PlumeEffectHandle effect) noexcept;
    void Dispatch(PlumeEffectHandle effect, uint64 activation) noexcept;
    // 모은 알림을 보낸다(무리 tick·옮기기 중이거나 이미 보내는 중이면 아무것도 하지 않는다).
    void DispatchNotices() noexcept;
    // 닫힌 프레임이면 빈 묶음을 지운다.
    void RemoveEmptyEntriesIfIdle() noexcept;
    // AddEffect가 실패할 때 고른 기록 자리를 돌린다.
    void ReleaseEffectSlot(uint32 index, bool reused) noexcept;
    // 소유자 override로 효과 data의 저장소를 고른다(ResolveCollections).
    Result<void> ResolveOwnerCollections(const PlumeSystemRuntimeData& data,
                                         const PlumeEffectOwner& owner,
                                         Array<SharedPtr<PlumeCollectionStore>>& out) noexcept;
    // 기록 하나를 지금 다시 묶는다(실패는 Error 로그와 인스턴스 완료).
    Result<void> ApplyEffectCollections(EffectRecord& record) noexcept;
    void RunPhase(uint32 phase, const TickContext& context) noexcept;
    void Cleanup(World& world) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    Array<EffectRecord> effects_;
    Array<uint32> freeEffects_;
    Array<BatchEntry> batches_;
    Array<UniquePtr<EstimateRecord>> estimates_;
    Array<PendingNotice> notices_;
    // 디버그 선 공급자다(9.19.8절). 호스트보다 먼저 선언한다: 호스트가 없어질 때 인스턴스가 이
    // 공급자에서 자기 선을 뺀다.
    UniquePtr<PlumeDebugLineSource> debugLines_;
    // UV 매핑 캐시다(9.20.9절). 매핑은 메시 lease를 쥐므로 AssetManager보다 먼저 놓여야 한다:
    // 캐시는 정리(Cleanup)가 비우고, 인스턴스가 쥔 매핑은 호스트가 인스턴스를 없앨 때 놓인다(둘 다
    // World가 AssetManager보다 먼저 끝나는 동안). 인스턴스는 매핑을 놓을 때 캐시에 닿지 않는다.
    UniquePtr<PlumeUvMappingCache> uvMappings_;
    // 공유 skinning 캐시다(9.21.5절). 약한 목록만 갖고 항목(과 PreSkin lease)은 인스턴스가 쥔다 —
    // 인스턴스는 호스트와 함께 없어진다(UV 캐시와 같은 수명 규칙).
    UniquePtr<PlumeSkinningDataCache> skinningData_;
    // 호스트는 표 뒤에 선언한다: 먼저 없어져야 이미터가 놓는 추정 기록·공유 값이 살아 있다.
    UniquePtr<PlumeSimulationHost> host_;
    usize liveEffects_ = 0;
    // 이번 프레임에 마지막으로 시작한 phase다(처음 프레임 전 −1 — 프레임 끝 뒤에도 다음 phase 항목
    // 0까지 PreRender로 남는다).
    int32 phaseCursor_ = -1;
    bool inGroupTick_ = false;
    // solo 보조 tick 중인 효과의 phase다(밖이면 −1).
    int32 soloPhase_ = -1;
    uint64 frameIndex_ = 0;
    float frameDeltaSeconds_ = 0.0f;
    // 옮기기 중(알림을 모은다)인 깊이다.
    uint32 deferNotices_ = 0;
    bool dispatching_ = false;
    // 미룬 호출 전달 중이다(정리는 호스트 해제를 전달 끝으로 미룬다 — 9.15.5절).
    bool delivering_ = false;
    // 렌더 장면 표현이다(10.18.4절 — 없으면 null).
    PlumeSceneBridge* sceneBridge_ = nullptr;
    bool cleanedUp_ = false;
    bool beginWarned_ = false;
    bool frameEndWarned_ = false;
    bool tickWarned_ = false;
#if ROCKS_WITH_EDITOR_DATA
    PlumeEditorView editorView_;
    bool hasEditorView_ = false;
#endif
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlumeWorldSubsystem, ROCKS_ENGINEPLUME_API)
