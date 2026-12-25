#pragma once

#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Material/Material.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <WorldIntegration/Materials/DynamicMaterialValues.h>

namespace rocks {

struct ComponentAssetReady;

// 메시 슬롯 하나의 실행 중 머티리얼 값이다(MeshComponent::CreateDynamicMaterialInstance).
struct MeshDynamicMaterial {
    explicit MeshDynamicMaterial(Allocator& allocator) noexcept : values(allocator) {
    }

    uint32 slot = 0;
    DynamicMaterialValues values;
};

// 머티리얼을 가진 메시 컴포넌트의 기반이다(UE UMeshComponent — Docs/Design/EngineRuntime 30.2절).
// 데이터만 있다: 머티리얼 해석(override → 메시 슬롯 머티리얼, overlay 우선순위)은 메시 슬롯 정보를
// 아는 렌더 proxy(RS1) 몫이다. 머티리얼 참조는 SoftObjectRef다(World 객체 → 에셋 — 30.1절).
//
// override 머티리얼 로드(PhysicsModule 7.1.32절 PH7b1b, 엔진 런타임 33장 slot 표): 등록된 동안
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
          overrideSlotStates_(allocator), dynamicMaterials_(allocator) {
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
    // 실패(값 유지). 같은 값이면 아무것도 하지 않는다.
    Result<void> SetMaterial(int32 index, const SoftObjectRef<MaterialBase>& material) noexcept;

    // 메시 슬롯 수다(UE GetNumMaterials — 기반은 0, StaticMeshComponent는 로드 정보의 슬롯 수).
    // override 수는 NumOverrideMaterials다.
    virtual usize NumMaterials() const noexcept {
        return 0;
    }

    // --- 동적 머티리얼 인스턴스(Docs/Design/MaterialSystem 9.6절) ---
    //
    // 실행 중 이 컴포넌트에서만 머티리얼 파라미터를 바꾼다(UE CreateDynamicMaterialInstance ·
    // SetScalarParameterValue). 슬롯의 머티리얼(override 또는 메시 머티리얼)을 부모로 삼고, 같은
    // 머티리얼을 쓰는 다른 컴포넌트에는 영향이 없다. 값은 저장하지 않는다. 머티리얼이 로드되기 전에
    // 불러도 되고(준비되면 적용한다), SetMaterial로 부모를 바꿔도 값은 남는다.
    //
    // 사용 예:
    //   (void)mesh.CreateDynamicMaterialInstance(0);
    //   (void)mesh.SetMaterialScalar(0, engine.Names().TryIntern("Speed").Value(), 220.0f);

    // 슬롯 index의 인스턴스를 만든다. 이미 있으면 그대로 둔다. 오류: 범위 밖 번호 InvalidArgument,
    // 할당 실패.
    Result<void> CreateDynamicMaterialInstance(int32 index) noexcept;
    // 인스턴스의 전역 파라미터 name을 바꾼다(다음 프레임에 그려진다). 부모에 없는 이름은 렌더러에
    // 처음 보낼 때 Warning을 한 번 남기고 무시한다. 오류: 인스턴스가 없으면 NotFound, None 이름
    // InvalidArgument, 할당 실패.
    Result<void> SetMaterialScalar(int32 index, Name name, float value) noexcept;
    Result<void> SetMaterialVector(int32 index, Name name, const LinearColor& value) noexcept;
    // 슬롯 index의 값이다(인스턴스가 없으면 nullptr — 렌더 장면이 읽는다).
    const DynamicMaterialValues* DynamicMaterial(uint32 index) const noexcept;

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
    virtual Color WireframeColorForSceneProxy() const noexcept;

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

    // 준비 통지가 override 슬롯 index의 물리 재질 값을 넣는다(성공이면 material — 머티리얼에 물리
    // 재질이 없으면 기본 재질 값, 로드·해석 실패면 nullptr). 오류: index가 범위 밖이거나
    // requested가 지금 override(경로 없는 대표 에셋)와 다름(InvalidArgument — 늦은 옛 요청, 값
    // 유지), 범위 밖 값(InvalidArgument).
    Result<void> ApplyOverrideMaterialPhysics(usize index, AssetId requested,
                                              const BodyMaterial* material) noexcept;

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
    // override 수를 검사하고(넘으면 거부) override 머티리얼을 요청한다. 파생이 재정의하면 이것을
    // 먼저 부른다.
    Result<void> OnRegister() noexcept override;

    // override 머티리얼 요청을 놓는다. 파생이 재정의하면 이것을 부른다.
    void OnUnregister() noexcept override;

    // 등록 때 낸 override 머티리얼 요청이 대기 중이면 물리 body를 만들지 않는다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;

    // Render 상태의 공통 몫이다(Renderer 23.7절 RS0b4b, 38.5d절 RS12d2 — 정적·skinned 메시
    // 컴포넌트가 CreateSystemState·DestroySystemState(Render)·OnTransformUpdated에서 부른다, UE
    // CreateRenderState_Concurrent·SendRenderTransform_Concurrent). hasMesh면 보이거나 숨은 그림자
    // caster일 때 월드 렌더 장면에 프리미티브로 넣는다(UE ShouldComponentAddToScene — 가시성이
    // 바뀌면 Render 상태를 다시 만든다). 오류: 장면 할당 실패.
    Result<void> CreateRenderPrimitive(bool hasMesh) noexcept;
    void DestroyRenderPrimitive() noexcept;
    // 프리미티브가 있으면 변환 표지를 세운다.
    void MarkRenderPrimitiveTransformDirty() noexcept;
    // 프리미티브가 있으면 그릴 LOD를 다시 보게 한다(RenderSceneSubsystem::MarkLodDirty).
    void MarkRenderPrimitiveLodDirty() noexcept;

    // 등록 때 낸 override 머티리얼 요청을 기다리는 중인지다(받으면 물리 상태를 만든다). 물리 판정을
    // 따로 하는 파생(SkeletalMeshComponent 래그돌 — PhysicsModule 9.9.12절)이 쓴다.
    bool AreMaterialsSettling() const noexcept {
        return materialsSettling_;
    }

    // 슬롯 overlay 배열을 늘릴 수 있는 슬롯 수 상한(배타)이다(기반은 NumMaterials — UE와 같다).
    virtual usize SlotOverlayLimit() const noexcept {
        return NumMaterials();
    }

private:
    // slots[index]를 material로 정한다(짧으면 null로 늘린다).
    Result<void> AssignSlot(Array<SoftObjectRef<MaterialBase>>& slots, usize index,
                            const SoftObjectRef<MaterialBase>& material) noexcept;

    // override 슬롯 index를 요청·놓는다(null override면 요청하지 않는다, 실패는 Warning).
    void RequestMaterialSlot(usize index) noexcept;
    void ReleaseMaterialSlot(usize index) noexcept;
    // 상태 배열을 count 이상으로 늘린다. 오류: 할당 실패.
    Result<void> SizeMaterialSlots(usize count) noexcept;
    // 상태가 바뀐 뒤 부른다: 등록 때 요청을 기다리는 중이면 끝났는지 보고, 아니면 접촉 값을 보낸다.
    void OnMaterialSlotChanged() noexcept;
    // 등록 때 요청이 모두 끝났으면 기다림을 풀고 body를 만든다.
    void FinishMaterialSettling() noexcept;
    static void OnMaterialReady(const ComponentAssetReady& ready) noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "overrideMaterials", Edit, Advanced, Category = "Rendering",
                   Help = "Materials used instead of the mesh materials, by slot.")
    Array<SoftObjectRef<MaterialBase>> overrideMaterials_;
    ROCKS_PROPERTY(ReadOnly, Name = "overlayMaterial", Edit, Advanced, Category = "Rendering",
                   Help = "Material drawn over the whole mesh.")
    SoftObjectRef<MaterialBase> overlayMaterial_;
    ROCKS_PROPERTY(
        ReadOnly, Name = "overlayMaterialMaxDrawDistance", Edit, Advanced, Category = "Rendering",
        Min = 0, Units = "Centimeters",
        Help = "Distance beyond which the overlay material is not drawn. Zero means no limit.")
    float overlayMaterialMaxDrawDistance_ = 0.0f;
    ROCKS_PROPERTY(ReadOnly, Name = "materialSlotsOverlayMaterial", Edit, Advanced,
                   Category = "Rendering", Help = "Overlay materials by slot.")
    Array<SoftObjectRef<MaterialBase>> materialSlotsOverlayMaterial_;
    // override 슬롯마다의 물리 재질 값과 상태다(실행 상태 — 상태 값은 MeshComponent.cpp
    // MaterialSlotState).
    ROCKS_NATIVE() Array<BodyMaterial> overrideSlotMaterials_;
    ROCKS_NATIVE() Array<uint8> overrideSlotStates_;
    // 동적 머티리얼 인스턴스 값이다(슬롯마다 하나 — 만든 순서).
    ROCKS_NATIVE() Array<MeshDynamicMaterial> dynamicMaterials_;
    // 등록 때 낸 요청을 기다리는 중이다(body를 만들지 않는다).
    ROCKS_NATIVE() bool materialsSettling_ = false;
    // 렌더 장면 프리미티브 id(slot index·generation — 0이면 없음)다.
    ROCKS_NATIVE() uint32 renderPrimitiveIndex_ = 0;
    ROCKS_NATIVE() uint32 renderPrimitiveGeneration_ = 0;
};

} // namespace rocks
