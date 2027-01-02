#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/StaticMeshCollisionShapes.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

namespace rocks {

struct ComponentAssetReady;

// 정적 메시를 그리는 컴포넌트다(UE UStaticMeshComponent — Docs/Design/EngineRuntime 30.3절).
// 메시 참조는 SoftObjectRef<StaticMesh>다. 렌더 proxy는 나중이다(30.6절). 물리 body 형상은 로드
// 사본의 단순 충돌 원소다(PhysicsModule 7.1.26절).
//
// 메시 로드(33장): World에 ComponentAssetLoader가 있으면 등록 때 메시를 요청하고(slot
// StaticMeshAssetSlot), 준비 통지가 로드 사본(StaticMeshLoadInfo — 확장 bounds·슬롯 수·단순
// 충돌 원소)을
// ApplyLoadedMeshInfo로 넣는다(에셋 객체를 쥐지 않는다 — Registry 수명이 다르다). 요청이 대기
// 중이면 IsReadyToStart가 거짓이다(소유 Actor 시작을 미룬다 — ERD78). 등록된 동안 SetStaticMesh가
// 값을 바꾸면 사본을 지우고 다시 요청한다. 사본은 저장하지 않는 런타임 상태다. 사본이 없으면
// bounds는 위치의 점이다(UE CalcBounds — 메시 없음).
//
// 규약: setter는 값 검증 실패면 InvalidArgument이고 값을 바꾸지 않는다. Mobility는 SetStaticMesh만
// 본다(UE SetStaticMesh — 게임 초기화 뒤 Static이면 거부, 진단 StaticComponentDataChanged). 바뀌면
// Render 다시 보내기를 표시한다.
//
// 사용 예:
//   auto mesh = world.AddComponent<StaticMeshComponent>(actor);
//   world.With<StaticMeshComponent>(mesh.Value(), [&](StaticMeshComponent& component) noexcept {
//       SoftObjectRef<StaticMesh> chair(allocator);
//       (void)chair.TryAssign(chairAsset, {});
//       return component.SetStaticMesh(chair);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Static Mesh", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API StaticMeshComponent : public MeshComponent {
    ROCKS_GENERATED_BODY()

public:
    // 메시 로드 slot이다(ComponentAssetLoader 키 — 33.3절).
    static constexpr uint32 StaticMeshAssetSlot = ComponentMeshAssetSlot;
    // 클래스 기본 충돌 profile(UE StaticMeshComponent.cpp:206 BlockAllDynamic)이다.
    static constexpr const char* StaticMeshCollisionProfileName = "BlockAllDynamic";
    // UE 생성자 기본값(StaticMeshComponent.cpp:208–231)이다.
    static constexpr Color DefaultWireframeColor = Color(255, 255, 255, 255);
    static constexpr int32 DefaultOverriddenLightMapRes = 64;
    static constexpr int32 DefaultSubDivisionStepSize = 32;
    // UE 편집 뒤 clamp(StaticMeshComponent.cpp:1956·2019, ClampMax 4096)를 Rocks는 거부 조건으로
    // 둔다 (24.2.3절): lightmap 해상도는 [4, 4096]의 4의 배수, 세분 step은 [1, 128]이다.
    static constexpr int32 MinOverriddenLightMapRes = 4;
    static constexpr int32 MaxOverriddenLightMapRes = 4096;
    static constexpr int32 OverriddenLightMapResAlignment = 4;
    static constexpr int32 MinSubDivisionStepSize = 1;
    static constexpr int32 MaxSubDivisionStepSize = 128;
    static constexpr float DefaultDistanceFieldIndirectShadowMinVisibility = 0.1f;

