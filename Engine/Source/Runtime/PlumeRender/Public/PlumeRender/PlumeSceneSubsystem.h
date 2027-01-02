#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <EnginePlume/PlumeSceneBridge.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PlumeRender/EffectSceneProxy.h>
#include <PlumeRender/PlumeRenderAssetLookup.h>
#include <PlumeRender/PlumeResourceGroupRange.h>
#include <PlumeRender/PlumeRuntimeDataWarnings.h>
#include <PlumeRender/PlumeSentMeshKey.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/ParticleMeshKey.h>
#include <WorldIntegration/Rendering/ParticleResourceGroup.h>
#include <WorldIntegration/Rendering/RenderParticleSource.h>

namespace rocks {

class EffectComponent;
class PlumeParticleFrameBuilder;
struct PlumeMeshLeaseScratch;
class PlumeWorldSubsystem;
class RenderSceneSubsystem;

// World 하나의 Plume 장면 표현이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.4절 — UE FNiagaraSceneProxy들과 그 렌더러 묶음 만들기의 게임 쪽). Render 상태를 가진 효과
// 컴포넌트마다 렌더 장면에 입자 행 하나를 두고, 인스턴스 tick 뒤 행 경계를 고치고, 프레임마다 입자
// 묶음을 만든다.
//
// - PostInitialize에서 PlumeWorldSubsystem과 RenderSceneSubsystem을 찾아 bridge(SetSceneBridge)와
//   입자 공급자(SetParticleSource)로 자기를 건다. 둘 중 하나라도 없으면 아무것도 걸지 않는다(효과
//   컴포넌트는 Render 상태를 원하지 않는다). Deinitialize가 둘 다 떼고 남은 행을 뺀다.
// - 키는 효과 컴포넌트 handle이다(한 컴포넌트에 행 하나 — 같은 handle을 다시 넣으면 AlreadyExists).
// - tick한 효과만 본다: tick 알림(OnEffectTicked)마다 인스턴스 tick 번호(TickSerial)가 지난번과
//   다르면 렌더러 값을 읽고(binding·enabled·보이기 tag — 그 tick 번호를 기억) EffectComponent::
//   UpdateSceneBounds를 부른다(참이면 SceneBounds를 행 경계로 보낸다).
// - 값을 읽은 뒤 Mesh 렌더러의 메시 목록을 필요할 때만 다시 풀고(10.21.5절), 렌더러마다
//   머티리얼(User binding 값이 머티리얼이면 그것, 아니면 렌더러 material)과 덮어쓰기 텍스처, Mesh는
//   원소마다 섹션 머티리얼과 메시 LOD를 에셋 id로 풀어(PlumeRenderAssetLookup) 렌더러 상태마다 행
//   자원 묶음을 만들고, 마지막으로 받아들여진 묶음과 다를 때만 SetParticleResources로 보낸다
//   (10.18.6·10.21.3절 — 실패는 Warning, 앞 묶음이 남는다). 보내기 전 바뀐 Mesh 묶음마다 장면의
//   묶음 상태로 앞 목록을 정한다(10.21.5절 앞 목록 규칙).
// - BuildParticles는 행이 실린 효과마다 Sprite·Ribbon 묶음을 낸다(10.18.5·10.21.4절). Ribbon 정점
//   자료는 건너뛰기보다 먼저, 읽은 tick 번호가 바뀌었을 때만 다시 만든다(null 행은 만들지 않는다).
//   실효 그리기가 거짓이거나, 인스턴스가 없거나 다른 실행 설정으로 돌거나, 지금 인스턴스 값을 아직
//   읽지 않았으면 그 효과를 건너뛴다. 머티리얼 칸이 준비 중이면 그 렌더러 묶음을 빼고, 준비되면
//   머티리얼과 매개변수 덮어쓰기를 싣는다(10.18.6절).
//
// 사용 예(시험 — 엔진이 모듈 시작으로 catalog에 올린다):
//   const WorldSubsystemType types[] = {PlumeWorldSubsystem::Type(), RenderSceneSubsystem::Type(),
//                                       PlumeSceneSubsystem::Type()};
//   auto* scene = world.GetSubsystem<PlumeSceneSubsystem>();
//   bool hooked = scene->IsHooked();
//
// 수명: World subsystem이다. PlumeWorldSubsystem·RenderSceneSubsystem을 선택 의존으로 두어 그
// 둘보다 늦게 초기화되고 먼저 정리된다. 스레드: World 게임 스레드 전용이다.
class ROCKS_PLUMERENDER_API PlumeSceneSubsystem final : public WorldSubsystem,
                                                        public PlumeSceneBridge,
                                                        public RenderParticleSource {
public:
    explicit PlumeSceneSubsystem(Allocator& allocator) noexcept;
    ~PlumeSceneSubsystem() noexcept override;

    PlumeSceneSubsystem(const PlumeSceneSubsystem&) = delete;
    PlumeSceneSubsystem& operator=(const PlumeSceneSubsystem&) = delete;

    // World subsystem 종류다(이름 "PlumeScene", 미리보기 World에도 선다 — 렌더 장면과 같다).
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void PostInitialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // ---- PlumeSceneBridge ----
    // 효과 컴포넌트의 입자 행을 넣는다(경계는 컴포넌트 SceneBounds). WantsRenderScenePrimitive가
    // 거짓이거나 렌더 연결이 없으면 null 행으로 기억한다(설정·연결이 바뀌면 장면이 Render 상태를
    // 다시 만든다 — 메시와 같다). 오류: bridge를 걸지 않음
    // WrongContext, 같은 컴포넌트가 이미 있음 AlreadyExists, 효과 컴포넌트가 아님 TypeMismatch,
    // AddParticlePrimitive 오류, 할당 실패. 실패하면 기록이 남지 않는다.
    Result<void> AddEffect(ObjectHandle component) noexcept override;
    // 행을 뺀다(모르는 컴포넌트는 무동작).
    void RemoveEffect(ObjectHandle component) noexcept override;
    // 행 변환 마커를 세운다(모르는 컴포넌트는 무동작).
    void MarkTransformDirty(ObjectHandle component) noexcept override;
    // 행이 컴포넌트의 지금 custom primitive data를 다시 받게 한다(모르는 컴포넌트는 무동작).
    void MarkCustomPrimitiveDataDirty(ObjectHandle component) noexcept override;
    // tick한 효과의 경계를 고친다(10.18.4절 경계 규칙 — 무리 tick은 모든 표현을, 효과 하나의
    // tick은 그 표현만 본다. 모르는 handle은 무동작).
    void OnInstancesTicked() noexcept override;
    void OnEffectTicked(ObjectHandle component) noexcept override;

    // ---- RenderParticleSource ----
    // World의 입자 프레임을 만든다(10.18.5절 — 실린 행의 효과마다 Sprite 렌더러 묶음, 건너뛰기
    // 아홉). 오류: 프레임 arena 할당 실패.
    Result<void> BuildParticles(FrameArena& arena, Span<const render::ViewDesc> views,
                                render::RenderParticleFrame& out) noexcept override;

    // PlumeWorldSubsystem·RenderSceneSubsystem에 자기를 걸었는가다.
    bool IsHooked() const noexcept {
        return plume_ != nullptr;
    }

    // 장면 표현 수다(Render 상태를 가진 효과 컴포넌트 수).
    uint32 EffectCount() const noexcept {
        return static_cast<uint32>(proxies_.Size());
    }

    // component의 장면 표현이다(없으면 null). 다음 추가·제거까지 유효하다.
    const EffectSceneProxy* FindEffect(ObjectHandle component) const noexcept;

    // 마지막 BuildParticles가 낸 입자 묶음 수다(Sprite 렌더러마다 하나 — 건너뛴 효과, 준비 중인
    // 머티리얼 칸, 입자가 없는 렌더러의 묶음은 세지 않는다). 만든 적이 없거나 마지막 build가
    // 실패했으면 0이다. 엔진 호스트의 레벨 검사가 준비 gate로 읽는다(Docs/Design/Plume/
    // 10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.4절).
    uint32 LastBuiltBatchCount() const noexcept {
        return lastBuiltBatches_;
    }

    // 렌더러 pixelCoverageMode Automatic의 프로젝트 기본값이다(참이면 Enabled — UE
    // DefaultPixelCoverageMode, NiagaraSettings 기본 Enabled). PU12에서 프로젝트 설정·CVar로
    // 옮긴다. 바꾼 값은 다음 렌더러 상태 만들기(효과의 실행 설정이 바뀔 때)부터 듣고, 이미 만든
    // 상태는 그대로다.
    bool DefaultPixelCoverage() const noexcept {
        return defaultPixelCoverage_;
    }

    void SetDefaultPixelCoverage(bool enabled) noexcept {
        defaultPixelCoverage_ = enabled;
    }

    // 머티리얼·텍스처 객체를 에셋 id로 바꾸는 길을 건다(null이면 기본 — World 에셋 매니저
    // Registry, 10.18.6절). 시험이 에셋 매니저 없이 머티리얼을 볼 때 쓴다. 바꾼 길은 다음 tick
    // 알림부터 듣는다. lookup은 떼거나 subsystem이 정리될 때까지 살아 있어야 한다.
    void SetRenderAssetLookup(const PlumeRenderAssetLookup* lookup) noexcept {
        lookup_ = lookup;
    }

private:
    // 행을 빼고 표현을 지운다(index의 표현 — 마지막 표현을 그 자리로 옮긴다).
    void RemoveProxyAt(uint32 index) noexcept;
    // 모든 행을 빼고 표현을 비운다.
    void RemoveAllProxies() noexcept;
    // 표현 하나의 tick을 본다(인스턴스 tick 표지가 바뀌었으면 경계를 고친다).
    void UpdateTickedProxy(EffectSceneProxy& proxy) noexcept;
    // 실행 설정이 바뀌었으면 렌더러 상태를 다시 만들고 tick 직후 값을 읽는다.
    void ReadRendererValues(EffectSceneProxy& proxy, const EffectComponent& effect) noexcept;
    // 렌더러 상태의 머티리얼·텍스처·메시를 풀어 행 자원 묶음이 바뀌었으면 보낸다(10.18.6·10.21.3·
    // 10.21.5절). 잡은 메시 lease는 돌아가기 전에 놓는다.
    void SendRendererResources(EffectSceneProxy& proxy, StringView system) noexcept;
    void SendRendererResourcesLeased(EffectSceneProxy& proxy, StringView system) noexcept;
    // 받아들여진 묶음을 표현에 적고 Mesh 상태의 보낸 목록·앞 목록을 돌린다(rotations는 보내기 전
    // 정한 상태마다의 앞 목록 처리 — 내용이 같았으면 빈다). 기록이 실패하면 기록을 비워 다음
    // tick에 다시 보낸다.
    void RecordSentResources(EffectSceneProxy& proxy, StringView system, bool sent) noexcept;
    // 표현이 새로 쓰기 시작한 실행 설정의 경고 표지를 찾거나 더하고, 실행 설정마다 한 번 낼
    // 경고(아직 그리지 않는 종류)를 낸다(10.21.2절). 표지를 더하지 못하면(할당 실패) 경고는 내고
    // 기억하지 않는다.
    void NoteRuntimeData(const SharedPtr<const PlumeSystemRuntimeData>& data) noexcept;
    // 어느 표현도 쓰지 않는 실행 설정의 경고 표지를 지운다.
    void PruneRuntimeDataWarnings() noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    // 건 대상이다(걸지 않았으면 둘 다 null).
    PlumeWorldSubsystem* plume_ = nullptr;
    RenderSceneSubsystem* scene_ = nullptr;
    Array<EffectSceneProxy> proxies_;
    // 컴포넌트 handle → proxies_ 번호다.
    HashMap<ObjectHandle, uint32> indexOf_;
    // 프레임마다 다시 쓰는 Sprite 프레임 작성기다(Initialize가 만든다).
    UniquePtr<PlumeParticleFrameBuilder> sprites_;
    // 머티리얼·텍스처 에셋 찾기다(lookup_이 null이면 registryLookup_ — Initialize가 만든다).
    const PlumeRenderAssetLookup* lookup_ = nullptr;
    UniquePtr<PlumeRenderAssetLookup> registryLookup_;
    // 행 자원 묶음을 모으는 작업 칸이다(효과마다 다시 쓴다 — groupScratch_는 rangeScratch_ 범위로
    // 세 목록을 나눈 장면 묶음, meshKeyScratch_는 meshScratch_의 비교 키, leaseScratch_는 보내는
    // 동안만 쥐는 메시 lease, rotationScratch_는 상태마다 앞 목록 처리).
    Array<SceneMaterialRef> materialScratch_;
    Array<AssetId> textureScratch_;
    Array<ParticleMeshKey> meshScratch_;
    Array<PlumeSentMeshKey> meshKeyScratch_;
    UniquePtr<PlumeMeshLeaseScratch> leaseScratch_;
    Array<uint8> rotationScratch_;
    Array<PlumeResourceGroupRange> rangeScratch_;
    Array<ParticleResourceGroup> groupScratch_;
    // 표현이 쓰는 실행 설정마다 한 번 낼 경고의 표지다(10.21.2·10.21.5절).
    Array<PlumeRuntimeDataWarnings> dataWarnings_;
    bool defaultPixelCoverage_ = true;
    // BuildParticles마다 하나 오르는 장면 build 번호다(tick 뒤 첫 build에서만 묶음 deltaSeconds를
    // 싣는다 — World pause 중에도 오른다, PUD435).
    uint64 buildSerial_ = 0;
    // 마지막 BuildParticles가 낸 묶음 수다(LastBuiltBatchCount).
    uint32 lastBuiltBatches_ = 0;
    // 프레임 값 uint32 상한 초과를 한 번 알렸다.
    bool overflowReported_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlumeSceneSubsystem, ROCKS_PLUMERENDER_API)
