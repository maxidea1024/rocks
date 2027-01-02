#pragma once

#include <Base/Compiler.h>
#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Math/Color.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Material/Material.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Physics/TriangleMaterialMask.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace rocks {

struct ComponentAssetReady;

// 머티리얼을 가진 메시 컴포넌트의 기반이다(UE UMeshComponent — Docs/Design/EngineRuntime 30.2절).
// 데이터만 있다: 머티리얼 해석(override → 메시 슬롯 머티리얼, overlay 우선순위)은 메시 슬롯 정보를
// 아는 렌더 proxy(RS1) 몫이다. 머티리얼 참조는 SoftObjectRef다(World 객체 → 에셋 — 30.1절).
//
// override 머티리얼 로드(PhysicsModule 7.1.32절 PH7b1b, 엔진 런타임 33장 slot 테이블): 등록된 동안
// override 슬롯 i의 머티리얼을 ComponentAssetLoader slot ComponentMaterialSlotFirst + i로 요청하고,
// 준비 통지가 시스템별 몫을 채운다 — 지금은 물리(머티리얼 사슬의 물리 재질 값), 렌더는 RS0b3에서
// 같은 통지에 붙는다. null이 아닌 override가 ComponentMaterialSlotCount 번호 밖에 있으면 등록을
// 거부한다(오류 로그 — 조용히 자르지 않는다, 뒤쪽 null은 세지 않는다). 등록 때 요청이 대기 중이면
// 시작을 미루고 body를 만들지 않는다(다음 우선순위 재질로 시뮬레이션하지 않는다). 등록 뒤
// SetMaterial은 다시 요청하고 새 값이 올 때까지 지금 값을 두며, 값이 오면 body에 접촉 값만
// 보낸다(UE SetMaterial — 질량은 다시 계산하지 않는다).
//
// 규약(24.3.5절과 같다): setter는 Mobility를 보지 않는다(UE SetMaterial·SetOverlayMaterial). 값
// 검증 실패는 InvalidArgument이고 값을 바꾸지 않는다. 바뀌면 Render 다시 보내기를 표시한다. 할당
// 실패면 값을 유지한다.
//
// 사용 예:
//   world.With<StaticMeshComponent>(mesh, [&](StaticMeshComponent& component) noexcept {
//       SoftObjectRef<MaterialBase> red(allocator);
//       (void)red.TryAssign(redMaterialAsset, {});
//       return component.SetMaterial(1, red);   // 슬롯 0은 null(메시 머티리얼)로 늘어난다
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLDINTEGRATION_API MeshComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 슬롯 번호 상한(배타)이다(메시 머티리얼 슬롯 상한 StaticMeshMaxMaterialSlots와 같다 — 30.2절,
    // StaticMeshComponent.cpp가 static_assert로 묶는다).
    static constexpr int32 MaxMaterialSlots = 65535;

    // UE MeshComponent.cpp:27 — 메시 계열은 그림자와 occluder를 켠다.
    explicit MeshComponent(Allocator& allocator) noexcept
        : PrimitiveComponent(allocator), overrideMaterials_(allocator), overlayMaterial_(allocator),
          materialSlotsOverlayMaterial_(allocator), overrideSlotMaterials_(allocator),
          overrideSlotMasks_(allocator), overrideSlotStates_(allocator),
          runtimeMaterials_(allocator), overrideSlotRequests_(allocator) {
        castShadow_ = true;
        useAsOccluder_ = true;
        // UE MeshComponent.cpp:32 bCanEverAffectNavigation = true.
        canEverAffectNavigation_ = true;
    }

    // 이 컴포넌트의 화면 속도를 한 프레임 지운다(UE UPrimitiveComponent::ResetSceneVelocity).
    // 순간 이동한 뒤 부르면 motion blur와 시간 누적이 긴 잔상을 남기지 않는다. 이동만으로는
    // 지워지지 않는다(TeleportMode는 물리에만 쓴다). Render 상태가 없으면 무동작이다.
    //
    // 사용 예:
    //   (void)mesh.SetWorldLocation(target, TeleportMode::TeleportPhysics);
    //   mesh.ResetSceneVelocity();
    void ResetSceneVelocity() noexcept;

    // --- 머티리얼 override ---

    usize NumOverrideMaterials() const noexcept {
        return overrideMaterials_.Size();
    }

    // 슬롯 index의 override다(범위 밖이면 nullptr — 원소가 null 참조여도 메시 슬롯 머티리얼을
    // 쓴다).
    const SoftObjectRef<MaterialBase>* OverrideMaterial(int32 index) const noexcept;

    // 슬롯 index의 override를 정한다(UE SetMaterial — 짧으면 null로 늘린다, MeshComponent.cpp:76).
    // 등록된 동안이면 그 슬롯을 다시 요청한다(위 설명). 오류: index < 0 또는 ≥ MaxMaterialSlots,
    // 잘못된 soft 참조 값(InvalidArgument), 등록된 동안 null이 아닌 머티리얼을
    // index ≥ ComponentMaterialSlotCount에 둠(CapacityExceeded — 오류 로그, 값 유지), 할당
    // 실패(값 유지). 같은 값이면 아무것도 하지 않는다. 그 슬롯의 런타임 머티리얼은 놓는다(같은
    // 에셋이어도 — UE에서 MID 자리에 에셋을 넣는 것과 같다).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetMaterial(int32 index, const SoftObjectRef<MaterialBase>& material) noexcept;

    // 번호가 count 이상인 override 슬롯을 없앤다(UE UDynamicMeshComponent::SetNumMaterials). 그
    // 슬롯의 런타임 머티리얼은 놓고 메시 슬롯 머티리얼로 돌아간다. 슬롯이 count보다 많지 않으면
    // 아무것도 하지 않는다. 오류: 필드 통지를 낼 수 없는 문맥이면 그 오류다(값 유지).
    //
    // 사용 예(override를 모두 없앤다 — UE EmptyOverrideMaterials):
    //   (void)mesh.TruncateOverrideMaterials(0);
    Result<void> TruncateOverrideMaterials(usize count) noexcept;

    // 렌더 장면에 프리미티브가 있는지다. 숨었거나 메시나 렌더 장면이 없으면 Render 상태가 있어도
    // 거짓이다.
    bool HasRenderPrimitive() const noexcept {
        return renderPrimitiveGeneration_ != 0;
    }

    // --- 실행 중 만든 메시(Docs/Design/UiToolkit 53.11.7절 UH6e2) ---

    // 이 컴포넌트가 그리는 실행 중 메시다(없으면 null). 파생이 재정의하고, 메시가 바뀌면 render
    // state를 다시 만들게 표시한다(MarkRenderStateDirtyIfPresent). 앞 메시와 새 메시는 한
    // packet에서 바뀐다. section의 머티리얼은 SectionMaterial이다. 메시 에셋을 그리는 컴포넌트는
    // null이다.
    // SkinnedMeshComponent 파생은 쓸 수 없다(늘 메시 에셋을 그린다).
    //
    // 파생은 Render 상태도 만든다: WantsSystemState(Render)가 참이고, CreateSystemState(Render)가
    // CreateRenderPrimitive(메시가 있는가), DestroySystemState(Render)가 DestroyRenderPrimitive를
    // 부른다. 변환은 이 클래스가 보낸다.
    virtual SharedPtr<SceneMesh> RuntimeMesh() const noexcept {
        return nullptr;
    }

    // RuntimeMesh의 section을 그리는 머티리얼이다. 기반은 section 번호를 슬롯 번호로 본다.
    // section마다 슬롯을 따로 정하는 파생(DynamicMeshComponent)이 재정의하고, 답이 달라지면 render
    // state를 다시 만들게 표시한다.
    virtual SceneMaterialRef SectionMaterial(uint32 section) const noexcept {
        return RenderMaterial(section);
    }

    // 메시 슬롯 수다(UE GetNumMaterials — 기반은 실행 중 메시의 section 수, 없으면 0.
    // StaticMeshComponent는 로드 정보의 슬롯 수). override 수는 NumOverrideMaterials다.
    virtual usize NumMaterials() const noexcept;

    // --- 런타임 머티리얼(Docs/Design/Terrain 14.4.2절 TNR1c2 — UE UMaterialInstanceDynamic) ---
    //
    // 슬롯의 머티리얼 값을 실행 중에 바꾼다. 값은 World::GetRenderMaterialScene으로 바꾸고, 값만
    // 바꾸면 메시를 다시 보내지 않는다. 등록된 동안만 쓸 수 있고 등록 해제 때 놓는다. 저장하지
    // 않는다(저장·복제하면 부모 override만 남는다).
    //
    // 사용 예:
    //   auto made = mesh.CreateRuntimeMaterial(0);             // 지금 머티리얼을 부모로
    //   RenderMaterialScene* materials = mesh.GetWorld().GetRenderMaterialScene();
    //   (void)materials->SetVector(made.Value(), tint, LinearColor(1.0f, 0.0f, 0.0f, 1.0f));
    //   (void)mesh.SetScalarOnMaterials(damage, 0.7f);         // 이 이름이 있는 모든 슬롯

    // 슬롯 index의 런타임 머티리얼이다(없으면 null 번호).
    RuntimeMaterialId RuntimeMaterial(int32 index) const noexcept;

    // 슬롯 index를 런타임 머티리얼로 그린다(UE SetMaterial(MID)). 사용자를 하나 잡고, override는 그
    // 부모가 된다(물리 재질을 부모에서 읽는다). 여러 컴포넌트가 하나를 함께 쓸 수 있다. 같은 것이면
    // 아무것도 하지 않는다. 오류(값 유지): 등록되지 않았거나 World에 접점이 없음 NotReady, null
    // 번호 InvalidArgument, 이 World가 모르는 번호 NotFound, index ≥ ComponentMaterialSlotCount
    // CapacityExceeded, 나머지는 SetMaterial과 같다.
    Result<void> SetRuntimeMaterial(int32 index, RuntimeMaterialId material) noexcept;

    // 슬롯 index의 런타임 머티리얼을 만들어 쓴다(UE CreateDynamicMaterialInstance). source가 있으면
    // 먼저 그 에셋으로 SetMaterial한다. 이미 런타임 머티리얼이면 그것을 돌려주고, 아니면 지금
    // 머티리얼(override, 메시 슬롯 순)을 부모로 만든다. 사용자는 이 컴포넌트다(더 오래 쓰려면
    // AddRuntimeMaterialUser). 오류: 머티리얼이 없음(메시를 읽기 전 포함) NotFound, 나머지는
    // SetRuntimeMaterial과 같다. source로 바꾼 override는 그 뒤에 실패해도 남는다(장면이 없어
    // NotReady여도 — UE와 같다). 제 런타임 머티리얼을 만드는 파생(WorldWidgetComponent)은 재정의해
    // 그것을 돌려준다.
    virtual Result<RuntimeMaterialId> CreateRuntimeMaterial(int32 index,
                                                            AssetId source = {}) noexcept;

    // 이름이 parameter인 파라미터가 있는 모든 슬롯에 값을 넣는다(UE
    // SetScalarParameterValueOnMaterials). 에셋으로 그리던 슬롯은 런타임 머티리얼로 바뀐다. 그
    // 이름이 없는 슬롯은 그대로다. 아직 준비되지 않아 모르는 슬롯은 바꾸고 값을 적어 두며, 준비될
    // 때 없으면 조용히 뺀다. 슬롯 overlay 머티리얼에는 넣지 않는다. 오류: 등록되지 않았거나 접점이
    // 없거나 슬롯을 모름(메시를 읽기 전 — override가 있어도) NotReady, 빈 이름 InvalidArgument, 첫
    // 슬롯 오류(나머지 슬롯에는 넣는다. ComponentMaterialSlotCount 밖의 슬롯은 CapacityExceeded).
    Result<void> SetScalarOnMaterials(Name parameter, float value) noexcept;
    // Vector 파라미터다(UE SetVectorParameterValueOnMaterials). 규칙은 위와 같다.
    Result<void> SetVectorOnMaterials(Name parameter, const LinearColor& value) noexcept;

    // --- 이름으로 넣는 custom primitive data (Docs/Design/Renderer 58.7절) ---
    //
    // 머티리얼이 "Use Custom Primitive Data"로 읽는 파라미터의 번호를 이름으로 찾는다. 슬롯을
    // 0번부터 보고, 그 이름과 종류의 파라미터가 custom primitive data를 읽는 첫 슬롯의 번호를 쓴다
    // (UE SetScalarParameterForCustomPrimitiveData). 메시를 다시 보내지도 머티리얼을 바꾸지도
    // 않는다. 값을 자주 바꾸는 코드는 번호를 한 번 찾아 두고 SetCustomPrimitiveData를 쓴다.
    //
    // 사용 예:
    //   if (auto set = mesh.SetScalarForCustomPrimitiveData(damage, 0.7f); !set) {
    //       return set;   // NotReady면 머티리얼을 읽은 뒤 다시 부른다
    //   }
    //
    // 오류: 빈 이름 InvalidArgument, 그런 파라미터가 없음 NotFound, 등록되지 않았거나 메시나 앞
    // 슬롯의 머티리얼을 아직 읽지 못함 NotReady. 실패하면 값은 그대로다.
    Result<uint32> CustomPrimitiveDataIndexForScalar(Name parameter) const noexcept;
    Result<uint32> CustomPrimitiveDataIndexForVector(Name parameter) const noexcept;
    // 실행 중 값을 넣는다(저장하지 않는다). Vector는 번호부터 넷이고, 마지막 번호를 넘는 성분은
    // 버린다(머티리얼이 0으로 읽는다). 오류: 위와 같고, 비유한 값 InvalidArgument, 할당 실패.
    Result<void> SetScalarForCustomPrimitiveData(Name parameter, float value) noexcept;
    Result<void> SetVectorForCustomPrimitiveData(Name parameter, const LinearColor& value) noexcept;
    // 저장하는 기본값을 넣는다(UE SetScalarParameterForDefaultCustomPrimitiveData). 실행 중 값은
    // 버린다. 오류는 위와 같다.
    Result<void> SetScalarForDefaultCustomPrimitiveData(Name parameter, float value) noexcept;
    Result<void> SetVectorForDefaultCustomPrimitiveData(Name parameter,
                                                        const LinearColor& value) noexcept;

    // 슬롯 slot을 그리는 머티리얼이다(UE GetMaterial): 런타임 머티리얼, 비어 있지 않은 override,
    // 메시 슬롯 머티리얼 순이고 모두 없으면 null(엔진 기본 머티리얼)이다. 렌더 장면이 이 값을
    // 그린다. 머티리얼을 스스로 만들어 갖는 컴포넌트(지형의 Polyte 메시, 월드 위젯)가 재정의한다.
    // 재정의한 값이 바뀌면 MarkRenderStateDirtyIfPresent를 부른다.
    virtual SceneMaterialRef RenderMaterial(uint32 slot) const noexcept;

    // --- 편집 Wireframe 색(Renderer 42.5c절 RN6c) ---

    // mobility별 색이다(UE MeshComponent.cpp:746–767).
    static constexpr Color StaticWireframeColor = Color(0, 255, 255, 255);
    static constexpr Color StationaryWireframeColor = Color(128, 128, 255, 255);
    static constexpr Color SimulatingWireframeColor = Color(0, 255, 128, 255);
    static constexpr Color MovableWireframeColor = Color(255, 0, 255, 255);

    // 렌더 등록이 싣는 Wireframe 색이다(UE GetWireframeColorForSceneProxy): Static, Stationary,
    // 물리 시뮬레이션 중인 Movable, 그 밖의 Movable 순으로 위 색이다. StaticMeshComponent는 재정의
    // 색을 먼저 본다(UE UStaticMeshComponent::GetWireframeColor). 색이 바뀌는 setter(mobility·
    // 재정의)는 render state를 다시 만든다.
    Color WireframeColorForSceneProxy() const noexcept override;

    // 머티리얼이 양면이 아니어도 뒷면을 그리는가다(UE bDisableBackfaceCulling). 뒷면의 법선은
    // 앞면과 같다. 답이 바뀌면 render state를 다시 만든다.
    virtual bool DrawsBackFaces() const noexcept {
        return false;
    }

    // RenderSceneSubsystem의 프리미티브 자리다(RenderPrimitiveId::slot). 렌더 장면에 없으면
    // null이다.
    SlotHandle RenderPrimitiveSlot() const noexcept {
        return SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_};
    }

    SceneRowRef SceneRow() const noexcept override {
        // 만들기를 마쳤는데 자리가 없으면 그릴 메시가 없는 것이다.
        const bool isComing = IsSystemStateDirty(SystemStateKind::Render);
        return HasRenderPrimitive() || isComing
                   ? SceneRowRef{SceneRowKind::Primitive, RenderPrimitiveSlot()}
                   : SceneRowRef{};
    }

    // --- 거리장 그림자(Renderer 37.5i절 RD4b) ---

    // 렌더 등록이 싣는 값이다: 이 거리(cm) 안의 자기 표면은 거리장 그림자를 드리우지 않는다.
    // StaticMeshComponent가 자기 property와 메시 값으로 재정의한다.
    virtual float EffectiveDistanceFieldSelfShadowBias() const noexcept {
        return 0.0f;
    }

    // --- World Position Offset(Renderer 53.5절 FU5) ---

    // 렌더 등록이 싣는 값이다. StaticMeshComponent·SkinnedMeshComponent가 자기 property로
    // 재정의한다. 머티리얼의 WPO를 계산하는가다.
    virtual bool EvaluatesWorldPositionOffset() const noexcept {
        return true;
    }

    // 카메라에서 이 거리(cm) 이상이면 WPO를 끈다(0 = 끄지 않음).
    virtual int32 WorldPositionOffsetDisableDistance() const noexcept {
        return 0;
    }

    // 서 있어도 WPO velocity를 쓰는가다.
    virtual bool WorldPositionOffsetWritesVelocity() const noexcept {
        return true;
    }

    // --- override 머티리얼 로드(물리 몫 — PhysicsModule 7.1.32절 PH7b1b) ---

    // override 슬롯 index 머티리얼의 물리 재질 값이다(받은 값이 있을 때만 — override가 없거나 아직
    // 받지 않았거나 로드에 실패했으면 nullptr이고 메시 슬롯 머티리얼을 쓴다, UE GetMaterial).
    const BodyMaterial* OverrideSlotBodyMaterial(usize index) const noexcept;

    // override 슬롯 index 머티리얼의 물리 재질 마스크다(PhysicsModule 14.8절). 머티리얼을 받지
    // 않았거나 마스크가 없으면 null이다.
    SharedPtr<const TriangleMaterialMask> OverrideSlotMaterialMask(usize index) const noexcept;

    // 준비 통지가 override 슬롯 index의 물리 재질 값을 넣는다(성공이면 material — 머티리얼에 물리
    // 재질이 없으면 기본 재질 값, 로드·해석 실패면 nullptr). mask는 그 머티리얼의 물리 재질
    // 마스크다(없으면 null). 오류: index가 범위 밖이거나 requested가 지금 override(경로 없는 대표
    // 에셋)와 다름(InvalidArgument — 늦은 옛 요청, 값 유지), 범위 밖 값(InvalidArgument).
    Result<void> ApplyOverrideMaterialPhysics(usize index, AssetId requested,
                                              const BodyMaterial* material,
                                              SharedPtr<const TriangleMaterialMask> mask =
                                                  SharedPtr<const TriangleMaterialMask>()) noexcept;

    // 머티리얼의 물리 재질 마스크를 쓰는 컴포넌트인지다. 거짓이면 override 머티리얼의 마스크를 읽지
    // 않는다. 기본은 거짓이다(정적 메시 계열만 쓴다).
    virtual bool UsesMaterialMasks() const noexcept {
        return false;
    }

    // override 머티리얼 요청이 통지를 기다리는지다(World 밖·등록 전이면 거짓).
    bool IsMaterialLoadPending() const noexcept;

    // override 머티리얼 요청이 대기 중이면 거짓이다(소유 Actor 시작을 미룬다).
    bool IsReadyToStart() const noexcept override;

    // --- overlay ---

    const SoftObjectRef<MaterialBase>& OverlayMaterial() const noexcept {
        return overlayMaterial_;
    }

    // 오류: 잘못된 soft 참조 값, 할당 실패.
    Result<void> SetOverlayMaterial(const SoftObjectRef<MaterialBase>& material) noexcept;

    usize NumSlotOverlayMaterials() const noexcept {
        return materialSlotsOverlayMaterial_.Size();
    }

    // 슬롯 slot의 overlay override다(범위 밖이면 nullptr — 전체 overlay를 쓴다).
    const SoftObjectRef<MaterialBase>* SlotOverlayMaterial(int32 slot) const noexcept;

    // 슬롯 overlay를 정한다(UE SetOverlayMaterial(…, true, slot)). 이미 있는 slot은 그대로 쓰고,
    // 짧으면 slot < SlotOverlayLimit()일 때만 slot + 1로 늘린다(UE MeshComponent.cpp:369 — 늘릴
    // 때만 GetNumMaterials를 본다, 30.2절). 오류: slot < 0, 늘려야 하는데 상한 밖, 잘못된 soft 참조
    // 값, 할당 실패.
    Result<void> SetSlotOverlayMaterial(int32 slot,
                                        const SoftObjectRef<MaterialBase>& material) noexcept;

    float OverlayMaterialMaxDrawDistance() const noexcept {
        return overlayMaterialMaxDrawDistance_;
    }

    // 0이면 primitive 최대 거리로 culling한다(cm). 오류: 음수·비유한.
    Result<void> SetOverlayMaterialMaxDrawDistance(float distance) noexcept;