    explicit StaticMeshComponent(Allocator& allocator) noexcept
        : MeshComponent(allocator), staticMesh_(allocator), loadedMesh_(allocator) {
    }

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(StaticMeshCollisionProfileName);
    }

    // --- 메시 ---

    const SoftObjectRef<StaticMesh>& GetStaticMesh() const noexcept {
        return staticMesh_;
    }

    // 메시를 바꾼다(같은 값이면 아무것도 하지 않는다). 바뀌면 로드 사본을 지우고 bounds를
    // 무효화하며, 등록된 동안이면 옛 요청을 놓고 새 메시를 요청한다(33.3절 — null이면 놓기만).
    // 오류: 게임 초기화 뒤 Static(InvalidArgument + StaticComponentDataChanged), 잘못된 soft 참조
    // 값, 할당 실패. 요청 실패는 오류가 아니다(Warning 뒤 사본 없이 둔다 — 33.4절).
    Result<void> SetStaticMesh(const SoftObjectRef<StaticMesh>& mesh) noexcept;

    // 로드 사본을 넣는다(30.3절). 로드 통지가 요청한 에셋(requested)과 함께 부른다. 값은 컴포넌트
    // 할당기로 복사한다. convex 점·삼각형 원천(SharedPtr)은 컴포넌트 할당기 것이면 포인터를
    // 나누고(같은 메시 컴포넌트들 — PhysicsModule 7.1.30절 PH6e2), 다른 할당기 것이면 깊게 복사한다
    // (info의 할당기에 수명이 묶이지 않는다). 나눈 원천은 바꾸지 않는다. 넣으면 bounds를 무효화하고
    // 렌더 상태를 갱신하며 물리 상태를 다시 만든다(33.4절 — UE SetStaticMesh). 오류: requested가
    // null이거나 지금 staticMesh(경로 없는 대표 에셋)와 다름(InvalidArgument — 늦게 끝난 옛 요청,
    // 값 유지), 할당 실패(사본을 지운다).
    Result<void> ApplyLoadedMeshInfo(AssetId requested, const StaticMeshLoadInfo& info) noexcept;

    // 로드 사본을 지운다(bounds 무효화·렌더 상태 갱신·물리 상태 다시 만들기 — 33.4절).
    void ClearLoadedMeshInfo() noexcept;

    // --- 소켓(30.3.1절) ---

    // 아래 넷은 읽은 메시의 소켓을 본다. 메시를 읽기 전에는 소켓이 없다.
    bool HasAnySockets() const noexcept override;
    Result<void> CollectSockets(Array<ComponentSocket>& out) const noexcept override;
    bool HasSocket(StringView socket) const noexcept override;
    Result<Transform> GetSocketTransform(StringView socket,
                                         TransformSpace space) const noexcept override;

    // 메시 요청이 통지를 기다리는지다(IsReadyToStart가 본다 — ERD78). loader 항목에서 읽으므로
    // 다른 코드가 slot을 놓아도 어긋나지 않는다. World 밖·등록 전·loader 없음이면 거짓이다.
    bool IsMeshLoadPending() const noexcept;

    // 메시를 읽는 동안 navigation이 충돌 형상을 기다린다(Docs/Design/Navigation 15.4절).
    bool IsNavigationGeometryPending() const noexcept override {
        return IsMeshLoadPending();
    }

    // 메시 요청이 대기 중이면 거짓이다(17.4절 CR4 — 소유 Actor 시작을 미룬다).
    bool IsReadyToStart() const noexcept override {
        return !IsMeshLoadPending() && MeshComponent::IsReadyToStart();
    }

    bool HasLoadedMeshInfo() const noexcept {
        return loadedMeshInfo_;
    }

    usize LoadedMeshMaterialSlotCount() const noexcept {
        return loadedMesh_.materialSlotCount;
    }

    // 로드 사본이다(없으면 기본값 — HasLoadedMeshInfo로 확인한다).
    const StaticMeshLoadInfo& LoadedMeshInfo() const noexcept {
        return loadedMesh_;
    }

    // 이 컴포넌트를 천 환경 충돌로 쓸 때의 형상이다(Docs/Design/ClothSimulation 13.4.7절). 메시가
    // 읽히지 않았으면 null이다. 메시를 휘는 파생 클래스는 휜 형상을 준다. 컴포넌트가 바뀌기 전까지
    // 유효하다.
    virtual const ClothEnvironmentGeometry* ClothEnvironment() const noexcept {
        return loadedMesh_.clothEnvironment.Get();
    }

    // 로드 정보가 있으면 메시 슬롯 수, 없으면 0이다(UE GetNumMaterials — 메시가 없으면 0).
    usize NumMaterials() const noexcept override {
        return loadedMeshInfo_ ? loadedMesh_.materialSlotCount : 0;
    }

    // --- LOD ---

    int32 ForcedLodModel() const noexcept {
        return forcedLodModel_;
    }

    // 0 = 자동, n ≥ 1 = LOD n − 1 고정. 오류: 음수. minLod도 같다.
    Result<void> SetForcedLodModel(int32 model) noexcept;

    // 렌더 장면이 그릴 LOD다(Docs/Design/EngineRuntime 30.9.3절). 설정 render.force_lod, 고정 LOD,
    // 렌더 장면이 화면 크기로 고른 LOD의 차례로 보고 [ComputeMinLod(), 마지막 LOD]로 자른다. 로드
    // 사본이 없으면 0이다.
    int32 RenderLod() const noexcept;

    // 그릴 수 있는 가장 자세한 LOD다(UE ClampedMinLOD). overrideMinLod면 자기 minLod, 아니면 메시의
    // 값을 정점이 있는 첫 LOD와 마지막 LOD 사이로 자른다. 로드 사본이 없으면 0이다.
    int32 ComputeMinLod() const noexcept;

    // 렌더 장면이 화면 크기로 LOD를 골라 주어야 하는지다. LOD를 고정했거나, LOD가 하나거나, Polyte
    // 메시면 아니다.
    bool SelectsLodByScreenSize() const noexcept;

    // 렌더러가 LOD를 고르게 목록으로 보낼 LOD 수다. ComputeMinLod()부터다. LOD를 고정했거나, Polyte
    // 메시거나, LOD가 하나뿐이거나, 실행 중 만든 메시면 0이다.
    uint32 InstanceLodCount() const noexcept;

    // 렌더 장면이 화면 크기로 고른 LOD다(기본 0). 부른 쪽이 렌더 장면에 LOD를 다시 보게 한다.
    void SetDesiredLodFromRender(int32 lod) noexcept {
        desiredLodFromRender_ = lod;
    }

    int32 MinLod() const noexcept {
        return minLod_;
    }

    Result<void> SetMinLod(int32 lod) noexcept;

    bool OverridesMinLod() const noexcept {
        return overrideMinLod_;
    }

    void SetOverrideMinLod(bool enabled) noexcept {
        ChangeField(&StaticMeshComponent::AssignOverrideMinLod, enabled);
    }

    // --- wireframe ---

    Color WireframeColorOverride() const noexcept {
        return wireframeColorOverride_;
    }

    void SetWireframeColorOverride(Color color) noexcept {
        ChangeField(&StaticMeshComponent::AssignWireframeColorOverride, color);
    }

    bool OverridesWireframeColor() const noexcept {
        return overrideWireframeColor_;
    }

    void SetOverrideWireframeColor(bool enabled) noexcept {
        ChangeField(&StaticMeshComponent::AssignOverrideWireframeColor, enabled);
    }

    // 재정의를 켰으면 재정의 색, 아니면 mobility 색이다(UE UStaticMeshComponent::GetWireframeColor
    // — Renderer 42.5c절 RN6c).
    Color WireframeColorForSceneProxy() const noexcept override {
        return overrideWireframeColor_ ? wireframeColorOverride_
                                       : MeshComponent::WireframeColorForSceneProxy();
    }

    // --- World Position Offset ---

    int32 WorldPositionOffsetDisableDistance() const noexcept override {
        return worldPositionOffsetDisableDistance_;
    }

    // 0 = 끄지 않음(cm). 오류: 음수.
    Result<void> SetWorldPositionOffsetDisableDistance(int32 distance) noexcept;

    bool EvaluatesWorldPositionOffset() const noexcept override {
        return evaluateWorldPositionOffset_;
    }

    void SetEvaluateWorldPositionOffset(bool evaluate) noexcept {
        ChangeField(&StaticMeshComponent::AssignEvaluateWorldPositionOffset, evaluate);
    }

    bool WorldPositionOffsetWritesVelocity() const noexcept override {
        return worldPositionOffsetWritesVelocity_;
    }

    void SetWorldPositionOffsetWritesVelocity(bool writes) noexcept {
        ChangeField(&StaticMeshComponent::AssignWorldPositionOffsetWritesVelocity, writes);
    }

    bool EvaluatesWorldPositionOffsetInRayTracing() const noexcept {
        return evaluateWorldPositionOffsetInRayTracing_;
    }

    void SetEvaluateWorldPositionOffsetInRayTracing(bool evaluate) noexcept {
        ChangeField(&StaticMeshComponent::AssignEvaluateWorldPositionOffsetInRayTracing, evaluate);
    }

    // --- 가상 기하(Nanite) ---

    // 지형 component를 대신해 Polyte로만 그리는 메시인가다(RenderInstancePolyteOnly —
    // Docs/Design/Terrain 16.6절). 참이면 이 메시를 가리키는 지형 component가 있을 때만 보인다.
    virtual bool DrawsOnlyAsPolyte() const noexcept {
        return false;
    }

    bool ForcesNaniteForMasked() const noexcept {
        return forceNaniteForMasked_;
    }

    void SetForceNaniteForMasked(bool force) noexcept {
        ChangeField(&StaticMeshComponent::AssignForceNaniteForMasked, force);
    }

    bool DisallowsNanite() const noexcept {
        return disallowNanite_;
    }

    void SetDisallowNanite(bool disallow) noexcept {
        ChangeField(&StaticMeshComponent::AssignDisallowNanite, disallow);
    }

    bool ForcesDisableNanite() const noexcept {
        return forceDisableNanite_;
    }

    void SetForceDisableNanite(bool disable) noexcept {
        ChangeField(&StaticMeshComponent::AssignForceDisableNanite, disable);
    }

    float NanitePixelProgrammableDistance() const noexcept {
        return nanitePixelProgrammableDistance_;
    }

    // 0 = 끄지 않음(cm). 오류: 음수·비유한.
    Result<void> SetNanitePixelProgrammableDistance(float distance) noexcept;

    // --- 조명 ---

    bool OverridesLightMapRes() const noexcept {
        return overrideLightMapRes_;
    }

    void SetOverrideLightMapRes(bool enabled) noexcept {
        ChangeField(&StaticMeshComponent::AssignOverrideLightMapRes, enabled);
    }

    int32 OverriddenLightMapRes() const noexcept {
        return overriddenLightMapRes_;
    }

    // 오류: [4, 4096] 밖·4의 배수가 아님(UE는 4의 배수로 올리고 자른다).
    Result<void> SetOverriddenLightMapRes(int32 resolution) noexcept;

    bool CastsDistanceFieldIndirectShadow() const noexcept {
        return castDistanceFieldIndirectShadow_;
    }

    void SetCastDistanceFieldIndirectShadow(bool cast) noexcept {
        ChangeField(&StaticMeshComponent::AssignCastDistanceFieldIndirectShadow, cast);
    }

    float DistanceFieldIndirectShadowMinVisibility() const noexcept {
        return distanceFieldIndirectShadowMinVisibility_;
    }

    // 오류: [0, 1] 밖·비유한(UE는 UIMin·UIMax이고 proxy가 [0, 1]로 자른다 — StaticMeshSceneProxy).
    Result<void> SetDistanceFieldIndirectShadowMinVisibility(float visibility) noexcept;

    bool OverridesDistanceFieldSelfShadowBias() const noexcept {
        return overrideDistanceFieldSelfShadowBias_;
    }

    void SetOverrideDistanceFieldSelfShadowBias(bool enabled) noexcept {
        ChangeField(&StaticMeshComponent::AssignOverrideDistanceFieldSelfShadowBias, enabled);
    }

    float DistanceFieldSelfShadowBias() const noexcept {
        return distanceFieldSelfShadowBias_;
    }

    // 오류: 음수·비유한(UE는 proxy가 0 이상으로 자른다 — StaticMeshSceneProxy).
    Result<void> SetDistanceFieldSelfShadowBias(float bias) noexcept;

    // 재정의를 켰으면 이 컴포넌트의 값, 아니면 로드 사본의 메시 값이다(UE StaticMeshSceneProxy).
    float EffectiveDistanceFieldSelfShadowBias() const noexcept override;

    bool UsesSubDivisions() const noexcept {
        return useSubDivisions_;
    }

    void SetUseSubDivisions(bool use) noexcept {
        ChangeField(&StaticMeshComponent::AssignUseSubDivisions, use);
    }

    int32 SubDivisionStepSize() const noexcept {
        return subDivisionStepSize_;
    }

    // 오류: [1, 128] 밖(UE 편집 뒤 clamp).
    Result<void> SetSubDivisionStepSize(int32 step) noexcept;

    // --- 충돌·그리기 ---

    bool UsesDefaultCollision() const noexcept {
        return useDefaultCollision_;
    }

    // 메시 BodySetup의 기본 충돌을 쓴다(충돌 데이터 — Render 다시 보내기를 표시하지 않는다).
    // SetCollisionProfileName이 끈다(UE StaticMeshComponent.cpp:2621). 표지는 다음 사본 넣기 때
    // 적용한다(메시 값을 자기 값으로 들인다 — UE UpdateCollisionFromStaticMesh는 등록 때,
    // PhysicsModule 7.1.28절).
    void SetUseDefaultCollision(bool use) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &StaticMeshComponent::AssignUseDefaultCollision, use);
    }

    bool SortsTriangles() const noexcept {
        return sortTriangles_;
    }

    void SetSortTriangles(bool sort) noexcept {
        ChangeField(&StaticMeshComponent::AssignSortTriangles, sort);
    }

    bool ReversesCulling() const noexcept {
        return reverseCulling_;
    }

    void SetReverseCulling(bool reverse) noexcept {
        ChangeField(&StaticMeshComponent::AssignReverseCulling, reverse);
    }

    // 지역 bounds를 Transform 행렬로 옮긴다(UE CalcBounds(LocalToWorld) — 정보가 없으면 그 위치의
    // 점).
    ComponentBounds CalcBounds(const Transform& world) const noexcept override;

    // 메시 정보가 없고 메시를 골랐으면 메시의 지역 bounds를 source에 묻는다.
    bool TryBoundsFromAssets(const Transform& world, ComponentAssetBoundsSource& source,
                             ComponentBounds& bounds) const noexcept override;

    // --- 텍스처 스트리밍 ---

    bool IgnoresInstanceForTextureStreaming() const noexcept {
        return ignoreInstanceForTextureStreaming_;
    }

    void SetIgnoreInstanceForTextureStreaming(bool ignore) noexcept {
        ChangeField(&StaticMeshComponent::AssignIgnoreInstanceForTextureStreaming, ignore);
    }

    float StreamingDistanceMultiplier() const noexcept {
        return streamingDistanceMultiplier_;
    }

    // 오류: 음수·비유한(UE ClampMin 0).
    Result<void> SetStreamingDistanceMultiplier(float multiplier) noexcept;

protected:
    AssetId MeshSlotMaterial(uint32 slot) const noexcept override;

    // override 값이 없을 때의 단순 형상 재질이다(PhysicsModule 7.1.31절 PH7a2·7.1.32절 PH7b1b — UE
    // GetSimplePhysicalMaterial): 메시 물리 재질(UE BodySetup PhysMaterial) → 머티리얼 슬롯 0의
    // 물리 재질(override 머티리얼 슬롯 0의 값, 없으면 메시 슬롯 0 값) → 기본 재질. 사본이 없으면
    // 기본 재질이다.
    BodyMaterial FallbackBodyMaterial() const noexcept override;

    // 삼각형 슬롯별 재질 표다(PhysicsModule 7.1.32절 PH7b2 — UE GetComplexPhysicalMaterials): body
    // override면 비우고(모든 삼각형이 override), 아니면 메시 슬롯마다 override 머티리얼 값 또는
    // 메시 슬롯 머티리얼 값이다(BodySetup PhysMaterial은 건너뛴다). 사본에 삼각형이 없으면 비운다.
    Result<void> BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept override;

    // 슬롯별 물리 재질 마스크 표다(PhysicsModule 14.8절): override 머티리얼이 있는 슬롯은 그
    // 머티리얼의 것, 아니면 메시 슬롯 머티리얼의 것이다. body override가 있거나 삼각형이 없거나
    // 메시 UV로 쓸 수 있는 마스크가 하나도 없으면 비운다.
    Result<void>
    BuildTriangleMasks(Array<SharedPtr<const TriangleMaterialMask>>& out) const noexcept override;

    bool UsesMaterialMasks() const noexcept override {
        return true;
    }

    // 로드 정보가 있으면 메시 슬롯 수, 없으면 메시 슬롯 상한(30.2절 ERD62).
    usize SlotOverlayLimit() const noexcept override {
        return loadedMeshInfo_ ? loadedMesh_.materialSlotCount
                               : static_cast<usize>(MaxMaterialSlots);
    }

    // 로드 정보의 확장 bounds × boundsScale이다(UE CalcBounds — StaticMeshComponent.cpp:662).
    // 정보가 없으면 거짓(위치의 점).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    bool TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                  ComponentBounds& local) const noexcept override;

    // 메시의 지역 bounds mesh(boundsScale을 곱하기 전)를 Component의 지역 bounds로 옮겨 local에
    // 쓰고 참이다. 기본은 boundsScale을 곱한다. 상자 하나로 옮길 수 없는 파생(인스턴스)은 거짓을
    // 내고 CalcMeshBounds만 쓴다. TryLocalBounds와 TryLocalBoundsFromAssets가 함께 쓴다.
    virtual bool TryLocalMeshBounds(const ComponentBounds& mesh,
                                    ComponentBounds& local) const noexcept;

    // 메시의 지역 bounds mesh(boundsScale을 곱하기 전)로 월드 경계를 계산한다. CalcBounds와
    // TryBoundsFromAssets가 함께 쓴다. 기본은 TryLocalMeshBounds의 상자를 옮긴다. 상자 하나로 옮길
    // 수 없는 파생(인스턴스)이 재정의한다.
    virtual ComponentBounds CalcMeshBounds(const Transform& world,
                                           const ComponentBounds& mesh) const noexcept;

    // Render 상태(23.7절 RS0b4b — UE CreateRenderState_Concurrent·SendRenderTransform_Concurrent):
    // 보이면 월드 렌더 장면에 프리미티브로 넣고, 변환은 표지만 세운다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

    // 등록 때 메시를 요청한다(33.3절 1). 기반 등록이 먼저다.
    Result<void> OnRegister() noexcept override;
    // 해제 때 메시 요청·lease를 놓고 사본을 지운다(33.3절 4).
    void OnUnregister() noexcept override;

    // 로드 사본의 충돌 원소를 더한다(PhysicsModule 7.1.26절 — 사본이 없으면 원소 없음, body 없음).
    // 메시 complexity로 단순 원소와 삼각형 메시 원소의 질의 역할을 정한다(7.1.29절 PH6d1b —
    // ComplexAsSimple은 운동 규칙: Dynamic body에서는 단순 형상이 시뮬레이션한다). 오류: 할당 실패.
    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;

    // 충돌 형상 소스다(EngineRuntime 46.5절). 기본은 로드 사본의 값이고, 사본이 없으면 빈다. 오류:
    // 파생이 형상을 만들다 할당에 실패함.
    virtual Result<StaticMeshCollisionShapes> CollisionShapes() const noexcept;

    // 로드 사본이 들어오거나 지워졌을 때, bounds와 시스템 상태를 다시 맞추기 전에 불린다. 메시에서
    // 만든 값을 쥔 파생 클래스가 그 값을 버린다.
    virtual void OnMeshInfoChanged() noexcept {
    }

    // 메시 공간의 소켓 변환을 컴포넌트 공간으로 옮긴다. 메시를 휘는 파생이 재정의한다.
    virtual Transform PlaceSocket(const Transform& socket) const noexcept;

    // OnLoadedMeshChanged가 렌더 상태를 다루는 방법이다. InPlace는 파생 클래스가 장면의
    // 프리미티브를 이미 고쳤을 때이고 렌더 상태를 건드리지 않는다.
    enum class LoadedMeshRenderChange : uint8 {
        Recreate,
        InPlace
    };

    // 메시 모양이 바뀐 뒤 bounds·렌더·물리·내비게이션을 다시 맞춘다(33.4절). 사본 교체가 부르고,
    // 모양을 바꾸는 파생 클래스도 부른다.
    void
    OnLoadedMeshChanged(LoadedMeshRenderChange change = LoadedMeshRenderChange::Recreate) noexcept;

    // profile을 바꾸면 메시 기본 충돌을 끈다(UE SetCollisionProfileName — :2621).
    void OnCollisionProfileNameSet() noexcept override {
        SetUseDefaultCollision(false);
    }

    // 메시 기본 충돌을 쓰는 동안에는 자기 값이 쓰이지 않는다(UE AreAllCollisionUsingDefault).
    bool UsesOwnCollision() const noexcept override {
        return !useDefaultCollision_ && MeshComponent::UsesOwnCollision();
    }

    // 메시 기본 충돌을 쓰고 사본이 있으면 그 값을 옮긴다. 사본이 없으면 들어올 때 옮긴다.
    Result<void> AlignOwnCollision() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 고른 메시의 정보가 아직 없으면 지역 bounds를 source에 물어 mesh에 쓰고 참이다.
    bool FindWaitedMeshBounds(ComponentAssetBoundsSource& source,
                              ComponentBounds& mesh) const noexcept;

    // 지역 bounds의 크기에 boundsScale을 곱한 값이다.
    ComponentBounds ScaledMeshBounds(const ComponentBounds& mesh) const noexcept;

    // 메시 참조다. 리플렉션 쓰기(인스펙터·레벨 에디터 배치·prefab override)는 setter를 지나고
    // undo는 Apply로 메시를 다시 요청한다(33.3절 1 ERD168 — 실행 중 API는 SetStaticMesh).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RestartMeshLoad", Name = "staticMesh", Edit,
                   Category = "Static Mesh")
    SoftObjectRef<StaticMesh> staticMesh_;
    ROCKS_SETTER(AssignStaticMesh, staticMesh_)
    // 렌더 상태를 다시 만들면 새 LOD가 준비될 때까지 메시가 사라지므로 렌더 장면에 알리기만 한다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderPrimitiveLodDirty", Name = "forcedLodModel",
                   Edit, Advanced, Category = "LOD", Min = 0,
                   Help = "LOD to draw plus one. Zero picks the LOD by screen size.")
    int32 forcedLodModel_ = 0;
    ROCKS_SETTER(AssignForcedLodModel, forcedLodModel_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderPrimitiveLodDirty", Name = "minLod", Edit,
                   Advanced, Category = "LOD", Min = 0, EnableIf = "overrideMinLod",
                   DisplayName = "Min LOD")
    int32 minLod_ = 0;
    ROCKS_SETTER(AssignMinLod, minLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderPrimitiveLodDirty", Name = "overrideMinLod",
                   Edit, Advanced, Category = "LOD", DisplayName = "Override Min LOD")
    bool overrideMinLod_ = false;
    ROCKS_SETTER(AssignOverrideMinLod, overrideMinLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "wireframeColorOverride", Edit, Advanced, Category = "Rendering",
                   EnableIf = "overrideWireframeColor")
    Color wireframeColorOverride_ = DefaultWireframeColor;
    ROCKS_SETTER(AssignWireframeColorOverride, wireframeColorOverride_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "overrideWireframeColor", Edit, Category = "Rendering", InlineToggle)
    bool overrideWireframeColor_ = false;
    ROCKS_SETTER(AssignOverrideWireframeColor, overrideWireframeColor_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
        Name = "worldPositionOffsetDisableDistance", Edit, Advanced, Category = "Rendering",
        Min = 0, Units = "Centimeters",
        Help = "Distance beyond which world position offset is off. Zero means no limit.")
    int32 worldPositionOffsetDisableDistance_ = 0;
    ROCKS_SETTER(AssignWorldPositionOffsetDisableDistance, worldPositionOffsetDisableDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "evaluateWorldPositionOffset", Edit, Advanced, Category = "Rendering")
    bool evaluateWorldPositionOffset_ = true;
    ROCKS_SETTER(AssignEvaluateWorldPositionOffset, evaluateWorldPositionOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "worldPositionOffsetWritesVelocity", Edit, Advanced,
                   Category = "Rendering")
    bool worldPositionOffsetWritesVelocity_ = true;
    ROCKS_SETTER(AssignWorldPositionOffsetWritesVelocity, worldPositionOffsetWritesVelocity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "evaluateWorldPositionOffsetInRayTracing", Edit, Advanced,
                   Category = "Ray Tracing")
    bool evaluateWorldPositionOffsetInRayTracing_ = false;
    ROCKS_SETTER(AssignEvaluateWorldPositionOffsetInRayTracing,
                 evaluateWorldPositionOffsetInRayTracing_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "forceNaniteForMasked", Edit, Advanced, Category = "Rendering",
                   DisplayName = "Force Polyte for Masked")
    bool forceNaniteForMasked_ = false;
    ROCKS_SETTER(AssignForceNaniteForMasked, forceNaniteForMasked_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "disallowNanite", Edit, Advanced, Category = "Rendering",
                   DisplayName = "Disallow Polyte")
    bool disallowNanite_ = false;
    ROCKS_SETTER(AssignDisallowNanite, disallowNanite_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "forceDisableNanite", DisplayName = "Force Disable Polyte")
    bool forceDisableNanite_ = false;
    ROCKS_SETTER(AssignForceDisableNanite, forceDisableNanite_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "nanitePixelProgrammableDistance", Edit, Advanced,
                   DisplayName = "Polyte Pixel Programmable Distance", Category = "Rendering",
                   Min = 0, Units = "Centimeters")
    float nanitePixelProgrammableDistance_ = 0.0f;
    ROCKS_SETTER(AssignNanitePixelProgrammableDistance, nanitePixelProgrammableDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "overrideLightMapRes", Edit, Category = "Lighting", InlineToggle)
    bool overrideLightMapRes_ = false;
    ROCKS_SETTER(AssignOverrideLightMapRes, overrideLightMapRes_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "overriddenLightMapRes", Edit, Category = "Lighting", Min = 4, Max = 4096,
                   Step = 4, EnableIf = "overrideLightMapRes",
                   Help = "Light map resolution. Must be a multiple of 4.")
    int32 overriddenLightMapRes_ = DefaultOverriddenLightMapRes;
    ROCKS_SETTER(AssignOverriddenLightMapRes, overriddenLightMapRes_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
        Name = "castDistanceFieldIndirectShadow", Edit, Advanced, Category = "Lighting",
        EnableIf = "mobility != ComponentMobility::Static && castShadow && castDynamicShadow",
        DisplayName = "Distance Field Indirect Shadow")
    bool castDistanceFieldIndirectShadow_ = false;
    ROCKS_SETTER(AssignCastDistanceFieldIndirectShadow, castDistanceFieldIndirectShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "distanceFieldIndirectShadowMinVisibility", Edit, Advanced,
                   Category = "Lighting", Min = 0, Max = 1,
                   EnableIf = "mobility != ComponentMobility::Static && castShadow && "
                              "castDynamicShadow && castDistanceFieldIndirectShadow",
                   DisplayName = "Distance Field Indirect Shadow Min Visibility")
    float distanceFieldIndirectShadowMinVisibility_ =
        DefaultDistanceFieldIndirectShadowMinVisibility;
    ROCKS_SETTER(AssignDistanceFieldIndirectShadowMinVisibility,
                 distanceFieldIndirectShadowMinVisibility_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "overrideDistanceFieldSelfShadowBias", Edit, Advanced,
                   Category = "Lighting", EnableIf = "affectDistanceFieldLighting")
    bool overrideDistanceFieldSelfShadowBias_ = false;
    ROCKS_SETTER(AssignOverrideDistanceFieldSelfShadowBias, overrideDistanceFieldSelfShadowBias_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "distanceFieldSelfShadowBias", Edit, Advanced, Category = "Lighting",
                   Min = 0,
                   EnableIf = "overrideDistanceFieldSelfShadowBias && affectDistanceFieldLighting")
    float distanceFieldSelfShadowBias_ = 0.0f;
    ROCKS_SETTER(AssignDistanceFieldSelfShadowBias, distanceFieldSelfShadowBias_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "useSubDivisions")
    bool useSubDivisions_ = true;
    ROCKS_SETTER(AssignUseSubDivisions, useSubDivisions_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "subDivisionStepSize")
    int32 subDivisionStepSize_ = DefaultSubDivisionStepSize;
    ROCKS_SETTER(AssignSubDivisionStepSize, subDivisionStepSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsFieldAssigned", Name = "useDefaultCollision",
                   Edit, Category = "Collision", Help = "Use the collision settings of the mesh.")
    bool useDefaultCollision_ = false;
    ROCKS_SETTER(AssignUseDefaultCollision, useDefaultCollision_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "sortTriangles", Edit, Advanced, Category = "Lighting")
    bool sortTriangles_ = false;
    ROCKS_SETTER(AssignSortTriangles, sortTriangles_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "reverseCulling", Edit, Advanced, Category = "Lighting")
    bool reverseCulling_ = false;
    ROCKS_SETTER(AssignReverseCulling, reverseCulling_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "ignoreInstanceForTextureStreaming", Edit, Advanced,
                   Category = "Texture Streaming")
    bool ignoreInstanceForTextureStreaming_ = false;
    ROCKS_SETTER(AssignIgnoreInstanceForTextureStreaming, ignoreInstanceForTextureStreaming_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
        Name = "streamingDistanceMultiplier", Edit, Advanced, Category = "Texture Streaming",
        Min = 0,
        Help =
            "Scale of the texture streaming resolution for UV 0. Higher values stream more detail.")
    float streamingDistanceMultiplier_ = 1.0f;
    ROCKS_SETTER(AssignStreamingDistanceMultiplier, streamingDistanceMultiplier_)

    // 메시 로드 통지 함수다(33.4절 — 에셋 범위에서 사본, World 범위에서 넣기).
    static void OnMeshReady(const ComponentAssetReady& ready) noexcept;
    // staticMesh를 요청한다(null이면 요청 없음 — 옛 요청 놓기는 호출자가 한다). 실패는
    // Warning이고 대기하지 않는다(33.4절).
    void RequestMeshLoad() noexcept;
    // 메시 요청을 놓는다(대기 해제·lease 놓기).
    void ReleaseMeshLoad() noexcept;
    // 참조가 바뀐 뒤의 교체다(옛 요청 놓기·사본 지우기·Render 다시 만들기 표시·등록된 동안 새
    // 요청). SetStaticMesh가 부르고, `staticMesh` 필드 Apply라 리플렉션 쓰기(setter
    // AssignStaticMesh — 편집·경로 쓰기)와 undo·취소 되쓰기도 부른다(33.3절 1 ERD168).
    void RestartMeshLoad() noexcept;
    const StaticMeshSocketInfo* FindSocket(StringView socket) const noexcept;
    // 소켓이 생기거나 옮겨졌거나 없어졌으면 자식에게 알린다.
    void NotifySocketsMoved() noexcept;
    // 시스템 상태 하나를 지금 다시 만든다(실패는 Warning — 조용히 넘기지 않는다).
    void RecreateLoadedMeshState(SystemStateKind kind) noexcept;

    // 로드 사본(저장하지 않는다 — 30.3절).
    ROCKS_NATIVE() bool loadedMeshInfo_ = false;
    ROCKS_NATIVE() StaticMeshLoadInfo loadedMesh_;
    // 마지막으로 알렸을 때 소켓이 있었는지다.
    ROCKS_NATIVE() bool hadSockets_ = false;
    // 메시 UV로 쓸 수 없는 override 마스크들의 키다(슬롯·메시·머티리얼·UV 채널). 없으면 0이다.
    uint64 UnusableMaskKey() const noexcept;

    // 메시 UV로 쓸 수 없다고 알린 override 마스크들의 키다(UnusableMaskKey — 같은 것을 다시 알리지
    // 않는다). 0이면 알린 적이 없다.
    ROCKS_NATIVE() mutable uint64 reportedMaskKey_ = 0;
    // 렌더 장면이 화면 크기로 고른 LOD다(30.9.3절).
    ROCKS_NATIVE() int32 desiredLodFromRender_ = 0;
};

} // namespace rocks