protected:
    // 메시 슬롯 slot의 머티리얼 에셋이다(로드 사본 — 없으면 null).
    virtual AssetId MeshSlotMaterial(uint32 slot) const noexcept {
        static_cast<void>(slot);
        return {};
    }

    // override 수를 검사하고(넘으면 거부) override 머티리얼을 요청한다. 파생이 재정의하면 이것을
    // 먼저 부른다.
    Result<void> OnRegister() noexcept override;

    // override 머티리얼 요청과 런타임 머티리얼을 놓는다. 파생이 재정의하면 이것을 부른다.
    void OnUnregister() noexcept override;

    // 등록 때 낸 override 머티리얼 요청이 대기 중이면 물리 body를 만들지 않는다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;

    // Render 상태의 공통 몫이다(Renderer 23.7절 RS0b4b, 38.5d절 RS12d2 — 정적·skinned 메시
    // 컴포넌트가 CreateSystemState·DestroySystemState(Render)에서 부른다, UE
    // CreateRenderState_Concurrent·SendRenderTransform_Concurrent). hasMesh면 보이거나 숨은 그림자
    // caster일 때 월드 렌더 장면에 프리미티브로 넣는다(UE ShouldComponentAddToScene — 가시성이
    // 바뀌면 Render 상태를 다시 만든다). 오류: 장면 할당 실패.
    Result<void> CreateRenderPrimitive(bool hasMesh) noexcept;
    // 월드에 렌더러와 이어진 장면이 있고 컴포넌트가 거기 들어가야 하는지다(보이거나 숨은 그림자
    // caster이거나 숨어도 간접 조명에 기여한다). 메시를 만들기 전에 필요한지 볼 때 쓴다.
    bool WantsRenderPrimitive() const noexcept;
    void DestroyRenderPrimitive() noexcept;
    // 프리미티브가 있으면 변환 마커를 세운다.
    void MarkRenderPrimitiveTransformDirty() noexcept;
    // 프리미티브가 있으면 곡선을 다시 보내게 한다(RenderSceneSubsystem::MarkSplineMeshDirty).
    void MarkRenderPrimitiveSplineMeshDirty() noexcept;
    // 프리미티브가 있으면 값만 다시 보낸다(RenderSceneSubsystem::MarkCustomPrimitiveDataDirty).
    void OnCustomPrimitiveDataChanged() noexcept override;
    // 프리미티브의 변환을 다음 packet에 보낸다. 재정의하면 이것을 먼저 부른다.
    void OnTransformUpdated() noexcept override;
    // 프리미티브가 있으면 그릴 LOD를 다시 보게 한다(RenderSceneSubsystem::MarkLodDirty). LOD를
    // 정하는 필드의 Apply다. 재정의하면 이것을 먼저 부른다.
    virtual void MarkRenderPrimitiveLodDirty() noexcept;

    // 등록 때 낸 override 머티리얼 요청을 기다리는 중인지다(받으면 물리 상태를 만든다). 물리 판정을
    // 따로 하는 파생(SkeletalMeshComponent 래그돌 — PhysicsModule 9.9.12절)이 쓴다.
    bool AreMaterialsSettling() const noexcept {
        return materialsSettling_;
    }

    // 슬롯 overlay 배열을 늘릴 수 있는 슬롯 수 상한(배타)이다(기반은 NumMaterials — UE와 같다).
    virtual usize SlotOverlayLimit() const noexcept {
        return NumMaterials();
    }

    // 물리 효과에 앞서 편집된 override 머티리얼을 다시
    // 요청한다(Docs/Design/EngineRuntime 24.3.10절).
    void ApplyEditEffects(uint16 effects) noexcept override;
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 슬롯 index의 런타임 머티리얼을 놓는다(있었으면 참).
    bool ReleaseRuntimeMaterialSlot(usize index) noexcept;
    // 등록된 동안 머티리얼을 둘 수 있는 슬롯인가다(아니면 오류 로그와 CapacityExceeded).
    Result<void> CheckLoadableMaterialSlot(usize slot) const noexcept;
    // kind 종류의 parameter가 읽는 custom primitive data의 첫 번호다.
    Result<uint32> FindCustomPrimitiveDataIndex(Name parameter,
                                                RuntimeMaterialValueKind kind) const noexcept;
    // parameter가 있는 슬롯마다 런타임 머티리얼을 갖추고 set(접점, 번호)을 부른다.
    template <class Set>
    Result<void> SetOnMaterials(Name parameter, RuntimeMaterialValueKind kind,
                                const Set& set) noexcept;

    // slots[index]를 material로 정한다(짧으면 null로 늘린다).
    Result<void> AssignSlot(Array<SoftObjectRef<MaterialBase>>& slots, usize index,
                            const SoftObjectRef<MaterialBase>& material) noexcept;

    // override 슬롯 index를 요청·놓는다(null override면 요청하지 않는다, 실패는 Warning).
    void RequestMaterialSlot(usize index) noexcept;
    void ReleaseMaterialSlot(usize index) noexcept;
    // override 슬롯 index의 요청을 지금 참조에 맞춘다(옛 요청을 놓고 새로 요청한다). 받은 값은 새
    // 값이 올 때까지 둔다.
    void RestartMaterialSlot(usize index) noexcept;
    // 요청한 머티리얼과 참조가 다른 슬롯만 다시 요청한다(등록된 동안만 — 편집 뒤).
    void SyncMaterialSlots() noexcept;
    // overrideMaterials의 Apply다(Render를 표시하고 물리 효과를 미룬다).
    void OnOverrideMaterialsAssigned() noexcept;
    // 상태 배열을 count 이상으로 늘린다. 오류: 할당 실패.
    Result<void> SizeMaterialSlots(usize count) noexcept;
    // 상태가 바뀐 뒤 부른다: 등록 때 요청을 기다리는 중이면 끝났는지 보고, 아니면 접촉 값을 보낸다.
    void OnMaterialSlotChanged() noexcept;
    // 등록 때 요청이 모두 끝났으면 기다림을 풀고 body를 만든다.
    void FinishMaterialSettling() noexcept;
    // 아직 받지 못한 override 슬롯이 있는지다.
    bool HasPendingMaterialSlot() const noexcept;
    static void OnMaterialReady(const ComponentAssetReady& ready) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnOverrideMaterialsAssigned",
                   Name = "overrideMaterials", Edit, Advanced, Category = "Rendering",
                   Help = "Materials used instead of the mesh materials, by slot.")
    Array<SoftObjectRef<MaterialBase>> overrideMaterials_;
    ROCKS_SETTER(AssignOverrideMaterials, overrideMaterials_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "overlayMaterial", Edit, Advanced, Category = "Rendering",
                   Help = "Material drawn over the whole mesh.")
    SoftObjectRef<MaterialBase> overlayMaterial_;
    ROCKS_SETTER(AssignOverlayMaterial, overlayMaterial_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
        Name = "overlayMaterialMaxDrawDistance", Edit, Advanced, Category = "Rendering", Min = 0,
        Units = "Centimeters",
        Help = "Distance beyond which the overlay material is not drawn. Zero means no limit.")
    float overlayMaterialMaxDrawDistance_ = 0.0f;
    ROCKS_SETTER(AssignOverlayMaterialMaxDrawDistance, overlayMaterialMaxDrawDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "materialSlotsOverlayMaterial", Edit, Advanced, Category = "Rendering",
                   Help = "Overlay materials by slot.")
    Array<SoftObjectRef<MaterialBase>> materialSlotsOverlayMaterial_;
    ROCKS_SETTER(AssignMaterialSlotsOverlayMaterial, materialSlotsOverlayMaterial_)
    // override 슬롯마다의 물리 재질 값과 상태다(실행 상태 — 상태 값은 MeshComponent.cpp
    // MaterialSlotState).
    ROCKS_NATIVE() Array<BodyMaterial> overrideSlotMaterials_;
    ROCKS_NATIVE() Array<SharedPtr<const TriangleMaterialMask>> overrideSlotMasks_;
    ROCKS_NATIVE() Array<uint8> overrideSlotStates_;
    // 슬롯마다의 런타임 머티리얼이다(실행 상태 — null 번호면 없음, 사용자를 잡았다).
    ROCKS_NATIVE() Array<RuntimeMaterialId> runtimeMaterials_;
    // 슬롯마다 지금 요청해 둔 머티리얼이다(없으면 null).
    ROCKS_NATIVE() Array<AssetId> overrideSlotRequests_;
    // 등록 때 낸 요청을 기다리는 중이다(body를 만들지 않는다).
    ROCKS_NATIVE() bool materialsSettling_ = false;
    // 편집으로 다시 요청한 재질이 모두 오면 body를 다시 만든다(질량에 새 밀도가 들어간다).
    ROCKS_NATIVE() bool rebuildOnMaterials_ = false;
    // 렌더 장면 프리미티브 id(slot index·generation — 0이면 없음)다.
    ROCKS_NATIVE() uint32 renderPrimitiveIndex_ = 0;
    ROCKS_NATIVE() uint32 renderPrimitiveGeneration_ = 0;
};

} // namespace rocks
