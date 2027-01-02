#pragma once

#include <Base/Compiler.h>
#include <Collision/BodySettings.h>
#include <Collision/CollisionProfileTable.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/Event.h>
#include <Object/SoftObjectRef.h>
#include <World/Lights/LightingChannels.h>
#include <World/MovementOverlap.h>
#include <World/Navigation/NavElementChange.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/BodyGeometry.h>
#include <Collision/BodyMaterial.h>
#include <World/Physics/BodyMotion.h>
#include <World/Physics/BodySettingsChange.h>
#include <World/Physics/ComponentPhysicsStateChange.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MoveOptions.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <World/Physics/PhysicsContactHit.h>
#include <World/Physics/QueryParams.h>
#include <World/Pointer/PointerHit.h>
#include <World/SceneComponent.h>
#include <World/Physics/TriangleMaterialMask.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/Primitives/LightBakePrimitiveSettings.h>
#include <World/Primitives/HlodBatching.h>
#include <World/Primitives/LightmapType.h>
#include <World/Primitives/NavigationGeometryExport.h>
#include <World/Primitives/SceneRowRef.h>
#include <World/Primitives/ShadowCacheBehavior.h>

namespace rocks {

struct BodyKinematics;

// 질의 형상이다(Collision/CollisionShape.h — 헤더를 가볍게 두려고 구현 파일만 include한다).
struct CollisionShape;

class Actor;
class RenderVisualizerLines;

// 그리거나 충돌하는 Component의 기반이다(UE UPrimitiveComponent —
// Docs/Design/EngineRuntime 24.3절). 데이터만 있다: 렌더 proxy(RS1)·충돌(CR16) 연결 전에는 아무것도
// 그리거나 충돌하지 않는다.
//
// 규약(24.3.5절):
// - setter는 UE처럼 Mobility를 보지 않는다. 값 검증 실패는 InvalidArgument이고 값을 바꾸지 않는다.
// - 값이 바뀌면 Render 시스템 상태가 있을 때 다시 보내기를 표시한다.
// - 충돌 profile은 이름과 body 값(bodySettings)이 데이터다(24.3.4절, CollisionData 9절 CD2). 빈
//   이름이면 클래스 기본(DefaultCollisionProfileName)이다. 실효 충돌 값은 World의 profile 표로
//   해석한다(TryResolveCollision). profile 이름을 정하는 모든 경로(이름 setter·등록)는 해석한
//   profile 값을 bodySettings의 사용자 지정 칸에 옮겨 둔다 — profile이 표에서 사라지면 UE처럼
//   마지막 해석 값으로 돌아간다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API PrimitiveComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // custom depth stencil 값 상한(UE SetCustomDepthStencilValue clamp 255)이다.
    static constexpr int32 MaxCustomDepthStencilValue = 255;
    // custom primitive data의 float 수 상한(UE NumCustomPrimitiveDataFloats)이다.
    static constexpr usize MaxCustomPrimitiveDataFloats = 36;
    // 물체 하나가 그려 넣을 수 있는 런타임 가상 텍스처의 수다.
    static constexpr usize MaxVirtualTextures = 8;
    // 가상 텍스처 level 값의 범위다(UE와 같다).
    static constexpr int32 MinVirtualTextureLodBias = -7;
    static constexpr int32 MaxVirtualTextureLodBias = 8;
    static constexpr int32 MaxVirtualTextureCullMips = 7;
    static constexpr int32 MaxVirtualTextureMinCoverage = 7;
    // 클래스 기본 충돌 profile(UE PrimitiveComponent.cpp:361)이다.
    static constexpr const char* PrimitiveCollisionProfileName = "BlockAll";

    explicit PrimitiveComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator), componentHit(allocator), componentOverlapBegan(allocator),
          componentOverlapEnded(allocator), componentContactBegan(allocator),
          componentContactEnded(allocator), componentWake(allocator), componentSleep(allocator),
          componentPhysicsStateChanged(allocator), componentPointerPressed(allocator),
          componentPointerReleased(allocator), componentPointerEntered(allocator),
          componentPointerLeft(allocator), customPrimitiveData_(allocator),
          customPrimitiveDataOverride_(allocator), virtualTextures_(allocator),
          collisionProfileName_(allocator), bodySettings_(allocator), moveIgnoreActors_(allocator),
          moveIgnoreComponents_(allocator), overlappingComponents_(allocator),
          scopedOverlaps_(allocator), scopedHits_(allocator), moveHits_(allocator),
          moveOverlaps_(allocator) {
    }

    // --- 렌더 장면 행 값 ---

    // 렌더 등록이 싣는 Actor 자리다(머티리얼의 Actor Position 노드). 다른 Actor의 표면을 대신
    // 그리는 컴포넌트가 그 Actor의 자리로 재정의한다.
    virtual Vec3d ActorLocationForSceneProxy() const noexcept {
        return WorldLocation();
    }

    // 렌더 등록이 싣는 편집 Wireframe 색이다(Renderer 42.5c절 RN6c — UE 프록시 WireframeColor).
    // 기본은 UE 프록시 기본값인 흰색이고, 메시(mobility별 색)와 효과(붉은색)가 재정의한다. 값이
    // 바뀌면 render state를 다시 만든다.
    virtual Color WireframeColorForSceneProxy() const noexcept {
        return Color(255, 255, 255, 255);
    }

    // --- 거리 ---

    float MinDrawDistance() const noexcept {
        return minDrawDistance_;
    }

    // 오류: 음수·비유한. 아래 거리도 같다.
    Result<void> SetMinDrawDistance(float distance) noexcept;

    // 설계 최대 그리기 거리(cm, 0 = 제한 없음 — UE LDMaxDrawDistance)다.
    float DesiredMaxDrawDistance() const noexcept {
        return desiredMaxDrawDistance_;
    }

    // UE SetCullDistance다.
    Result<void> SetDesiredMaxDrawDistance(float distance) noexcept;

    // 실효 최대 거리다: neverDistanceCull이면 0, 아니면 desiredMaxDrawDistance(UE
    // CachedMaxDrawDistance에서 cull 거리 볼륨·HLOD 부모를 뺀 값 — 24.3.3절).
    float EffectiveMaxDrawDistance() const noexcept {
        return neverDistanceCull_ ? 0.0f : desiredMaxDrawDistance_;
    }

    bool NeverDistanceCull() const noexcept {
        return neverDistanceCull_;
    }

    void SetNeverDistanceCull(bool never) noexcept {
        ChangeField(&PrimitiveComponent::AssignNeverDistanceCull, never);
    }

    bool AllowsCullDistanceVolume() const noexcept {
        return allowCullDistanceVolume_;
    }

    void SetAllowCullDistanceVolume(bool allow) noexcept {
        ChangeField(&PrimitiveComponent::AssignAllowCullDistanceVolume, allow);
    }

    // --- 그림자 ---

    bool CastsShadow() const noexcept {
        return castShadow_;
    }

    void SetCastShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastShadow, cast);
    }

    bool CastsDynamicShadow() const noexcept {
        return castDynamicShadow_;
    }

    void SetCastDynamicShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastDynamicShadow, cast);
    }

    bool CastsStaticShadow() const noexcept {
        return castStaticShadow_;
    }

    void SetCastStaticShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastStaticShadow, cast);
    }

    bool CastsContactShadow() const noexcept {
        return castContactShadow_;
    }

    void SetCastContactShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastContactShadow, cast);
    }

    bool CastsFarShadow() const noexcept {
        return castFarShadow_;
    }

    void SetCastFarShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastFarShadow, cast);
    }

    bool CastsInsetShadow() const noexcept {
        return castInsetShadow_;
    }

    void SetCastInsetShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastInsetShadow, cast);
    }

    bool CastsHiddenShadow() const noexcept {
        return castHiddenShadow_;
    }

    void SetCastHiddenShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastHiddenShadow, cast);
    }

    // cinematic 전용 광원에만 그림자를 드리운다(UE bCastCinematicShadow — 편집기는 Movable일 때만
    // 고치게 한다).
    bool CastsCinematicShadow() const noexcept {
        return castCinematicShadow_;
    }

    void SetCastCinematicShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastCinematicShadow, cast);
    }

    bool CastsShadowAsTwoSided() const noexcept {
        return castShadowAsTwoSided_;
    }

    void SetCastShadowAsTwoSided(bool twoSided) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastShadowAsTwoSided, twoSided);
    }

    // 무엇이 달라졌을 때 가상 그림자를 다시 그리는가다. 그림자 atlas는 보지 않는다.
    rocks::ShadowCacheBehavior ShadowCacheBehavior() const noexcept {
        return shadowCacheBehavior_;
    }

    void SetShadowCacheBehavior(rocks::ShadowCacheBehavior behavior) noexcept {
        ChangeField(&PrimitiveComponent::AssignShadowCacheBehavior, behavior);
    }

    bool IsSelfShadowOnly() const noexcept {
        return selfShadowOnly_;
    }

    void SetSelfShadowOnly(bool selfOnly) noexcept {
        ChangeField(&PrimitiveComponent::AssignSelfShadowOnly, selfOnly);
    }

    bool CastsVolumetricTranslucentShadow() const noexcept {
        return castVolumetricTranslucentShadow_;
    }

    void SetCastVolumetricTranslucentShadow(bool cast) noexcept {
        ChangeField(&PrimitiveComponent::AssignCastVolumetricTranslucentShadow, cast);
    }

    bool ReceivesMobileCsmShadows() const noexcept {
        return receiveMobileCsmShadows_;
    }

    void SetReceiveMobileCsmShadows(bool receive) noexcept {
        ChangeField(&PrimitiveComponent::AssignReceiveMobileCsmShadows, receive);
    }

    bool UsesSingleSampleShadowFromStationaryLights() const noexcept {
        return singleSampleShadowFromStationaryLights_;
    }

    void SetSingleSampleShadowFromStationaryLights(bool single) noexcept {
        ChangeField(&PrimitiveComponent::AssignSingleSampleShadowFromStationaryLights, single);
    }

    // --- 조명·렌더 pass ---

    bool AffectsDynamicIndirectLighting() const noexcept {
        return affectDynamicIndirectLighting_;
    }

    void SetAffectDynamicIndirectLighting(bool affects) noexcept {
        ChangeField(&PrimitiveComponent::AssignAffectDynamicIndirectLighting, affects);
    }

    // 숨어도 동적 간접 조명에 기여하는지다. affectDynamicIndirectLighting이 켜졌을 때만 쓴다.
    bool AffectsIndirectLightingWhileHidden() const noexcept {
        return affectIndirectLightingWhileHidden_;
    }

    void SetAffectIndirectLightingWhileHidden(bool affects) noexcept {
        ChangeField(&PrimitiveComponent::AssignAffectIndirectLightingWhileHidden, affects);
    }

    // 발광 표면이 광원 구실을 하는지다(UE bEmissiveLightSource). 간접 조명 장면이 작거나 멀어도 이
    // 컴포넌트를 버리지 않는다.
    bool IsEmissiveLightSource() const noexcept {
        return emissiveLightSource_;
    }

    void SetEmissiveLightSource(bool isLightSource) noexcept {
        ChangeField(&PrimitiveComponent::AssignEmissiveLightSource, isLightSource);
    }

    bool AffectsDistanceFieldLighting() const noexcept {
        return affectDistanceFieldLighting_;
    }

    void SetAffectDistanceFieldLighting(bool affects) noexcept {
        ChangeField(&PrimitiveComponent::AssignAffectDistanceFieldLighting, affects);
    }

    bool ReceivesDecals() const noexcept {
        return receivesDecals_;
    }

    void SetReceivesDecals(bool receives) noexcept {
        ChangeField(&PrimitiveComponent::AssignReceivesDecals, receives);
    }

    bool RendersInMainPass() const noexcept {
        return renderInMainPass_;
    }

    void SetRenderInMainPass(bool render) noexcept {
        ChangeField(&PrimitiveComponent::AssignRenderInMainPass, render);
    }

    bool RendersInDepthPass() const noexcept {
        return renderInDepthPass_;
    }

    void SetRenderInDepthPass(bool render) noexcept {
        ChangeField(&PrimitiveComponent::AssignRenderInDepthPass, render);
    }

    // 렌더 대기인지다(Docs/Design/Hlod 6.3절). 보이는 컴포넌트를 장면에 넣어 메시, 머티리얼,
    // 셰이더, 텍스처를 보통 물체처럼 준비하되 어느 pass에도 그리지 않는다. 그림자, 광선, 간접광에도
    // 없다.
    bool IsRenderStandby() const noexcept {
        return renderStandby_;
    }

    // 처음 값은 거짓이고 저장하지 않는다. 숨김이 앞선다: 숨은 것은 대기여도 장면에 없다. 끄면 다음
    // 프레임부터 그린다. 메시와 입자에 듣고, 지형에는 듣지 않는다.
    //
    // 사용 예(보이기 전에 미리 준비한다):
    //   mesh.SetRenderStandby(true);
    //   mesh.SetVisibility(true);
    //   if (scene->ComponentReadiness(mesh).IsSettled()) { mesh.SetRenderStandby(false); }
    void SetRenderStandby(bool standby) noexcept {
        if (renderStandby_ != standby) {
            renderStandby_ = standby;
            MarkRenderStateDirtyIfPresent();
        }
    }

    // 렌더 장면에 만든 것이다. 기반은 만들지 않는다. RenderSceneSubsystem::ComponentReadiness가
    // 묻는다.
    virtual SceneRowRef SceneRow() const noexcept {
        return {};
    }

    bool IsVisibleInReflectionCaptures() const noexcept {
        return visibleInReflectionCaptures_;
    }

    void SetVisibleInReflectionCaptures(bool visible) noexcept {
        ChangeField(&PrimitiveComponent::AssignVisibleInReflectionCaptures, visible);
    }

    bool IsVisibleInRealTimeSkyCaptures() const noexcept {
        return visibleInRealTimeSkyCaptures_;
    }

    void SetVisibleInRealTimeSkyCaptures(bool visible) noexcept {
        ChangeField(&PrimitiveComponent::AssignVisibleInRealTimeSkyCaptures, visible);
    }

    // 광선 추적 장면에 있는지다(UE bVisibleInRayTracing). 끄면 광선 추적 반사와 그림자, 간접광,
    // 경로 추적에 보이지 않는다.
    bool IsVisibleInRayTracing() const noexcept {
        return visibleInRayTracing_;
    }

    void SetVisibleInRayTracing(bool visible) noexcept {
        ChangeField(&PrimitiveComponent::AssignVisibleInRayTracing, visible);
    }

    bool IsVisibleInSceneCaptureOnly() const noexcept {
        return visibleInSceneCaptureOnly_;
    }

    void SetVisibleInSceneCaptureOnly(bool only) noexcept {
        ChangeField(&PrimitiveComponent::AssignVisibleInSceneCaptureOnly, only);
    }

    bool IsHiddenInSceneCapture() const noexcept {
        return hiddenInSceneCapture_;
    }

    void SetHiddenInSceneCapture(bool hidden) noexcept {
        ChangeField(&PrimitiveComponent::AssignHiddenInSceneCapture, hidden);
    }

    // 소유자 시점에서 숨긴다(UE bOwnerNoSee).
    bool IsOwnerNoSee() const noexcept {
        return ownerNoSee_;
    }

    void SetOwnerNoSee(bool noSee) noexcept {
        ChangeField(&PrimitiveComponent::AssignOwnerNoSee, noSee);
    }

    // 소유자 시점에서만 보인다(UE bOnlyOwnerSee).
    bool IsOnlyOwnerSee() const noexcept {
        return onlyOwnerSee_;
    }

    void SetOnlyOwnerSee(bool onlyOwner) noexcept {
        ChangeField(&PrimitiveComponent::AssignOnlyOwnerSee, onlyOwner);
    }

    bool IsHoldout() const noexcept {
        return holdout_;
    }

    void SetHoldout(bool holdout) noexcept {
        ChangeField(&PrimitiveComponent::AssignHoldout, holdout);
    }

    bool TreatsAsBackgroundForOcclusion() const noexcept {
        return treatAsBackgroundForOcclusion_;
    }

    void SetTreatAsBackgroundForOcclusion(bool background) noexcept {
        ChangeField(&PrimitiveComponent::AssignTreatAsBackgroundForOcclusion, background);
    }

    bool UsesAsOccluder() const noexcept {
        return useAsOccluder_;
    }

    void SetUseAsOccluder(bool occluder) noexcept {
        ChangeField(&PrimitiveComponent::AssignUseAsOccluder, occluder);
    }

    // 에디터 viewport에서 골라지는지다(UE bSelectable, 기본 참). 거짓이면 picking이 이 컴포넌트를
    // 지나쳐 뒤에 있는 것을 고른다.
    bool IsSelectable() const noexcept {
        return selectable_;
    }

    void SetSelectable(bool selectable) noexcept {
        ChangeField(&PrimitiveComponent::AssignSelectable, selectable);
    }

    // --- custom depth·반투명 정렬·채널 ---

    bool RendersCustomDepth() const noexcept {
        return renderCustomDepth_;
    }

    void SetRenderCustomDepth(bool render) noexcept {
        ChangeField(&PrimitiveComponent::AssignRenderCustomDepth, render);
    }

    int32 CustomDepthStencilValue() const noexcept {
        return customDepthStencilValue_;
    }

    // 오류: [0, MaxCustomDepthStencilValue] 밖(UE는 clamp).
    Result<void> SetCustomDepthStencilValue(int32 value) noexcept;

    RendererStencilMask CustomDepthStencilWriteMask() const noexcept {
        return customDepthStencilWriteMask_;
    }

    // 오류: 범위 밖 enum.
    Result<void> SetCustomDepthStencilWriteMask(RendererStencilMask mask) noexcept;

    // --- 런타임 가상 텍스처 (Docs/Design/VirtualTexture 8장) ---

    // 이 물체를 그려 넣을 RuntimeVirtualTexture 에셋이다(UE RuntimeVirtualTextures). 같은 에셋을
    // 쓰는 VirtualTextureVolumeComponent의 범위 안에 있을 때 그 가상 텍스처에 그려진다. 다음
    // setter까지 유효하다.
    Span<const SoftObjectRef<Object>> VirtualTextures() const noexcept {
        return virtualTextures_.View();
    }

    // 목록을 바꾼다. 빈 참조와 되풀이된 참조는 저장되지만 그릴 때는 뺀다. 오류:
    // MaxVirtualTextures를 넘음(InvalidArgument), 잘못된 참조(SoftObjectRef::Validate), 할당 실패.
    // 실패하면 그대로다.
    //
    // 사용 예(길을 지형의 가상 텍스처에 그려 넣고, 그 볼륨이 있으면 화면에는 직접 그리지 않는다):
    //   SoftObjectRef<Object> ground(allocator);
    //   ... ground가 RuntimeVirtualTexture 에셋을 가리키게 한다 ...
    //   if (auto set = road.SetVirtualTextures(Span<const SoftObjectRef<Object>>(&ground, 1));
    //   !set) {
    //       return set;
    //   }
    //   road.SetVirtualTextureMainPass(VirtualTextureMainPass::FromVirtualTexture);
    Result<void> SetVirtualTextures(Span<const SoftObjectRef<Object>> textures) noexcept;

    int32 VirtualTextureLodBias() const noexcept {
        return virtualTextureLodBias_;
    }

    // 가상 텍스처에 그릴 때의 메시 LOD에 더한다. 큰 값이 더 거친 LOD다. 오류:
    // [MinVirtualTextureLodBias, MaxVirtualTextureLodBias] 밖.
    Result<void> SetVirtualTextureLodBias(int32 bias) noexcept;

    int32 VirtualTextureCullMips() const noexcept {
        return virtualTextureCullMips_;
    }

    // 가장 거친 level부터 이 수만큼에는 그리지 않는다. 오류: [0, MaxVirtualTextureCullMips] 밖.
    Result<void> SetVirtualTextureCullMips(int32 mips) noexcept;

    int32 VirtualTextureMinCoverage() const noexcept {
        return virtualTextureMinCoverage_;
    }

    // 페이지에서 2의 이 값 제곱 texel보다 작게 나오면 그리지 않는다. 0이면 1 texel이다. 오류:
    // [0, MaxVirtualTextureMinCoverage] 밖.
    Result<void> SetVirtualTextureMinCoverage(int32 coverage) noexcept;

    // 목록이 비면 뜻이 없다.
    rocks::VirtualTextureMainPass VirtualTextureMainPass() const noexcept {
        return virtualTextureMainPass_;
    }

    // 오류: 범위 밖 enum.
    Result<void> SetVirtualTextureMainPass(rocks::VirtualTextureMainPass pass) noexcept;

    // --- custom primitive data (24.3.11절) ---

    // 머티리얼이 번호로 읽는 값이다(UE CustomPrimitiveData): Scalar·Vector Parameter가 "Use Custom
    // Primitive Data"를 켜면 파라미터 대신 이 값을 읽는다. 같은 머티리얼을 쓰는 컴포넌트마다 색이나
    // 수를 다르게 줄 때 쓴다(머티리얼 인스턴스를 만들지 않는다). 모자란 번호는 0이다. 실행 중에
    // 정한 값이 있으면 그 값, 없으면 저장한 기본값이다. 다음 setter까지 유효하다.
    //
    // 사용 예(머티리얼의 Tint가 번호 0–3을 읽는다):
    //   const float tint[] = {1.0f, 0.2f, 0.1f, 1.0f};
    //   if (auto set = mesh.SetCustomPrimitiveData(0, Span<const float>(tint, 4)); !set) {
    //       return set;
    //   }
    Span<const float> CustomPrimitiveData() const noexcept {
        return (hasCustomPrimitiveDataOverride_ ? customPrimitiveDataOverride_
                                                : customPrimitiveData_)
            .View()
            .Left(MaxCustomPrimitiveDataFloats);
    }

    // 저장하는 기본값이다(UE GetDefaultCustomPrimitiveData).
    Span<const float> DefaultCustomPrimitiveData() const noexcept {
        return customPrimitiveData_.View().Left(MaxCustomPrimitiveDataFloats);
    }

    // index번부터 values를 실행 중 값으로 넣는다(UE SetCustomPrimitiveDataFloatArray — 저장하지
    // 않는다). 처음 부르면 기본값에서 시작한다. 오류: 상한을 넘는 번호와 비유한 값은
    // InvalidArgument이고 값을 바꾸지 않는다. 할당 실패.
    Result<void> SetCustomPrimitiveData(usize index, Span<const float> values) noexcept;

    // 값 하나를 넣는다(UE SetCustomPrimitiveDataFloat).
    Result<void> SetCustomPrimitiveDataFloat(usize index, float value) noexcept {
        return SetCustomPrimitiveData(index, Span<const float>(&value, 1));
    }

    // 저장하는 기본값을 넣는다(UE SetDefaultCustomPrimitiveDataFloatArray). 값이 바뀌면 실행 중
    // 값을 버린다. 오류는 SetCustomPrimitiveData와 같다.
    Result<void> SetDefaultCustomPrimitiveData(usize index, Span<const float> values) noexcept;

    // 실행 중 값을 버리고 기본값으로 돌아간다(UE ResetCustomPrimitiveData).
    void ResetCustomPrimitiveData() noexcept;

    int32 TranslucencySortPriority() const noexcept {
        return translucencySortPriority_;
    }

    void SetTranslucencySortPriority(int32 priority) noexcept {
        ChangeField(&PrimitiveComponent::AssignTranslucencySortPriority, priority);
    }

    float TranslucencySortDistanceOffset() const noexcept {
        return translucencySortDistanceOffset_;
    }

    // 오류: 비유한.
    Result<void> SetTranslucencySortDistanceOffset(float offset) noexcept;

    const rocks::LightingChannels& LightingChannels() const noexcept {
        return lightingChannels_;
    }

    void SetLightingChannels(const rocks::LightingChannels& channels) noexcept {
        ChangeField(&PrimitiveComponent::AssignLightingChannels, channels);
    }

    // 미리 계산한 조명을 받는 방식이다(UE LightmapType — Docs/Design/Ignis 4.2·11.4절). 렌더러
    // 정책 선택과 굽기 추출(14.8.4절)이 읽는다. 예:
    //   mesh.SetLightmapType(LightmapType::ForceVolumetric);
    rocks::LightmapType LightmapType() const noexcept {
        return lightmapType_;
    }

    void SetLightmapType(rocks::LightmapType type) noexcept {
        ChangeField(&PrimitiveComponent::AssignLightmapType, type);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 굽기 설정이다(EditorOnly — UE LightmassSettings, Docs/Design/Ignis 4.2·14.8.1절). 굽기
    // 추출만 읽고 런타임 렌더러는 쓰지 않는다.
    const LightBakePrimitiveSettings& LightBakeSettings() const noexcept {
        return lightBakeSettings_;
    }

    // 굽기 설정을 바꾼다. 예:
    //   LightBakePrimitiveSettings settings = mesh.LightBakeSettings();
    //   settings.diffuseBoost = 2.0f;
    //   (void)mesh.SetLightBakeSettings(settings);
    // 오류: diffuseBoost·emissiveBoost가 음수·비유한이면 InvalidArgument(값을 바꾸지 않는다).
    Result<void> SetLightBakeSettings(const LightBakePrimitiveSettings& settings) noexcept;

    // HLOD의 소스인지다(EditorOnly — UE bEnableAutoLODGeneration, Docs/Design/Hlod 2.3절). 거짓이면
    // 굽기가 이 Component만 뺀다. Actor의 IncludesInHlod도 참이어야 든다.
    bool IncludesInHlod() const noexcept {
        return includeInHlod_;
    }

    void SetIncludeInHlod(bool include) noexcept {
        ChangeField(&PrimitiveComponent::AssignIncludeInHlod, include);
    }

    // 층과 다르게 만드는 방법이다(EditorOnly — UE HLODBatchingPolicy). 모든 단계에서 듣는다.
    rocks::HlodBatching HlodBatching() const noexcept {
        return hlodBatching_;
    }

    void SetHlodBatching(rocks::HlodBatching batching) noexcept {
        ChangeField(&PrimitiveComponent::AssignHlodBatching, batching);
    }
#endif

    // --- bounds·충돌 ---

    // bounds 배율이다(메시 계열 CalcBounds가 곱한다 — Shape는 쓰지 않는다, UE와 같다).
    // 편집한 배율의 하한이다(0 이하는 bounds가 사라진다).
    static constexpr float MinBoundsScale = 1.0e-4f;

    float BoundsScale() const noexcept {
        return boundsScale_;
    }

    // 오류: 0 이하·비유한.
    Result<void> SetBoundsScale(float scale) noexcept;

    bool GeneratesOverlapEvents() const noexcept {
        return generateOverlapEvents_;
    }

    void SetGenerateOverlapEvents(bool generate) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PrimitiveComponent::AssignGenerateOverlapEvents,
                       generate);
    }

    // overlap 결과를 physics asset body마다 낼지다(UE bMultiBodyOverlap — PhysicsModule 9.4절).
    // body 여럿을 가진 컴포넌트(SkeletalMeshComponent 래그돌)에만 뜻이 있다. 물리 상태를 만들 때
    // 읽으므로 바꾼 값은 다음 물리 상태부터 쓴다.
    bool MultiBodyOverlap() const noexcept {
        return multiBodyOverlap_;
    }

    void SetMultiBodyOverlap(bool multiBody) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PrimitiveComponent::AssignMultiBodyOverlap, multiBody);
    }

    // 충돌 켬이 NoCollision이어도 물리 상태(body)를 만들지다(UE bAlwaysCreatePhysicsState —
    // PhysicsModule 9.9.10절). 참이면 NoCollision 컴포넌트도 질의·시뮬레이션에 끼지 않는 body를
    // 갖고, 충돌을 끄고 켤 때 body를 다시 만들지 않고 충돌 값만 바꾼다. 등록 중에 바꾸면 그
    // 자리에서 물리 상태를 맞춘다(NoCollision이면 body를 만들거나 지운다).
    //
    // 사용 예:
    //   trigger.SetAlwaysCreatePhysicsState(true);   // 충돌을 꺼 둔 동안에도 body 유지
    bool AlwaysCreatesPhysicsState() const noexcept {
        return alwaysCreatePhysicsState_;
    }

    void SetAlwaysCreatePhysicsState(bool always) noexcept;

    rocks::CanBeCharacterBase CanCharacterStepUpOn() const noexcept {
        return canCharacterStepUpOn_;
    }

    // 오류: 범위 밖 enum.
    Result<void> SetCanCharacterStepUpOn(rocks::CanBeCharacterBase value) noexcept;

    // pawn이 이 컴포넌트에 올라설 수 있는지다(UE CanCharacterStepUp — PrimitiveComponent.cpp:5287,
    // Docs/Design/EngineRuntime 35.2절): canCharacterStepUpOn이 Owner가 아니면 그 값, Owner면 소유
    // Actor의 CanBeBaseForCharacter(소유가 없으면 거짓).
    bool CanCharacterStepUp(ObjectHandle pawn) const noexcept;

    // 내비게이션 형상에 관여할 수 있는지다(UE bCanEverAffectNavigation — Docs/Design/Navigation
    // 4.6절 NV2a). 기본: Primitive 거짓, Shape·Mesh 참, Skinned 거짓.
    bool CanEverAffectNavigation() const noexcept {
        return canEverAffectNavigation_;
    }

    // 렌더와 무관하므로 렌더 상태를 건드리지 않는다. 바뀌면 navigation system에 DataChanged를
    // 알린다(UE SetCanEverAffectNavigation → UpdateNavigationData).
    void SetCanEverAffectNavigation(bool affect) noexcept {
        if (canEverAffectNavigation_ != affect) {
            ChangeFieldNow(EditEffect::Navigation,
                           &PrimitiveComponent::AssignCanEverAffectNavigation, affect);
            NotifyNavigationDataChanged();
        }
    }

    // 표면 아래에 navmesh가 생기지 않게 채울지다(UE bFillCollisionUnderneathForNavmesh —
    // Docs/Design/Navigation 11.3절). 지형처럼 속이 찬 것으로 볼 표면에 켠다. 기본 거짓. 뚫린
    // 자리는 NavModifierVolume의 maskFillCollisionUnderneath로 뺀다.
    bool FillsCollisionUnderneathForNavigation() const noexcept {
        return fillCollisionUnderneathForNavigation_;
    }

    // 바뀌면 navigation system에 DataChanged를 알린다.
    void SetFillCollisionUnderneathForNavigation(bool fill) noexcept {
        if (fillCollisionUnderneathForNavigation_ != fill) {
            ChangeFieldNow(EditEffect::Navigation,
                           &PrimitiveComponent::AssignFillCollisionUnderneathForNavigation, fill);
            NotifyNavigationDataChanged();
        }
    }

    // 형상을 언제 navmesh에 넣는지다(UE bHasCustomNavigableGeometry — Docs/Design/Navigation
    // 13.4절). 기본은 충돌이 막을 때만이다.
    rocks::NavigationGeometryExport NavigationGeometryExport() const noexcept {
        return navigationGeometryExport_;
    }

    // 바뀌면 navigation system에 DataChanged를 알린다. 오류: 범위 밖 enum(InvalidArgument).
    //
    // 사용 예:
    //   // 충돌이 없는 덤불도 길에서 뺀다.
    //   (void)bush.SetNavigationGeometryExport(NavigationGeometryExport::Always);
    Result<void> SetNavigationGeometryExport(rocks::NavigationGeometryExport value) noexcept;

    // navigation system이 이 Primitive에 붙인 표지다(2.5절 NV4 — UE bNavigationRelevant의 등록 뒤
    // 값). 0이면 따라가지 않고, 0이 아니면 이동마다 NavElementChange::Moved를 받는다. 값의 뜻은
    // navigation system이 정한다(Rocks Navigation은 요소 종류 — 해제·값 바뀜 때 이전 종류를 본다).
    // navigation system만 정한다(OnNavigationElementChanged 안). 등록을 풀면 World가 0으로 둔다.
    // 저장하지 않는다. 표지는 등록 때 정해지므로 navigation system은 Primitive 등록 전(World
    // Initialize — subsystem)에 꽂는다. 뒤에 꽂거나 빼면 이미 등록된 Primitive의 표지는 맞지 않는다
    // (NV4a3 색인 채우기가 다시 맞춘다).
    //
    // 사용 예:
    //   primitive.SetNavigationTrackTag(static_cast<uint8>(kind)); // 0이면 따라가지 않음
    uint8 NavigationTrackTag() const noexcept {
        return navigationTrackTag_;
    }

    bool IsNavigationTracked() const noexcept {
        return navigationTrackTag_ != 0;
    }

    void SetNavigationTrackTag(uint8 tag) noexcept {
        navigationTrackTag_ = tag;
    }

    // 수집 결과를 바꿀 수 있는 값이 바뀌었음을 navigation system에 알린다(2.5절 NV4
    // NavElementChange::DataChanged — 형상 크기·메시 읽기 끝·충돌 설정 등). 관여 여부와 관계없이
    // 보낸다(받는 쪽이 관여를 다시 본다). 등록 전이거나 navigation system이 없으면 아무것도 하지
    // 않는다. 파생·소유 Actor가 자기 navigation 값(NavModifierVolume area 등)을 바꿀 때 부른다.
    void NotifyNavigationDataChanged() noexcept;

    // 인스턴스 일부가 바뀌었음을 navigation system에 알린다(13.3절). HasNavigationInstances가 참인
    // 파생이 부른다. transforms는 바뀐 인스턴스의 앞·뒤 월드 transform이다(더함은 새 것, 지움은 옛
    // 것, 옮김은 둘 다). 비면 모두 바뀐 것으로 본다. 등록 전이거나 navigation system이 없으면
    // 아무것도 하지 않는다.
    //
    // 사용 예:
    //   const Transform changed[] = {before, after};
    //   NotifyNavigationInstancesChanged(Span<const Transform>(changed, 2));
    void NotifyNavigationInstancesChanged(Span<const Transform> transforms) noexcept;

    // navmesh 수집 대상인지다(UE IsNavigationRelevant — PrimitiveComponent.cpp:3672–3687):
    // canEverAffectNavigation이 참이고, 실효 충돌에 질의가 있고, Pawn 또는 Vehicle 응답이
    // Block이다. navigationGeometryExport가 Always면 충돌을 보지 않고, Never면 거짓이다. World 장부
    // 밖이면 거짓이다.
    virtual bool IsNavigationRelevant() const noexcept;

    // 형상 대신 area modifier를 내는 동적 장애물인지다(ShapeComponent::IsDynamicObstacle —
    // navigation system이 형상과 장애물을 다른 dirty 표지로 나눈다, Navigation 2.5절). 기본은
    // 거짓이다.
    virtual bool IsNavigationObstacle() const noexcept {
        return false;
    }

    // navigation이 쓸 충돌 형상을 아직 기다리는지다(Docs/Design/Navigation 15.4절 — 메시 읽기,
    // 비동기 충돌 쿠킹). 읽는 동안에만 참이다. 메시가 없거나 읽지 못한 컴포넌트는 거짓이다. 편집
    // World의 navigation system이 이것으로 형상이 빠진 채 tile을 짓거나 저장하지 않게 한다.
    // 끝나면 ArriveNavigationGeometry 안에서 NotifyNavigationDataChanged를 부른다. 기본은 거짓이다.
    virtual bool IsNavigationGeometryPending() const noexcept {
        return false;
    }

    // 기다리던 형상을 넣는 중인지다(ArriveNavigationGeometry). 편집 World의 navigation system이 이
    // 동안의 통지만 연 레벨의 형상이 온 것으로 안다. 같은 프레임이라도 그 밖의 통지는 편집이다.
    bool IsNavigationGeometryArriving() const noexcept {
        return navigationGeometryArriving_;
    }

    // 기다리던 형상을 버리고 다른 것을 기다리거나 비우기 직전에
    // 부른다(IsNavigationGeometryPending을 재정의한 클래스 — 메시 바꾸기, 쿠킹 중 메시 고치기).
    // 편집 World에서만 통지를 보낸다. 그러지 않으면 다른 형상이 온 것을 연 레벨의 형상이 온 것으로
    // 안다. 기다리지 않으면 아무 일도 하지 않는다.
    //
    // 사용 예:
    //   NotifyNavigationGeometryReplaced();
    //   ReleaseMeshLoad();
    void NotifyNavigationGeometryReplaced() noexcept;

    // 화면에 그릴 시각화 선과 점을 out에 담는다(Docs/Design/Renderer 39.5e절 RS13d2d — UE proxy의
    // GetDynamicMeshElements에서 PDI로 그리는 몫). RenderVisualizerKind::Lines로 렌더 장면에 들어간
    // 컴포넌트만 보이는 프레임마다 불린다. 기본은 아무것도 담지 않는다. 오류: 할당 실패(그 프레임의
    // 시각화 전체가 실패한다).
    virtual Result<void> CollectVisualizerLines(RenderVisualizerLines& out) const noexcept;

    // CollectVisualizerLines가 담는 그림(RenderVisualizerLines::AddSprite)의 텍스처다. 컴포넌트마다
    // 하나다. 렌더 장면이 그 컴포넌트가 있는 동안 텍스처를 잡아 둔다. 기본은 null(그림 없음)이다.
    virtual AssetId VisualizerSprite() const noexcept {
        return {};
    }

    // 실효 충돌 profile 이름이다(저장 값이 비면 클래스 기본 — 24.3.4절).
    StringView CollisionProfileName() const noexcept;

    // 클래스 기본과 같은 이름(ASCII 대소문자 무시 — UE FName 비교)은 빈 값으로 둔다. 표에 그
    // profile이 있으면 값을 bodySettings 사용자 지정 칸에 옮긴다(UE SetCollisionProfileName →
    // ReadConfig). 없으면 body는 그대로다(마지막 해석 값 — UE와 같다). profile은 물리 데이터라
    // Render 다시 보내기를 표시하지 않는다. 오류: 할당 실패·잘못된 UTF-8(값 유지).
    Result<void> SetCollisionProfileName(StringView name) noexcept;

    // 에셋 기본 충돌 값을 자기 값으로 들인다(UE FBodyInstance::UseExternalCollisionProfile →
    // LoadProfileData — PhysicsModule 7.1.28절, StaticMeshComponent useDefaultCollision이 메시
    // 사본을 넣을 때 부른다). 이름이 표의 profile이면 그 이름과 profile 값(bodySettings 사용자
    // 지정 칸에 옮긴다), "Custom"이면 이름 "Custom"과 defaults의 세 값, 표에 없는 이름이면 그
    // 이름과 자기 값이다(등록의 없는 profile 규칙 — UE는 이름을 "Custom"으로 바꾼다, Warning
    // CollisionProfileMissing). 바뀐 값은 body에 반영한다. 오류: World 장부 밖(InvalidArgument),
    // 할당 실패(값 유지).
    Result<void> UseExternalCollision(const BodyCollisionDefaults& defaults) noexcept;

    // body 값이다(UE FBodyInstance 영속 필드 — CollisionData 6절).
    const BodySettings& GetBodySettings() const noexcept {
        return bodySettings_;
    }

    // body 값을 통째로 넣는다(UE FBodyInstance::CopyBodyInstancePropertiesFrom — PhysicsModule
    // 7.1.28절). settings는 복사한다. 범위를 벗어난 값은 가장 가까운 값이 되고, 충돌 profile을 쓰는
    // 컴포넌트는 object 종류·응답·켬을 profile의 값으로 다시 둔다(profile을 바꾸려면
    // SetCollisionProfileName을 먼저 부른다). 등록된 컴포넌트는 body를 새로 만든다. 지금 값과
    // 같으면 무동작이다. 오류(값 유지): 유한하지 않은 값은 InvalidArgument, 할당 실패. 통지 실패는
    // 값을 쓴 뒤의 오류다.
    //
    // 사용 예(에셋이 가진 물리 설정을 컴포넌트에 옮긴다):
    //   auto set = component.SetCollisionProfileName(type.collisionProfileName.View());
    //   if (set) { set = component.SetBodySettings(type.bodySettings); }
    Result<void> SetBodySettings(const BodySettings& settings) noexcept;

    // 실효 body 물리 재질 값이다(PhysicsModule 7.1.31절 PH7a2 — UE GetSimplePhysicalMaterial
    // 우선순위: 받은 override 값, 없으면 FallbackBodyMaterial — 정적 메시는 메시 재질, 그 밖은 UE
    // 기본 재질). body를 만들 때·weld할 때 쓰고, 바뀌면 body에 반영한다(밀도·질량을 다시 계산하고
    // 다음 접촉부터 결합에 쓴다 — weld면 루트 body의 이 부분).
    const BodyMaterial& GetBodyMaterial() const noexcept {
        return bodyMaterial_;
    }

    // body 물리 재질 override 참조다(bodySettings.physMaterialOverride — 없으면 null).
    const SoftObjectRef<Object>& GetPhysMaterialOverride() const noexcept {
        return bodySettings_.physMaterialOverride;
    }

    // override 재질 참조를 바꾼다(UE SetPhysMaterialOverride — 같은 값이면 아무것도 하지 않는다).
    // 등록된 동안이면 옛 요청을 놓고 World 해석 접점에 새 재질을 요청한다. null이면 받은 값을
    // 지우고 다음 우선순위로 바꾼다. null이 아니면 새 값이 올 때까지 지금 실효 재질을 둔다(UE는
    // 재질이 이미 로드돼 있어 곧바로 바뀐다 — 다음 우선순위를 거쳐 질량이 두 번 바뀌지 않게).
    // 오류: 잘못된 soft 참조 값·할당 실패(값 유지).
    //
    // 사용 예:
    //   SoftObjectRef<Object> ice(allocator);
    //   (void)ice.TryAssign(iceAsset, {});
    //   (void)box.SetPhysMaterialOverride(ice);   // 얼음 재질이 로드되면 body 마찰이 바뀐다
    Result<void> SetPhysMaterialOverride(const SoftObjectRef<Object>& material) noexcept;

    // 해석 접점이 override 재질 값을 넣는다(성공이면 material, 로드·해석 실패면 nullptr — 실효
    // 재질은 다음 우선순위). requested는 요청한 에셋이다. 값을 기다리느라 body를 만들지 않았으면
    // 넣은 뒤 만든다. 오류: requested가 지금 override(경로 없는 대표 에셋)와 다름(InvalidArgument
    // — 늦게 끝난 옛 요청, 값 유지), 범위 밖 값이거나 원천이 requested가 아님(InvalidArgument —
    // 값 유지, IsValidBodyMaterial).
    Result<void> ApplyOverrideBodyMaterial(AssetId requested,
                                           const BodyMaterial* material) noexcept;

    // 받은 override 값이 있는지다.
    bool HasOverrideBodyMaterial() const noexcept {
        return hasOverrideMaterial_;
    }

    // override 재질 요청이 통지를 기다리는지다(World 밖·등록 전·접점 없음이면 거짓).
    bool IsBodyMaterialPending() const noexcept;

    // override 재질 요청이 대기 중이면 거짓이다(소유 Actor 시작을 미룬다 — 메시 로드와 같다).
    bool IsReadyToStart() const noexcept override;

    // --- 물리 body(Docs/Design/PhysicsModule 2.3–2.5절, 7.1.3절) ---

    // body 형상(scale 전 cm 원소 — 7.1.21절)을 geometry 끝에 더한다. 형상이 있는 파생
    // (Box·Sphere·Capsule)이 원소를 더한다. 기본은 형상 없음(원소 0개 — body를 만들지 않는다).
    // 오류: 할당 실패(geometry는 더하던 중일 수 있다).
    virtual Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept;

    // navmesh에 넣을 형상을 geometry 끝에 더한다(UE DoCustomNavigableGeometryExport —
    // Docs/Design/Navigation 11.2절). 기본은 BuildBodyGeometry다. 물리 body를 쿠킹한 byte로 만드는
    // 파생이 샘플을 따로 낼 때 재정의한다. heightfield 원소의 샘플은 여러 스레드가 함께 읽으므로
    // 넘긴 뒤 바꾸지 않는다. 오류: BuildBodyGeometry와 같다.
    virtual Result<void> BuildNavigationGeometry(BodyGeometry& geometry) const noexcept;

    // navmesh 형상을 여러 자리에 놓는지다(UE
    // FNavigationRelevantData::NavDataPerInstanceTransformDelegate —
    // Docs/Design/Navigation 13.2절). 참이면 BuildNavigationGeometry의 형상을 컴포넌트 월드
    // transform이 아니라 AppendNavigationInstances가 준 transform마다 놓는다. 기본은 거짓이다.
    virtual bool HasNavigationInstances() const noexcept {
        return false;
    }

    // 형상을 놓을 월드 transform을 인스턴스 번호 차례로 out 끝에 더한다. body를 만들지 않는
    // 인스턴스(scale이 거의 0)는 뺀다. HasNavigationInstances가 참인 파생이 재정의하고, 게임
    // 스레드에서 부른다. 기본은 아무것도 더하지 않는다. 오류: 할당 실패(out은 더하던 중일 수
    // 있다).
    //
    // 사용 예(파생):
    //   for (const Transform& local : instances_) {
    //       if (!out.TryPushBack(Compose(local))) {
    //           return Result<void>::Failure(ErrorCode::OutOfMemory);
    //       }
    //   }
    virtual Result<void> AppendNavigationInstances(Array<Transform>& out) const noexcept;

    // 형상 크기가 0인지다(UE IsZeroExtent — 기본 거짓, Box·Sphere·Capsule이 재정의). 컴포넌트
    // sweep이 line trace로 바뀐다(UE ComponentSweepMultiByChannel).
    virtual bool IsZeroExtent() const noexcept;

    // 컴포넌트 질의(ComponentTraceAll·ComponentOverlapAll·ComponentOverlapAllByChannel)를 body마다
    // 나눠 하는지와 그 body 목록이다(UE GetAllPhysicsObjects — Docs/Design/PhysicsModule 9.9.2절).
    // 참이면 질의가 out의 body마다 body 실제 형상 자리로 하고(null 칸은 건너뜀), 거짓이면 자기
    // body(weld면 루트 body의 내 부분) 하나로 한다. 기본은 거짓이다. out은 컴포넌트 상태가 바뀌기
    // 전까지만 유효하다.
    //
    // 사용 예(뼈 body가 여럿인 파생):
    //   bool QueryBodies(Span<const PhysicsBodyHandle>& out) const noexcept override {
    //       out = boneBodies_.View();
    //       return true;
    //   }
    virtual bool QueryBodies(Span<const PhysicsBodyHandle>& out) const noexcept;

    // body별 질의(QueryBodies 참)가 body 월드 자세를 컴포넌트 상대로 바꿀 기준 컴포넌트 월드
    // 위치·회전이다(Docs/Design/PhysicsModule 11.3.3절). 기본은 지금 월드 자세다. QueryBodies를
    // 재정의하는 파생은 body와 마지막으로 맞춘 때(body 생성·body에 자세를 넘김·body를 따라 옮김)의
    // 자세를 돌려주도록 함께 재정의한다 — 묶은 이동 범위 안·skipPhysicsMove처럼 body가 따라가지
    // 않은 이동에서도 질의가 body 실제 자리로 된다.
    //
    // 사용 예(파생):
    //   void BodyReferencePose(Vec3d& location, Quatd& rotation) const noexcept override {
    //       location = syncedLocation_;
    //       rotation = syncedRotation_;
    //   }
    virtual void BodyReferencePose(Vec3d& location, Quatd& rotation) const noexcept {
        location = WorldLocation();
        rotation = WorldQuaternion();
    }

    // 뼈마다 body를 갖는 컴포넌트 종류(skeletal)인지다 — per-poly 충돌이라 지금 뼈 body가 없어도
    // 참이다. 기본은 거짓이다. ComponentOverlapComponent가 놓는 쪽을 UE처럼 종류로 거른다
    // (PhysicsModule 11.4.2절 — UE ComponentOverlapComponentImpl의 USkeletalMeshComponent 검사).
    //
    // 사용 예(skeletal 파생):
    //   bool UsesBoneBodies() const noexcept override {
    //       return true;
    //   }
    virtual bool UsesBoneBodies() const noexcept {
        return false;
    }

    // 물리 body handle이다. World에 물리 장면이 있고 형상과 충돌이 있으면 등록 때 생기고 등록 해제
    // 때 없어진다(없으면 IsNull). weld된 컴포넌트는 자기 body가 없다(PhysicsBody가 루트 body).
    PhysicsBodyHandle BodyHandle() const noexcept {
        return bodyHandle_;
    }

    // --- weld(PhysicsModule 2.8절·7.1.23절 — UE WeldTo·UnWeldFromParent) ---
    //
    // weld된 컴포넌트는 자기 원소를 루트 컴포넌트의 body에 합쳐 함께 시뮬레이션한다(자기 body
    // 없음). autoWeld이면 물리 상태를 만들 때, weldSimulatedBodies 부착이면 붙인 뒤 weld하고,
    // 떼기·상태 파괴 때 푼다. 힘·속도·질량·잠듦·body 값 API는 루트로 간다(UE GetBodyInstance() 기본
    // weld).
    //
    // 사용 예:
    //   wheel.WeldTo(chassis);   // 붙이고 chassis body에 합친다
    //   wheel.AddImpulse(kick);  // chassis body에 준다

    bool IsWelded() const noexcept {
        return !weldRoot_.IsNull();
    }

    // 내 원소를 가진 루트 컴포넌트다(weld가 아니면 null).
    ObjectHandle WeldRoot() const noexcept {
        return weldRoot_;
    }

    // weld면 루트 body, 아니면 자기 body다(UE GetBodyInstance() 기본 bGetWelded).
    PhysicsBodyHandle PhysicsBody() const noexcept {
        return IsWelded() ? weldBody_ : bodyHandle_;
    }

    // 이 컴포넌트가 루트인 weld 부분 가운데 body에 합쳐진 것을 parts 끝에 더한다(UE
    // ShapeToBodiesMap의 자식 body — PhysicsModule 7.1.23절). 부착 하위 트리를 깊이 우선·자식
    // 차례로 훑고(body 없는 중간 컴포넌트를 거친 자손 포함) 자기는 넣지 않는다. 읽기만 한다.
    //
    // 사용 예:
    //   Array<ObjectHandle> parts(allocator);
    //   if (auto collected = root.CollectWeldedParts(root.BodyHandle(), parts); !collected) { ... }
    //
    // 인자:
    // - body: 루트 body다(자기 body 또는 뼈마다 body를 가진 파생의 뼈 body).
    // - parts: 결과를 더할 배열이다(이전 내용을 둔다).
    //
    // 오류: 할당 실패(OutOfMemory)뿐이다. 실패하면 parts는 일부만 더한 상태일 수 있다.
    Result<void> CollectWeldedParts(PhysicsBodyHandle body, Array<ObjectHandle>& parts) noexcept;

    // 뼈 이름의 body handle이다(UE GetBodyInstance(BoneName) — PhysicsModule 9.5절 8). 기본은
    // 이름과 상관없이 PhysicsBody()다(UE UPrimitiveComponent는 BoneName을 보지 않는다). 여러 body를
    // 가진 파생(SkeletalMeshComponent)은 None이면 루트 body, 아니면 그 뼈의 body(없으면 빈
    // handle)다. handle 컴포넌트·constraint 컴포넌트가 뼈를 고를 때 쓴다.
    //
    // 사용 예:
    //   const PhysicsBodyHandle body = target.GetBodyHandle(handName);   // 래그돌 손 body
    virtual PhysicsBodyHandle GetBodyHandle(Name bone) const noexcept {
        (void)bone;
        return PhysicsBody();
    }

    // parent의 socket에 붙어 있지 않으면 월드 transform을 유지하며 붙이고 weld한다(UE WeldTo).
    // weldToKinematicParent면 시뮬레이션하지 않는 루트에도 합친다. 루트가 없거나 합칠 수 없으면
    // 자기 body로 남는다.
    void WeldTo(ObjectHandle parent, StringView socket = {},
                bool weldToKinematicParent = false) noexcept;

    // 루트 body에서 빠지고 자기 body를 다시 만든다(UE UnWeldFromParent). 같은 루트에 이 컴포넌트를
    // 거쳐 weld된 자손도 빠져 자기 body를 만든다. 이 컴포넌트가 시뮬레이션하면 그 자손을 다시 자기
    // body에 합친다.
    void UnWeldFromParent() noexcept;

    // 직접 자식마다 UnWeldFromParent다(UE UnWeldChildren).
    void UnWeldChildren() noexcept;

    // 부모 쪽 루트 body에 합칠지다(UE FBodyInstance::bAutoWeld — 영속, 기본 거짓). 물리 상태를 만들
    // 때와 루트가 시뮬레이션으로 바뀔 때(ApplyWeldOnChildren) 본다.
    void SetAutoWeld(bool autoWeld) noexcept {
        bodySettings_.autoWeld = autoWeld;
    }

    bool GetAutoWeld() const noexcept {
        return bodySettings_.autoWeld;
    }

    // body 운동 종류다(2.5절): Mobility가 Movable이 아니면 Static, Movable이고 simulatePhysics면
    // Dynamic, 그 밖은 Kinematic. 서버가 위치를 정하면(IsMovedByServer — Actor의 루트이거나 배치를
    // 받는 component) Dynamic이 되지 않는다.
    BodyMotion PhysicsBodyMotion() const noexcept;

    // 이 component가 지금 스스로 시뮬레이션해야 하는지다: simulatePhysics이고, 서버가 위치를 정하지
    // 않고(IsMovedByServer), 서버에서 용접됐는데 합칠 body를 기다리는 것도 아니다.
    // simulatePhysics만 보면 클라이언트에서 받은 물건이 떨어지거나 부모에서 떼인다.
    bool WantsSimulation() const noexcept {
        return bodySettings_.simulatePhysics && !IsMovedByServer() &&
               weldAuthority_ != WeldAuthority::Welded;
    }

    // body가 있고 시뮬레이션하는지다(UE IsSimulatingPhysics — body가 있고 운동 종류가 Dynamic).
    // 이동 컴포넌트는 시뮬레이션하는 대상을 움직이지 않는다(Docs/Design/EngineRuntime 34.3절).
    // 여러 body를 가진 파생(SkeletalMeshComponent)은 루트 body 값으로 재정의한다(PhysicsModule
    // 9.5절 PH9d2). weld 자식은 weld body 값이다(UE GetBodyInstance()의 WeldParent — PhysicsModule
    // 9.9.7절 PH9e8b, 뼈 body면 그 뼈 body).
    virtual bool IsSimulatingPhysics() const noexcept;

    // 시뮬레이션하면 body의 선속도다. 용접됐고 시뮬레이션하지 않으면 용접 루트의
    // ComponentVelocity다(서버나 게임이 그 루트를 옮긴다). 그 루트를 읽을 수 없으면 0이다.
    Vec3d CurrentVelocity() const noexcept override;

    // 물리 시뮬레이션을 켜거나 끈다(UE SetSimulatePhysics — bodySettings.simulatePhysics,
    // PhysicsModule 2.3.1·7.1.5절). 켤 때 등록돼 있고 부모가 있으면 먼저 월드 transform을 유지하며
    // 뗀다(시뮬레이션하는 컴포넌트는 부착될 수 없다). body가 있으면 다시 만들지 않고 Kinematic ↔
    // Dynamic으로 바꾼다: 끄면 그 자리에서 속도 0, 켜면 startAwake일 때 깨운다. Movable이 아니면
    // 값만 바꾸고 Warning SimulateOnStaticBody다(Static body 그대로). SkeletalMeshComponent는
    // 떼지 않고 뼈 body를 바꾸도록 재정의한다(PhysicsModule 9.5절 PH9d2).
    //
    // 사용 예:
    //   ball.SetSimulatePhysics(true);   // 다음 고정 스텝부터 떨어진다
    virtual void SetSimulatePhysics(bool simulate) noexcept;

    // 시뮬레이션 접촉 hit를 받을지 바꾼다(UE SetNotifyRigidBodyCollision —
    // bodySettings.notifyRigidBodyCollision, PhysicsModule 5.4절·7.1.12절). 켜면 이 컴포넌트의
    // body가 닿는 스텝마다(solver 충격량이 있거나 probe 접촉) 소유 Actor의 OnHit가 불린다. body가
    // 있으면 다음 step부터 적용된다. 여러 body를 가진 파생(SkeletalMeshComponent)은 모든 body
    // 값을 바꾼다(PhysicsModule 9.5절 PH9d3b).
    //
    // 사용 예:
    //   ball.SetNotifyRigidBodyCollision(true);   // 바닥에 닿으면 Actor::OnHit
    virtual void SetNotifyRigidBodyCollision(bool notify) noexcept;

    // --- 힘·충격량·속도(PhysicsModule 2.6절·7.1.17절 — UE PrimitiveComponentPhysics.cpp) ---
    //
    // 단위는 cm·kg·초이고 위치는 월드 cm다(…Local만 body 공간). 시뮬레이션하는 body(Dynamic)에만
    // 효력이 있고 효력이 있으면 body를 깨운다. body가 없거나 Static·Kinematic이면 무시한다(UE와
    // 같다 — 속도 setter의 Kinematic 무시만 다르다). 충격량은 다음 고정 스텝에 속도에 더해지고(바로
    // 읽으면 옛 속도 — UE). 힘·토크는 고정 스텝 밖(Update 등)에서 주면 그 프레임의 모든 고정
    // 스텝에, Fixed hook 안에서 주면 그 스텝에만 작용한다(UE bAllowSubstepping — 지속 힘은
    // 프레임마다 다시 준다). 비유한 값은 무시한다(Warning NonFiniteBodyInput). 방사가 아닌 호출은
    // UE처럼 잘못된 호출을 경고한다: Movable이 아님(StaticComponentMoved), 시뮬레이션
    // 꺼짐(PhysicsOperationWithoutSimulation), 물리 충돌 없음
    // (PhysicsOperationWithoutPhysicsCollision — 뒤 둘은 Release 빌드 밖).
    //
    // 사용 예:
    //   ball.AddImpulse(Vec3d(0.0, 0.0, 200.0));            // 2 kg이면 다음 스텝에 +100 cm/s
    //   ball.AddForce(Vec3d(0.0, 0.0, 980.0), true);        // 스텝마다 주면 중력 상쇄
    //   ball.AddRadialImpulse(blast, 500.0, 1000.0, RadialFalloff::Linear, true);

    // 질량 중심에 충격량(kg·cm/s)을 준다. velocityChange면 값이 속도 변화(cm/s)다.
    void AddImpulse(const Vec3d& impulse, bool velocityChange = false) noexcept;
    // 각충격량(kg·cm²/s — rad 기준, 월드 축)을 준다. velocityChange면 각속도 변화(rad/s)다.
    void AddAngularImpulseInRadians(const Vec3d& impulse, bool velocityChange = false) noexcept;
    // 각충격량을 도 기준으로 준다(rad로 바꿔 같은 경로).
    void AddAngularImpulseInDegrees(const Vec3d& impulse, bool velocityChange = false) noexcept;
    // location(월드 cm)에 충격량을 준다(선형 몫과 질량 중심 둘레 각 몫).
    void AddImpulseAtLocation(const Vec3d& impulse, const Vec3d& location) noexcept;
    // location에 속도 변화(cm/s)를 내는 충격량(질량 × 값)을 준다.
    void AddVelocityChangeImpulseAtLocation(const Vec3d& velocityChange,
                                            const Vec3d& location) noexcept;
    // origin에서 radius(cm) 안의 이 body를 바깥으로 민다(질량 중심 기준, 거리 < radius). strength는
    // 충격량 크기(kg·cm/s, velocityChange면 cm/s)다. ignoreRadialImpulse면 무시한다. 여러 body를
    // 가진 파생(SkeletalMeshComponent)은 모든 body에 질량 비례로 나눠 준다(PhysicsModule 9.5절 8).
    virtual void AddRadialImpulse(const Vec3d& origin, double radius, double strength,
                                  RadialFalloff falloff, bool velocityChange = false) noexcept;
    // 질량 중심에 힘(kg·cm/s²)을 준다. accelerationChange면 값이 가속도(cm/s²)다.
    void AddForce(const Vec3d& force, bool accelerationChange = false) noexcept;
    // location(월드 cm)에 힘을 준다.
    void AddForceAtLocation(const Vec3d& force, const Vec3d& location) noexcept;
    // body 공간 location·힘을 준다(body 원점 transform으로 월드로 바꾼다).
    void AddForceAtLocationLocal(const Vec3d& force, const Vec3d& location) noexcept;
    // origin에서 radius 안(거리 <= radius)의 이 body를 바깥으로 미는 힘이다. strength는 힘
    // 크기(kg·cm/s², accelerationChange면 cm/s²)다. ignoreRadialForce면 무시한다. 여러 body를 가진
    // 파생은 AddRadialImpulse와 같이 질량 비례로 나눠 준다.
    virtual void AddRadialForce(const Vec3d& origin, double radius, double strength,
                                RadialFalloff falloff, bool accelerationChange = false) noexcept;
    // 토크(kg·cm²/s² — rad 기준, 월드 축)를 준다. accelerationChange면 각가속도(rad/s²)다.
    void AddTorqueInRadians(const Vec3d& torque, bool accelerationChange = false) noexcept;
    // 토크를 도 기준으로 준다.
    void AddTorqueInDegrees(const Vec3d& torque, bool accelerationChange = false) noexcept;

    // 선속도(cm/s)를 바꾼다(addToCurrent면 더한다). 허용 자유도로 거르고 상한으로 자르며, 잠든
    // body는 거의 0이 아닌 속도에 깨운다. Movable이 아니면 경고한다. Kinematic은 무시한다(UE는 값을
    // 넣지만 Kinematic이 그 속도로 움직이지 않는다 — Jolt Kinematic은 움직이므로 다르게 둔다).
    void SetPhysicsLinearVelocity(const Vec3d& velocity, bool addToCurrent = false) noexcept;
    // 선속도(cm/s)다(body가 없으면 0).
    Vec3d GetPhysicsLinearVelocity() const noexcept;
    // 월드 점 point의 속도(cm/s)다: v + ω × (point − 질량 중심)(UE GetUnrealWorldVelocityAtPoint).
    Vec3d GetPhysicsLinearVelocityAtPoint(const Vec3d& point) const noexcept;
    // 각속도(월드 축)를 바꾼다(rad/s·도/s — 규칙은 SetPhysicsLinearVelocity와 같다).
    void SetPhysicsAngularVelocityInRadians(const Vec3d& velocity,
                                            bool addToCurrent = false) noexcept;
    void SetPhysicsAngularVelocityInDegrees(const Vec3d& velocity,
                                            bool addToCurrent = false) noexcept;
    // 각속도(월드 축, rad/s·도/s)다(body가 없으면 0).
    Vec3d GetPhysicsAngularVelocityInRadians() const noexcept;
    Vec3d GetPhysicsAngularVelocityInDegrees() const noexcept;

    // --- 질량·body 값(PhysicsModule 2.6절·7.1.18절 — UE PrimitiveComponentPhysics.cpp) ---
    //
    // setter는 bodySettings(영속)를 바꾸고 body가 있으면 바로 넣는다(없으면 값만 — 다음 body가
    // 쓴다). 비유한 값·음수 감쇠·음수 각속도 상한은 값을 바꾸지 않고 Warning InvalidBodyValue다.
    // 여러 body를 가진 파생(SkeletalMeshComponent)은 루트 body 값을 바꾸고 읽는다(UE
    // GetBodyInstance() — PhysicsModule 9.5절 8). 루트 body가 없으면 setter는 아무것도 하지 않고
    // getter는 0·거짓이다.
    //
    // 사용 예:
    //   crate.SetMassOverrideInKg(2.0f);        // 2 kg(다음 스텝부터 그 질량)
    //   crate.SetCenterOfMass(Vec3d(0.0, 0.0, -10.0));
    //   crate.SetEnableGravity(false);

    // 질량(kg)이다(UE 규칙 — 7.1.15절). body가 없거나 Static이면 0이다. 시뮬레이션하지 않으면
    // 경고한다(UE GetMass). SkeletalMeshComponent는 모든 body 질량의 합이다.
    virtual float GetMass() const noexcept;
    // overrideMass면 질량을 massInKg로 둔다(아니면 형상 질량 규칙으로 돌아간다 — UE
    // SetMassOverrideInKg). 질량·관성을 다시 계산하고 깨우지 않는다.
    void SetMassOverrideInKg(float massInKg, bool overrideMass = true) noexcept;
    // 형상 질량 배율(UE MassScale)이다.
    void SetMassScale(float scale) noexcept;
    float GetMassScale() const noexcept;

    // 월드 질량 중심(cm)이다(body가 없으면 0).
    Vec3d GetCenterOfMass() const noexcept;
    // 질량 중심 이동(body 공간 cm — UE COMNudge)을 바꾼다.
    void SetCenterOfMass(const Vec3d& offset) noexcept;
    // 관성(kg·cm², body 축 대각 — UE GetInertiaTensor)이다. body가 없거나 Static이면 0이다. 지금
    // 형상(상자·구·캡슐)은 축이 정렬돼 UE 주값과 같다(비대각 형상은 PH6 — 7.1.18절).
    Vec3d GetInertiaTensor() const noexcept;

    // 각속도 상한을 덮어쓴다(UE SetPhysicsMaxAngularVelocity — overrideMaxAngularVelocity를 켠다).
    // addToCurrent면 body의 지금 실효 상한에 더한다(body가 없으면 더하지 않는다 — UE).
    void SetPhysicsMaxAngularVelocityInDegrees(float maxDegrees,
                                               bool addToCurrent = false) noexcept;
    void SetPhysicsMaxAngularVelocityInRadians(float maxRadians,
                                               bool addToCurrent = false) noexcept;
    // 실효 각속도 상한이다(덮어쓰기면 그 값, 아니면 물리 설정 — 장면이 없으면 Collision 기본).
    float GetPhysicsMaxAngularVelocityInDegrees() const noexcept;
    float GetPhysicsMaxAngularVelocityInRadians() const noexcept;

    // 중력을 켜거나 끈다(켜면 Dynamic body를 깨운다 — UE SetEnableGravity). SkeletalMeshComponent는
    // 컴포넌트 값을 바꾸고 모든 body에 (값 && 에셋 body 중력)을 넣으며, 읽기는 컴포넌트 값이다.
    virtual void SetEnableGravity(bool enable) noexcept;
    virtual bool IsGravityEnabled() const noexcept;

    // 선형·각 감쇠(1/s — 음수 거부)다.
    void SetLinearDamping(float damping) noexcept;
    float GetLinearDamping() const noexcept;

    void SetAngularDamping(float damping) noexcept;
    float GetAngularDamping() const noexcept;

    // CCD를 켜거나 끈다(UE SetUseCCD — Jolt LinearCast).
    void SetUseCCD(bool useCcd) noexcept;
    // gyroscopic 토크를 켜거나 끈다(회전 축을 잠근 body는 켜도 꺼진다 — 7.1.16절).
    void SetGyroscopicTorqueEnabled(bool enable) noexcept;
    bool GetGyroscopicTorqueEnabled() const noexcept;

    // 자유도 방식을 바꾸고 잠금을 다시 넣는다(UE SetConstraintMode → SetDOFLock — 잠금 표지는
    // 그대로, 7.1.16절). 모르는 값은 Warning InvalidBodyValue다.
    void SetConstraintMode(DofMode mode) noexcept;

    // --- 잠듦·깨움(PhysicsModule 2.7절·7.1.19절 — UE WakeRigidBody·PutRigidBodyToSleep) ---
    //
    // Dynamic body에만 효력이 있다. 깨움·잠듦 이벤트를 내지 않는다(UE — 깨우면 쌓인 이벤트도
    // 지운다). 재우면 속도가 0이고 대기 충격량·힘을 버린다.
    //
    // 사용 예:
    //   crate.PutRigidBodyToSleep();   // 쌓아 둔 상자를 처음부터 재운다
    //   if (!crate.RigidBodyIsAwake()) { crate.WakeRigidBody(); }
    void WakeRigidBody() noexcept;
    void PutRigidBodyToSleep() noexcept;
    // Dynamic body가 깨어 있는지다(Kinematic·Static·body 없음 거짓 — UE IsInstanceAwake).
    bool RigidBodyIsAwake() const noexcept;

    // 깨움·잠듦 이벤트(componentWake·componentSleep)를 낼지다(UE bGenerateWakeEvents — 영속, 기본
    // 거짓, 발행 때 본다). 값은 RootBodySettings()다(보통 컴포넌트는 자기 값, skeletal은 루트 body
    // 실행 값 — UE ShouldDispatchWakeEvents(NAME_None), PhysicsModule 9.5절 PH9d3b). 그 값이
    // 없으면 setter는 무동작이고 getter는 거짓이다.
    void SetGenerateWakeEvents(bool generate) noexcept {
        if (BodySettings* settings = RootBodySettings(); settings != nullptr) {
            settings->generateWakeEvents = generate;
        }
    }

    bool GetGenerateWakeEvents() const noexcept {
        const BodySettings* settings = RootBodySettings();
        return settings != nullptr && settings->generateWakeEvents;
    }

    // 깨움(awake)·잠듦 이벤트를 발행한다(UE DispatchWakeEvents — Physics의 PhysicsResults만 부른다,
    // 7.1.19절). GetGenerateWakeEvents()가 거짓이거나 파괴 대기면 자기 발행은 하지 않는다. 그다음
    // 이 컴포넌트에 직접 weld된 자식에 재귀로 전한다(7.1.23절). skeletal은 body마다 전이 하나씩
    // 불린다(UE 5.8 OnSyncBodies — 뼈 이름 없음).
    void DispatchWakeEvents(bool awake) noexcept;

    // end physics 콜백이다(PhysicsScene::SetEndPhysicsCallback으로 등록한 컴포넌트만 — UE
    // TG_EndPhysics 컴포넌트 tick, PhysicsModule 9.4절). 이번 프레임의 결과 반영·깨움·hit가 끝난
    // 뒤이고 PostPhysics Tick보다 먼저다. 기본은 무동작이다.
    virtual void OnEndPhysics() noexcept {
    }

    // 미룬 kinematic 갱신을 반영하라는 hook이다(PhysicsScene::MarkDeferredKinematicUpdate로
    // 표시한 컴포넌트만 — UE UpdateKinematicsOnDeferredSkelMeshes, PhysicsModule 9.9.6절).
    // World가 Physics 단계에 들어갈 때(pause 중 제외)와 고정 스텝마다 PhysicsSimulate 앞에서
    // 표시 순서대로 부른다. teleport·needsSkinning은 합친 표시 값이다. 기본은 무동작이다.
    virtual void OnDeferredKinematicUpdate(TeleportMode teleport, bool needsSkinning) noexcept {
        (void)teleport;
        (void)needsSkinning;
    }

    // 방사 충격량·힘을 무시하는지다(UE bIgnoreRadialImpulse·bIgnoreRadialForce — 영속, 기본 거짓).
    bool GetIgnoreRadialImpulse() const noexcept {
        return ignoreRadialImpulse_;
    }

    void SetIgnoreRadialImpulse(bool ignore) noexcept {
        ChangeField(&PrimitiveComponent::AssignIgnoreRadialImpulse, ignore);
    }

    bool GetIgnoreRadialForce() const noexcept {
        return ignoreRadialForce_;
    }

    void SetIgnoreRadialForce(bool ignore) noexcept {
        ChangeField(&PrimitiveComponent::AssignIgnoreRadialForce, ignore);
    }

    // MoveComponent sweep hit에 물리 재질을 실을지다(UE bReturnMaterialOnMove — 기본 거짓,
    // PhysicsModule 7.1.32절 PH7b3). OnHit 이벤트가 받는 hit도 같다.
    bool GetReturnMaterialOnMove() const noexcept {
        return returnMaterialOnMove_;
    }

    void SetReturnMaterialOnMove(bool value) noexcept {
        ChangeField(&PrimitiveComponent::AssignReturnMaterialOnMove, value);
    }

    // MoveComponent sweep이 complex 충돌(메시 삼각형 등)로 쓸지다(UE bTraceComplexOnMove — 기본
    // 거짓이면 단순 충돌로, PhysicsModule 7.1.32절). 질의 traceComplex로 넘긴다.
    bool GetTraceComplexOnMove() const noexcept {
        return traceComplexOnMove_;
    }

    void SetTraceComplexOnMove(bool value) noexcept {
        ChangeField(&PrimitiveComponent::AssignTraceComplexOnMove, value);
    }

    // 이 컴포넌트를 delta만큼 옮기고 rotation으로 돌린다(UE MoveComponent —
    // Docs/Design/PhysicsModule 5.1절·7.1.10절). sweep이면 자기 body 형상으로 쓸고 가(채널·응답은
    // 자기 것, 자기 Actor와 이동 무시 목록은 뺀다) 막는 hit 앞(pullback)에 멈추고 hit를
    // 발행한다(자기 Actor·상대 Actor의 OnHit). 시작 겹침에서 빠져나가는 이동은 막히지 않는다.
    // outHit가 있으면 막는 hit를, 없으면 trace 시작·끝만 채운 빈 hit를 쓴다. 반환 값은
    // 움직였는지다(sweep 최소 이동 이하·같은 회전이면 움직이지 않고 참 — UE). 오류:
    // Static·Stationary 이동(InvalidArgument — StaticComponentMoved), 0·비유한 rotation·비유한
    // delta(InvalidArgument), 질의 할당 실패.
    //
    // 사용 예:
    //   HitResult hit;
    //   (void)box.MoveComponent(velocity * dt, box.WorldQuaternion(), true, &hit, {});
    //   if (hit.IsValidBlockingHit()) { ... }   // 벽에 닿았다
    Result<bool> MoveComponent(const Vec3d& delta, const Quatd& rotation, bool sweep,
                               HitResult* outHit, const MoveOptions& options) noexcept;

    // 주어진 형상을 rotation으로 position에 놓았을 때 이 컴포넌트의 body와 겹치면 참이고 out에
    // 형상을 밀어낼 단위 방향과 거리(cm)를 쓴다(UE ComputePenetration — Docs/Design/PhysicsModule
    // 5.2절·7.1.13절). body·물리 장면이 없거나 겹치지 않으면 거짓이다(out은 그대로).
    //
    // 사용 예:
    //   MtdResult mtd;
    //   if (wall.ComputePenetration(mtd, CollisionShape::Sphere(20.0), at, Quatd())) {
    //       at += mtd.direction * mtd.distance;   // 벽 밖으로
    //   }
    bool ComputePenetration(MtdResult& out, const CollisionShape& shape, const Vec3d& position,
                            const Quatd& rotation) const noexcept;

    // --- 컴포넌트 대상 질의(Docs/Design/PhysicsModule 11.2절 PH12a — UE 이름) ---
    // 이 컴포넌트 충돌 하나에만 하는 질의다. 장면의 다른 body와 응답·채널·무시 목록은 보지 않는다.
    // 대상은 이 컴포넌트 자기 원소다(weld 자식이면 weld body의 자기 부분, skeletal은 뼈 body마다
    // 합친다). body가 없으면(물리 장면 없음·등록 전·충돌 없음·per-poly skeletal — UE Bodies가
    // 비어 있다) hit 없음이다. 컴포넌트가 쥔 body가 장면에 없으면(엔진 장부 어긋남) Error를 남기고
    // hit 없음이다.

    // start → end 선이 이 컴포넌트 충돌에 처음 닿는 hit를 out에 쓴다(UE LineTraceComponent).
    // params는 traceComplex(참이면 complex 역할 원소, 아니면 단순 역할)·returnPhysicalMaterial만
    // 쓴다. out은 늘 trace 시작·끝만 채운 빈 hit로 시작하고, hit의 blockingHit는 거짓이다(UE).
    // 길이가 KindaSmallNumber 이하이거나 값이 비유한이면 거짓이다. 시작점이 볼록 원소 안이면
    // startPenetrating hit다.
    //
    // 사용 예:
    //   HitResult hit;
    //   if (capsule.LineTraceComponent(hit, boxCenter, capsuleAxisPoint)) {
    //       push = hit.impactPoint;   // capsule 표면의 점
    //   }
    bool LineTraceComponent(HitResult& out, const Vec3d& start, const Vec3d& end,
                            const QueryParams& params = {}) const noexcept;

    // shapeRotation으로 놓은 shape를 start → end로 쓸어 이 컴포넌트 충돌에 처음 닿는 hit를 out에
    // 쓴다(UE SweepComponent). shape 크기가 거의 0이면 LineTraceComponent와 같다. 길이 0이면 시작
    // 겹침만 찾는다. 재질 칸은 채우지 않는다(UE). out·반환 값은 LineTraceComponent와 같고, 0·비유한
    // rotation도 거짓이다.
    bool SweepComponent(HitResult& out, const Vec3d& start, const Vec3d& end,
                        const Quatd& shapeRotation, const CollisionShape& shape,
                        bool traceComplex = false) const noexcept;

    // rotation으로 position에 놓은 shape가 이 컴포넌트 충돌(단순 역할 원소)과 겹치는지다(UE
    // OverlapComponent). 닿기만 해도 겹침이다. Line·비유한 값·0 rotation이면 거짓이다.
    bool OverlapComponent(const Vec3d& position, const Quatd& rotation,
                          const CollisionShape& shape) const noexcept;

    // 다른 컴포넌트 other의 충돌 형상을 (location, rotation)에 놓으면 이 컴포넌트 충돌(단순 역할
    // 원소 — skeletal은 뼈 body 하나라도)과 겹치는지다(UE ComponentOverlapComponent — 물리
    // 11.4.2절). other의 지금 자세는 보지 않고, other의 볼록 원소만 놓는다(삼각형 메시 원소는
    // 건너뛴다). weld 자식은 양쪽 모두 자기 원소만이다. 응답·채널·무시 목록은 보지 않는다. 닿기만
    // 해도 겹침이다.
    //
    // 거짓: other가 null·Primitive 아님·옛 handle, 어느 쪽이든 body 없음, 비유한 값·0 rotation.
    // other가 여러 body(skeletal)면 Warning ComponentOverlapUnsupported와 거짓이다(UE). 장면에
    // 없는 body(장부 어긋남)는 Error와 거짓이다. 상태는 바꾸지 않는다(UE처럼 const가 아니다).
    //
    // 사용 예:
    //   // 문을 닫힌 자리에 놓으면 캐릭터 capsule과 겹치는지 미리 본다.
    //   const bool blocked = capsule.ComponentOverlapComponent(door, closedLocation,
    //   closedRotation);
    bool ComponentOverlapComponent(ObjectHandle other, const Vec3d& location,
                                   const Quatd& rotation) noexcept;

    // point에서 이 컴포넌트 충돌(볼록 원소 — 삼각형 메시는 보지 않는다)의 가장 가까운 점과 그
    // 거리의 제곱(cm²)이다(UE GetSquaredDistanceToCollision). point가 충돌 안이면 거리 0·점
    // 그대로다. outClosestPoint는 잴 수 없을 때 point다. 반환 값은 쟀는지다(볼록 원소·body가 없으면
    // 거짓).
    bool GetSquaredDistanceToCollision(const Vec3d& point, double& outSquaredDistance,
                                       Vec3d& outClosestPoint) const noexcept;

    // point에서 이 컴포넌트 충돌까지의 거리(cm)다(UE GetDistanceToCollision). 잴 수 없으면 −1이다.
    double GetDistanceToCollision(const Vec3d& point, Vec3d& outClosestPoint) const noexcept;

    // point에서 bone body(None이면 루트 body — skeletal이 아니면 이 컴포넌트 body) 충돌까지의
    // 거리(cm)와 가장 가까운 점이다(UE GetClosestPointOnCollision). 잴 수 없으면 −1이고
    // outPointOnBody는 point다.
    double GetClosestPointOnCollision(const Vec3d& point, Vec3d& outPointOnBody,
                                      Name bone = Name()) const noexcept;

    // 이 컴포넌트의 충돌 형상을 inflation(cm)만큼 부풀린 질의 형상이다(UE GetCollisionShape —
    // 7.1.13절). 기본은 월드 bounds 상자이고 구·상자·캡슐은 자기 크기(scale 반영)다.
    virtual CollisionShape GetCollisionShape(double inflation) const noexcept;

    // 이동 sweep에서 무시할 Actor·컴포넌트다(UE IgnoreActorWhenMoving·IgnoreComponentWhenMoving —
    // 실행 상태, 저장하지 않는다). ignore가 참이면 더하고(이미 있으면 그대로) 거짓이면 뺀다. 오류:
    // 할당 실패.
    Result<void> IgnoreActorWhenMoving(ObjectHandle actor, bool ignore) noexcept;
    Result<void> IgnoreComponentWhenMoving(ObjectHandle component, bool ignore) noexcept;

    void ClearMoveIgnoreActors() noexcept {
        moveIgnoreActors_.Clear();
    }

    void ClearMoveIgnoreComponents() noexcept {
        moveIgnoreComponents_.Clear();
    }

    Span<const ObjectHandle> MoveIgnoreActors() const noexcept {
        return moveIgnoreActors_.View();
    }

    Span<const ObjectHandle> MoveIgnoreComponents() const noexcept {
        return moveIgnoreComponents_.View();
    }

    // --- overlap(Docs/Design/PhysicsModule 5.3절·7.1.11절) ---

    // 지금 겹친 컴포넌트다(UE GetOverlappingComponents — 실행 상태, 저장하지 않는다). 겹침은
    // 대칭이다(상대 장부에도 이 컴포넌트가 있다). 순서는 정하지 않는다(끝낸 칸은 마지막 칸으로
    // 메운다 — UE RemoveAtSwap). 이 컴포넌트의 Borrow 범위에서만 쓴다.
    //
    // 사용 예:
    //   auto inside = world.With<BoxComponent>(trigger, [&](BoxComponent& box) noexcept {
    //       return box.IsOverlappingComponent(playerCapsule);
    //   });
    Span<const ObjectHandle> OverlappingComponents() const noexcept {
        return overlappingComponents_.View();
    }

    bool IsOverlappingComponent(ObjectHandle component) const noexcept {
        return overlappingComponents_.Contains(component);
    }

    // actor의 Primitive 컴포넌트 중 other의 컴포넌트와 겹친 것이 있는지다(UE
    // AActor::IsOverlappingActor). 어느 쪽이든 없는 Actor면 거짓이다.
    static bool IsOverlappingActor(World& world, ObjectHandle actor, ObjectHandle other) noexcept;

    // 자기 장부를 지금 자리의 overlap 질의로 갱신한 뒤 자식으로 내려간다(UE UpdateOverlapsImpl —
    // 7.1.11절). generateOverlapEvents가 거짓이거나 질의 충돌이 꺼져 있으면 겹침을 모두 끝낸다.
    // transform setter·MoveComponent·충돌 설정 변경·Actor 시작이 부르므로 직접 부를 일은 드물다.
    // 할당 실패면 장부를 그대로 둔다(다음 갱신 때 다시 계산한다).
    void UpdateOverlaps() noexcept override;

protected:
    // 묶은 이동 갱신 접점(PhysicsModule 11.3.3절·11.3.5절 — SceneComponent)이다.
    void ScopedMovementListSizes(usize& overlaps, usize& hits) const noexcept override;
    void TruncateScopedMovementLists(usize overlaps, usize hits) noexcept override;
    // 미룬 겹침·hit 목록을 꺼낸 뒤 전파하고, 미룬 겹침으로 overlap을 갱신하고(바뀌었거나
    // 움직였으면) 미룬 hit를 지금 응답이 Block일 때만 낸다(UE EndScopedMovementUpdate
    // SC:1288-1330).
    void CompleteScopedMovement(const ScopedMovementRecord& record) noexcept override;

public:
    // 물리 볼륨을 고른다(UE UPrimitiveComponent::UpdatePhysicsVolume — Docs/Design/EngineRuntime
    // 35.14절). World 볼륨 목록이 비면 기본 볼륨, overlap 이벤트·질의 충돌이 켜져 있으면 겹침
    // 장부의 볼륨(상대가 generateOverlapEvents) 가운데 priority 최대 + IsOverlapInVolume, 아니면
    // 자기 형상 overlap 질의(볼륨 bounds와 겹칠 때만)의 볼륨에서 같은 규칙이다.
    void UpdatePhysicsVolume(bool notify) noexcept override;

    // 물리 결과를 컴포넌트에 쓴다(Docs/Design/PhysicsModule 3.4절 — Physics의 PhysicsResults만
    // 부른다). 월드 위치(cm)·회전으로 옮기되 자기 body로 되돌려 보내지 않는다(UE
    // MOVECOMP_SkipPhysicsMove). 부착된 자식은 따라가고 자기 body를 옮긴다. 오류: 이동 실패(그대로
    // 돌려준다 — SetWorldLocationAndRotation).
    Result<void> ApplyPhysicsTransform(const Vec3d& location, const Quatd& rotation) noexcept;

    // hit·overlap 이벤트다(UE OnComponentHit·OnComponentBeginOverlap·OnComponentEndOverlap —
    // Docs/Design/PhysicsModule 5.5절·7.1.14절). componentHit는 소유 Actor의 OnHit·actorHit 뒤,
    // overlap 이벤트는 World가 Playing일 때 Actor hook보다 먼저 발행한다(같은 Actor 컴포넌트끼리도
    // 난다). componentOverlapBegan의 sweepResult는 sweep으로 생긴 겹침이면 그 hit(fromSweep 참),
    // 아니면 상대 컴포넌트·Actor만 채운 hit다. 리플렉션 바인딩은 저장한다.
    //
    // 사용 예:
    //   (void)trigger.componentOverlapBegan.TryAddLambda(
    //       [](WeakObjectRef<PrimitiveComponent> self, WeakObjectRef<Actor> otherActor,
    //          WeakObjectRef<PrimitiveComponent> otherComponent, bool fromSweep,
    //          const HitResult& sweep) noexcept { ... });
    //
    // Actor·컴포넌트 인자는 WeakObjectRef다(Sparks가 객체 인자로 받는다 — SparksBinding B14).
    ROCKS_PROPERTY(Category = "Collision",
                   Params = "hitComponent,otherActor,otherComponent,normalImpulse,hit")
    Event<WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
          WeakObjectRef<PrimitiveComponent>, Vec3d, const HitResult&>
        componentHit;
    ROCKS_PROPERTY(Category = "Collision",
                   Params = "overlappedComponent,otherActor,otherComponent,fromSweep,sweepResult")
    Event<WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
          WeakObjectRef<PrimitiveComponent>, bool, const HitResult&>
        componentOverlapBegan;
    ROCKS_PROPERTY(Category = "Collision", Params = "overlappedComponent,otherActor,otherComponent")
    Event<WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
          WeakObjectRef<PrimitiveComponent>>
        componentOverlapEnded;

    // 접촉 쌍 시작·끝 이벤트다(Rocks 확장 — Docs/Design/PhysicsModule 5.4.1절). 이 컴포넌트의
    // notifyRigidBodyCollision 부분이 다른 컴포넌트와 닿기 시작하면 한 번, 떨어지면(또는 body
    // 파괴·충돌 끔) 한 번이다. 접촉이 이어지는 동안과 잠든 동안은 다시 나지 않는다(componentHit는
    // 스텝마다 난다). 시작 hit는 쌍 첫 접촉이다(componentHit와 같은 값 규칙). 결과 반영에서 깨움
    // 이벤트 뒤·hit 앞에 낸다.
    //
    // 사용 예:
    //   (void)crate.componentContactBegan.TryAddLambda(
    //       [](WeakObjectRef<PrimitiveComponent> self, WeakObjectRef<Actor> otherActor,
    //          WeakObjectRef<PrimitiveComponent> otherComponent, const HitResult& hit) noexcept {
    //           ...   // 처음 닿음
    //       });
    ROCKS_PROPERTY(Category = "Collision",
                   Params = "contactComponent,otherActor,otherComponent,hit")
    Event<WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
          WeakObjectRef<PrimitiveComponent>, const HitResult&>
        componentContactBegan;
    ROCKS_PROPERTY(Category = "Collision", Params = "contactComponent,otherActor,otherComponent")
    Event<WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
          WeakObjectRef<PrimitiveComponent>>
        componentContactEnded;

    // 깨움·잠듦 이벤트다(UE OnComponentWake·OnComponentSleep — 7.1.19절, generateWakeEvents일
    // 때만, 결과 반영 때 컴포넌트 자세 반영 뒤). 뼈 이름 인자는 skeletal(CM7) 때 더한다.
    ROCKS_PROPERTY(Category = "Collision", Params = "wakingComponent")
    Event<WeakObjectRef<PrimitiveComponent>> componentWake;
    ROCKS_PROPERTY(Category = "Collision", Params = "sleepingComponent")
    Event<WeakObjectRef<PrimitiveComponent>> componentSleep;
    // 물리 body를 만들었거나(Created) 지웠다(Destroyed — UE OnComponentPhysicsStateChanged).
    ROCKS_PROPERTY(Category = "Physics", Params = "changedComponent,stateChange")
    Event<WeakObjectRef<PrimitiveComponent>, ComponentPhysicsStateChange>
        componentPhysicsStateChanged;

    // 마우스나 손가락이 화면에서 이 컴포넌트를 누르고, 놓고, 가리키기 시작하고, 그만 가리킬 때의
    // 이벤트다(UE OnClicked·OnReleased·OnBeginCursorOver·OnEndCursorOver와 OnInputTouch* —
    // Docs/Design/TouchInput.ko.md 5.5절). 켜는 설정은 Actor의 같은 이벤트와 같다. 누름·놓음·
    // 들어옴은 Actor 뒤에, 나감은 Actor 앞에 온다. 리플렉션 바인딩은 저장한다.
    ROCKS_PROPERTY(Category = "Input", Params = "touchedComponent,pointer")
    Event<WeakObjectRef<PrimitiveComponent>, const PointerHit&> componentPointerPressed;
    ROCKS_PROPERTY(Category = "Input", Params = "touchedComponent,pointer")
    Event<WeakObjectRef<PrimitiveComponent>, const PointerHit&> componentPointerReleased;
    ROCKS_PROPERTY(Category = "Input", Params = "touchedComponent,pointer")
    Event<WeakObjectRef<PrimitiveComponent>, const PointerHit&> componentPointerEntered;
    ROCKS_PROPERTY(Category = "Input", Params = "touchedComponent,pointer")
    Event<WeakObjectRef<PrimitiveComponent>, const PointerHit&> componentPointerLeft;

    // 시뮬레이션 접촉 hit 하나를 발행한다(UE AActor::DispatchPhysicsCollisionHit — PhysicsModule
    // 7.1.12절, Physics의 PhysicsResults만 부른다). hit.myComponent나 그 소유 Actor가 사라졌거나
    // 파괴 대기면 하지 않는다. 소유 Actor의 OnHit(myComponent, otherActor, otherComponent,
    // selfMoved 참, normalImpulse, hit)다.
    static void DispatchPhysicsHit(World& world, const PhysicsContactHit& hit) noexcept;

    // 접촉 쌍 시작·끝 하나를 발행한다(PhysicsModule 5.4.1절 — Physics의 PhysicsResults만 부른다).
    // change.contact.myComponent나 그 소유 Actor가 사라졌거나 파괴 대기면 하지 않는다.
    static void DispatchPhysicsContactChange(World& world,
                                             const PhysicsContactChange& change) noexcept;

    // 실효 충돌 값이다(CollisionData 5절 ResolveCollision — World의 profile 표, 이름은
    // CollisionProfileName). 소유 Actor의 충돌 표지가 꺼져 있으면 collisionEnabled가
    // NoCollision이다(UE GetCollisionEnabled — Docs/Design/WorldSettings 3.4.1절).
    // 질의·overlap·body 필터가 이 값을 쓴다. profileName은 World 표가 살아 있는 동안 유효하다.
    // 오류: World 장부 밖 객체(HasWorld 거짓 — InvalidArgument).
    Result<ResolvedCollision> TryResolveCollision() const noexcept;

    // 컴포넌트 자기 충돌 값이다(Actor 표지를 섞지 않음 — UE
    // BodyInstance.GetCollisionEnabled(false)). body를 만들지·weld할지와 편집 표시가 이 값을 쓴다.
    // 오류는 TryResolveCollision과 같다.
    Result<ResolvedCollision> ResolveOwnCollision() const noexcept;

    // 실효 충돌 값이 NoCollision이 아닌지다(UE UPrimitiveComponent::IsCollisionEnabled — 해석
    // 실패도 거짓).
    bool IsCollisionEnabled() const noexcept override;

    // 아래 넷은 profile 이름을 "Custom"으로 바꾸고 실효 값(바꾼 칸 포함)을 body 사용자 지정 칸에
    // 옮긴다(UE SetCollisionEnabled·SetCollisionObjectType·SetCollisionResponseToChannel·
    // SetCollisionResponseToAllChannels → InvalidateCollisionProfileName). Enabled·응답은 값이
    // 같으면 아무것도 바꾸지 않고, object type은 UE처럼 같은 값이어도 바꾼다. customResponses는
    // 실효 값의 차이 칸으로 다시 쓰므로 표에 아직 없는 채널 이름의 칸은 사라진다(UE
    // UpdateResponseContainerFromArray와 같다). 오류: World 장부 밖 객체·범위 밖
    // enum(InvalidArgument), 할당 실패(값 유지).
    //
    // 사용 예:
    //   primitive.SetCollisionResponseToChannel(CollisionChannel::Pawn,
    //   CollisionResponse::Overlap);
    //   // CollisionProfileName() == "Custom", 나머지 칸은 직전 profile 값 그대로
    Result<void> SetCollisionEnabled(CollisionEnabled enabled) noexcept;
    Result<void> SetCollisionObjectType(CollisionChannel channel) noexcept;
    Result<void> SetCollisionResponseToChannel(CollisionChannel channel,
                                               CollisionResponse response) noexcept;
    Result<void> SetCollisionResponseToAllChannels(CollisionResponse response) noexcept;

    // 클래스 기본 profile 이름이다(UE 생성자의 SetCollisionProfileName — Primitive "BlockAll").
    virtual StringView DefaultCollisionProfileName() const noexcept {
        return StringView(PrimitiveCollisionProfileName);
    }

protected:
    // 재생성 뒤 native handle 옮기기(ScriptRuntime 31장 32.65절 c5d2-D2 표).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // 물리·내비게이션 필드의 Apply다(효과를 미룬다 — Docs/Design/EngineRuntime 24.3.10절).
    void OnPhysicsFieldAssigned() noexcept;
    void OnNavigationFieldAssigned() noexcept;
    void ApplyEditEffects(uint16 effects) noexcept override;
    // 편집된 물리 값으로 body를 다시 만들고 겹침과 내비게이션을 맞춘다. 등록 전이면 하지 않는다.
    void RebuildEditedBody() noexcept;

    // 실효 충돌 값이 body 자기 값인지다(profile이 Custom이거나 표에 없다). 거짓이면 채널과 응답을
    // 편집할 수 없다.
    virtual bool UsesOwnCollision() const noexcept;
    // 편집 뒤 body 자기 값을 실효 출처에 맞추고 통지한다. 기반은 표에 있는 profile의 값을 옮긴다.
    // body는 바꾸지 않는다(편집 효과가 다시 만든다).
    virtual Result<void> AlignOwnCollision() noexcept;
    // 에셋 기본 충돌 값을 자기 값에 옮기고 통지한다. body는 바꾸지 않는다. 오류:
    // UseExternalCollision과 같다.
    Result<void> CopyExternalCollision(const BodyCollisionDefaults& defaults) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    bool CanEditField(const EditQuery& query) const noexcept override;
    Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
    // 파생이 충돌 출처를 함께 바꿀 때 쓴다: 충돌 값 필드 둘을 함께 바뀌는 필드로 더하고, field가
    // profile 이름인지 본다.
    static Result<void> AddCollisionFields(EditCompanions& out) noexcept;
    static bool IsCollisionProfileField(Guid field) noexcept;
    static Guid BodySettingsField() noexcept;
#endif

    // 바뀌면 대입하고 Render 다시 보내기를 표시한다(setter가 없는 파생 필드용).
    template <typename T>
    void Change(T& field, const T& value) noexcept {
        if (!(field == value)) {
            field = value;
            MarkRenderStateDirtyIfPresent();
        }
    }

    // 파생 생성자가 기본값을 바꾼다(UE 파생 생성자처럼 — Shape castDynamicShadow 등).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "minDrawDistance", Edit, Advanced, Category = "LOD", Min = 0,
                   Units = "Centimeters", Help = "Distance below which the primitive is not drawn.")
    float minDrawDistance_ = 0.0f;
    ROCKS_SETTER(AssignMinDrawDistance, minDrawDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "desiredMaxDrawDistance", Edit, Advanced, Category = "LOD", Min = 0,
                   Units = "Centimeters",
                   Help = "Distance beyond which the primitive is not drawn. Zero means no limit.")
    float desiredMaxDrawDistance_ = 0.0f;
    ROCKS_SETTER(AssignDesiredMaxDrawDistance, desiredMaxDrawDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "neverDistanceCull", Edit, Advanced, Category = "LOD",
                   Help = "Ignore distance culling, including cull distance volumes.")
    bool neverDistanceCull_ = false;
    ROCKS_SETTER(AssignNeverDistanceCull, neverDistanceCull_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "allowCullDistanceVolume", Edit, Advanced, Category = "LOD",
                   Help = "Let cull distance volumes set the draw distance.")
    bool allowCullDistanceVolume_ = true;
    ROCKS_SETTER(AssignAllowCullDistanceVolume, allowCullDistanceVolume_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "castShadow",
                   Edit, Category = "Lighting", Help = "Whether the primitive casts shadows.")
    bool castShadow_ = false;
    ROCKS_SETTER(AssignCastShadow, castShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castDynamicShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Dynamic Shadow",
                   Help = "Cast shadows from movable lights.")
    bool castDynamicShadow_ = true;
    ROCKS_SETTER(AssignCastDynamicShadow, castDynamicShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castStaticShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Static Shadow",
                   Help = "Cast shadows into baked lighting.")
    bool castStaticShadow_ = true;
    ROCKS_SETTER(AssignCastStaticShadow, castStaticShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castContactShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Contact Shadow",
                   Help = "Cast screen-space contact shadows.")
    bool castContactShadow_ = true;
    ROCKS_SETTER(AssignCastContactShadow, castContactShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castFarShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Far Shadow",
                   Help = "Cast shadows in the far cascades of directional lights.")
    bool castFarShadow_ = false;
    ROCKS_SETTER(AssignCastFarShadow, castFarShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castInsetShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow && !selfShadowOnly", DisplayName = "Dynamic Inset Shadow",
                   Help = "Use a per-object shadow for higher shadow resolution.")
    bool castInsetShadow_ = false;
    ROCKS_SETTER(AssignCastInsetShadow, castInsetShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castHiddenShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Hidden Shadow",
                   Help = "Cast shadows even when the primitive is hidden.")
    bool castHiddenShadow_ = false;
    ROCKS_SETTER(AssignCastHiddenShadow, castHiddenShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castCinematicShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow && mobility == ComponentMobility::Movable",
                   Help = "Cast shadows only from lights that allow cinematic shadows.")
    bool castCinematicShadow_ = false;
    ROCKS_SETTER(AssignCastCinematicShadow, castCinematicShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castShadowAsTwoSided", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Shadow Two Sided",
                   Help = "Cast shadows from both faces of each triangle.")
    bool castShadowAsTwoSided_ = false;
    ROCKS_SETTER(AssignCastShadowAsTwoSided, castShadowAsTwoSided_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "shadowCacheBehavior", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow",
                   Help = "What makes virtual shadows redraw this primitive. Rigid ignores world "
                          "position offset and skinning, and Static also ignores movement.")
    rocks::ShadowCacheBehavior shadowCacheBehavior_ = rocks::ShadowCacheBehavior::Auto;
    ROCKS_SETTER(AssignShadowCacheBehavior, shadowCacheBehavior_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "selfShadowOnly", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", Help = "Shadow only the primitive itself.")
    bool selfShadowOnly_ = false;
    ROCKS_SETTER(AssignSelfShadowOnly, selfShadowOnly_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castVolumetricTranslucentShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Volumetric Translucent Shadow",
                   Help = "Cast shadows from translucent materials using volume lighting.")
    bool castVolumetricTranslucentShadow_ = false;
    ROCKS_SETTER(AssignCastVolumetricTranslucentShadow, castVolumetricTranslucentShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "receiveMobileCsmShadows", Edit, Advanced, Category = "Mobile",
                   DisplayName = "Receive CSM Shadows",
                   Help = "Receive cascaded shadows from the directional light on mobile.")
    bool receiveMobileCsmShadows_ = true;
    ROCKS_SETTER(AssignReceiveMobileCsmShadows, receiveMobileCsmShadows_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "singleSampleShadowFromStationaryLights", Edit, Advanced,
                   Category = "Lighting", EnableIf = "mobility != ComponentMobility::Static",
                   Help = "Use a single shadow sample per primitive for stationary lights.")
    bool singleSampleShadowFromStationaryLights_ = false;
    ROCKS_SETTER(AssignSingleSampleShadowFromStationaryLights,
                 singleSampleShadowFromStationaryLights_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "affectDynamicIndirectLighting", Edit, Advanced, Category = "Lighting",
                   Help = "Contribute to dynamic indirect lighting.")
    bool affectDynamicIndirectLighting_ = true;
    ROCKS_SETTER(AssignAffectDynamicIndirectLighting, affectDynamicIndirectLighting_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "affectIndirectLightingWhileHidden", Edit, Advanced,
                   Category = "Lighting", EnableIf = "affectDynamicIndirectLighting",
                   DisplayName = "Affect Indirect Lighting While Hidden",
                   Help = "Keep contributing to indirect lighting while hidden.")
    bool affectIndirectLightingWhileHidden_ = false;
    ROCKS_SETTER(AssignAffectIndirectLightingWhileHidden, affectIndirectLightingWhileHidden_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "emissiveLightSource", Edit, Advanced, Category = "Lighting",
                   DisplayName = "Emissive Light Source",
                   Help = "Treat the emissive surface as a light source: indirect lighting keeps "
                          "it even when it is small or far away.")
    bool emissiveLightSource_ = false;
    ROCKS_SETTER(AssignEmissiveLightSource, emissiveLightSource_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "affectDistanceFieldLighting", Edit, Advanced, Category = "Lighting",
                   Help = "Contribute to distance field lighting and shadows.")
    bool affectDistanceFieldLighting_ = true;
    ROCKS_SETTER(AssignAffectDistanceFieldLighting, affectDistanceFieldLighting_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "receivesDecals", Edit, Advanced, Category = "Rendering")
    bool receivesDecals_ = true;
    ROCKS_SETTER(AssignReceivesDecals, receivesDecals_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "renderInMainPass", Edit, Advanced, Category = "Rendering",
                   Help = "Draw the primitive in the main pass.")
    bool renderInMainPass_ = true;
    ROCKS_SETTER(AssignRenderInMainPass, renderInMainPass_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "renderInDepthPass", Edit, Advanced, Category = "Rendering",
                   EnableIf = "!renderInMainPass",
                   Help = "Draw the primitive in the depth pass when it is not in the main pass.")
    bool renderInDepthPass_ = true;
    ROCKS_SETTER(AssignRenderInDepthPass, renderInDepthPass_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "visibleInReflectionCaptures", Edit, Advanced, Category = "Rendering")
    bool visibleInReflectionCaptures_ = true;
    ROCKS_SETTER(AssignVisibleInReflectionCaptures, visibleInReflectionCaptures_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "visibleInRealTimeSkyCaptures", Edit, Advanced, Category = "Rendering")
    bool visibleInRealTimeSkyCaptures_ = true;
    ROCKS_SETTER(AssignVisibleInRealTimeSkyCaptures, visibleInRealTimeSkyCaptures_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "visibleInRayTracing", Edit, Advanced, Category = "Rendering",
                   Help = "Visible in ray tracing effects. Turning it off removes the primitive "
                          "from ray traced reflections, shadows and indirect lighting and from "
                          "path tracing.")
    bool visibleInRayTracing_ = true;
    ROCKS_SETTER(AssignVisibleInRayTracing, visibleInRayTracing_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "visibleInSceneCaptureOnly", Edit, Advanced, Category = "Rendering",
                   Help = "Visible only in scene captures.")
    bool visibleInSceneCaptureOnly_ = false;
    ROCKS_SETTER(AssignVisibleInSceneCaptureOnly, visibleInSceneCaptureOnly_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "hiddenInSceneCapture", Edit, Advanced, Category = "Rendering",
                   Help = "Not drawn in scene captures.")
    bool hiddenInSceneCapture_ = false;
    ROCKS_SETTER(AssignHiddenInSceneCapture, hiddenInSceneCapture_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "ownerNoSee",
                   Edit, Advanced, Category = "Rendering",
                   Help = "Hide the primitive from the view of its owner.")
    bool ownerNoSee_ = false;
    ROCKS_SETTER(AssignOwnerNoSee, ownerNoSee_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "onlyOwnerSee",
                   Edit, Advanced, Category = "Rendering",
                   Help = "Show the primitive only in the view of its owner.")
    bool onlyOwnerSee_ = false;
    ROCKS_SETTER(AssignOnlyOwnerSee, onlyOwnerSee_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "holdout",
                   Edit, Advanced, Category = "Rendering",
                   Help = "Render as a holdout that cuts out the image alpha.")
    bool holdout_ = false;
    ROCKS_SETTER(AssignHoldout, holdout_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "treatAsBackgroundForOcclusion", Edit, Advanced, Category = "Rendering",
                   Help = "Treat the primitive as background when testing occlusion.")
    bool treatAsBackgroundForOcclusion_ = false;
    ROCKS_SETTER(AssignTreatAsBackgroundForOcclusion, treatAsBackgroundForOcclusion_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "useAsOccluder", Edit, Advanced, Category = "Rendering",
                   Help = "Use the primitive to occlude others.")
    bool useAsOccluder_ = false;
    ROCKS_SETTER(AssignUseAsOccluder, useAsOccluder_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "selectable")
    bool selectable_ = true;
    ROCKS_SETTER(AssignSelectable, selectable_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "renderCustomDepth", Edit, Advanced, Category = "Rendering",
                   DisplayName = "Render CustomDepth Pass",
                   Help = "Draw the primitive into the custom depth buffer.")
    bool renderCustomDepth_ = false;
    ROCKS_SETTER(AssignRenderCustomDepth, renderCustomDepth_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "customDepthStencilValue", Edit, Advanced, Category = "Rendering",
                   EnableIf = "renderCustomDepth", Min = 0, Max = 255,
                   DisplayName = "CustomDepth Stencil Value",
                   Help = "Stencil value written with custom depth.")
    int32 customDepthStencilValue_ = 0;
    ROCKS_SETTER(AssignCustomDepthStencilValue, customDepthStencilValue_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "customDepthStencilWriteMask", Edit, Advanced, Category = "Rendering",
                   EnableIf = "renderCustomDepth", Help = "Stencil bits written with custom depth.")
    RendererStencilMask customDepthStencilWriteMask_ = RendererStencilMask::Default;
    ROCKS_SETTER(AssignCustomDepthStencilWriteMask, customDepthStencilWriteMask_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCustomPrimitiveDataAssigned",
                   Name = "customPrimitiveData", Edit, Advanced, Category = "Rendering",
                   MaxElements = 36, DisplayName = "Custom Primitive Data Defaults",
                   Help = "Values that material parameters using custom primitive data read by "
                          "index.")
    Array<float> customPrimitiveData_;
    ROCKS_SETTER(AssignCustomPrimitiveData, customPrimitiveData_)
    // 실행 중에 정한 값이다(hasCustomPrimitiveDataOverride_가 참일 때만 뜻이 있다 — 저장하지
    // 않는다).
    ROCKS_NATIVE() Array<float> customPrimitiveDataOverride_;
    ROCKS_NATIVE() bool hasCustomPrimitiveDataOverride_ = false;
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "virtualTextures", Edit, Category = "Virtual Texture", MaxElements = 8,
                   DisplayName = "Draw In Virtual Textures",
                   Help = "Runtime virtual textures the primitive draws into. A volume that uses "
                          "the same asset and covers the primitive is needed.")
    Array<SoftObjectRef<Object>> virtualTextures_;
    ROCKS_SETTER(AssignVirtualTextures, virtualTextures_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "virtualTextureLodBias", Edit, Advanced, Category = "Virtual Texture",
                   Min = -7, Max = 8, DisplayName = "Virtual Texture LOD Bias",
                   Help = "Added to the mesh LOD when drawing into virtual textures. Higher values "
                          "use coarser LODs.")
    int32 virtualTextureLodBias_ = 0;
    ROCKS_SETTER(AssignVirtualTextureLodBias, virtualTextureLodBias_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "virtualTextureCullMips", Edit, Advanced, Category = "Virtual Texture",
                   Min = 0, Max = 7, DisplayName = "Virtual Texture Skip Mips",
                   Help = "Number of the lowest detail mips the primitive is not drawn into.")
    int32 virtualTextureCullMips_ = 0;
    ROCKS_SETTER(AssignVirtualTextureCullMips, virtualTextureCullMips_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "virtualTextureMinCoverage", Edit, Advanced, Category = "Virtual Texture",
                   Min = 0, Max = 7,
                   Help = "Skips drawing when the primitive covers fewer texels than 2 to this "
                          "power in a virtual texture page.")
    int32 virtualTextureMinCoverage_ = 0;
    ROCKS_SETTER(AssignVirtualTextureMinCoverage, virtualTextureMinCoverage_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "virtualTextureMainPass", Edit, Category = "Virtual Texture",
                   DisplayName = "Draw In Main Pass",
                   Help = "Whether a primitive that draws into virtual textures is also drawn in "
                          "the main pass.")
    rocks::VirtualTextureMainPass virtualTextureMainPass_ =
        rocks::VirtualTextureMainPass::FromVirtualTexture;
    ROCKS_SETTER(AssignVirtualTextureMainPass, virtualTextureMainPass_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "translucencySortPriority", Edit, Advanced, Category = "Rendering",
                   Help = "Sort order among translucent primitives. Higher values draw later.")
    int32 translucencySortPriority_ = 0;
    ROCKS_SETTER(AssignTranslucencySortPriority, translucencySortPriority_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "translucencySortDistanceOffset", Edit, Advanced, Category = "Rendering",
                   Units = "Centimeters",
                   Help = "Offset added to the camera distance used to sort translucency.")
    float translucencySortDistanceOffset_ = 0.0f;
    ROCKS_SETTER(AssignTranslucencySortDistanceOffset, translucencySortDistanceOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "lightingChannels", Edit, Advanced, Category = "Lighting",
                   Help = "Lighting channels that affect the primitive.")
    rocks::LightingChannels lightingChannels_;
    ROCKS_SETTER(AssignLightingChannels, lightingChannels_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "lightmapType",
                   Edit, Advanced, Category = "Lighting",
                   Help = "How the primitive receives precomputed lighting.")
    rocks::LightmapType lightmapType_ = rocks::LightmapType::Default;
    ROCKS_SETTER(AssignLightmapType, lightmapType_)
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, ReadOnly, Name = "lightBakeSettings", Edit, Advanced,
                   Category = "Lighting",
                   EnableIf = "mobility != ComponentMobility::Movable || lightmapType == "
                              "LightmapType::ForceSurface",
                   Help = "Settings of the light bake.")
    LightBakePrimitiveSettings lightBakeSettings_;
    ROCKS_SETTER(AssignLightBakeSettings, lightBakeSettings_)
    ROCKS_PROPERTY(EditorOnly, ReadOnly, Name = "includeInHlod", Edit, Category = "HLOD",
                   DisplayName = "Include Component in HLOD",
                   Help = "Shows a simplified version of the component while its streaming cell is "
                          "not loaded.")
    bool includeInHlod_ = true;
    ROCKS_SETTER(AssignIncludeInHlod, includeInHlod_)
    ROCKS_PROPERTY(EditorOnly, ReadOnly, Name = "hlodBatching", Edit, Advanced, Category = "HLOD",
                   DisplayName = "HLOD Batching", EnableIf = "includeInHlod",
                   Help = "Keeps the shape of the component in HLOD layers that would simplify or "
                          "wrap it.")
    rocks::HlodBatching hlodBatching_ = rocks::HlodBatching::None;
    ROCKS_SETTER(AssignHlodBatching, hlodBatching_)
#endif
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBoundsScaleAssigned", Name = "boundsScale", Edit,
                   Advanced, Category = "Rendering", Min = 0, ExclusiveMin, SliderMin = 1,
                   SliderMax = 10, Help = "Scale applied to the bounds used for culling.")
    float boundsScale_ = 1.0f;
    ROCKS_SETTER(AssignBoundsScale, boundsScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsFieldAssigned",
                   Name = "generateOverlapEvents", Edit, Category = "Collision",
                   Help = "Generate overlap events with other primitives.")
    bool generateOverlapEvents_ = true;
    ROCKS_SETTER(AssignGenerateOverlapEvents, generateOverlapEvents_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsFieldAssigned", Name = "multiBodyOverlap",
                   Edit, Advanced, Category = "Collision",
                   Help = "Report overlaps per physics body instead of once per component.")
    bool multiBodyOverlap_ = false;
    ROCKS_SETTER(AssignMultiBodyOverlap, multiBodyOverlap_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsFieldAssigned",
                   Name = "alwaysCreatePhysicsState", Edit, Advanced, Category = "Collision",
                   Help = "Create the physics state even when collision is disabled.")
    bool alwaysCreatePhysicsState_ = false;
    ROCKS_SETTER(AssignAlwaysCreatePhysicsState, alwaysCreatePhysicsState_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "canCharacterStepUpOn", Edit, Category = "Collision",
                   Help = "Whether characters can step up onto the primitive.")
    rocks::CanBeCharacterBase canCharacterStepUpOn_ = rocks::CanBeCharacterBase::Yes;
    ROCKS_SETTER(AssignCanCharacterStepUpOn, canCharacterStepUpOn_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnNavigationFieldAssigned",
                   Name = "canEverAffectNavigation", Edit, Advanced, Category = "Navigation",
                   Help = "Whether the primitive can ever affect navigation mesh generation.")
    bool canEverAffectNavigation_ = false;
    ROCKS_SETTER(AssignCanEverAffectNavigation, canEverAffectNavigation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnNavigationFieldAssigned",
                   Name = "fillCollisionUnderneathForNavigation", Edit, Category = "Navigation",
                   Help = "Prevent the navigation mesh from being generated under the surface of "
                          "the primitive.")
    bool fillCollisionUnderneathForNavigation_ = false;
    ROCKS_SETTER(AssignFillCollisionUnderneathForNavigation, fillCollisionUnderneathForNavigation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnNavigationFieldAssigned",
                   Name = "navigationGeometryExport", Edit, Advanced, Category = "Navigation",
                   Help = "When the geometry of the primitive is added to the navigation mesh.")
    rocks::NavigationGeometryExport navigationGeometryExport_ =
        rocks::NavigationGeometryExport::WhenCollidable;
    ROCKS_SETTER(AssignNavigationGeometryExport, navigationGeometryExport_)

protected:
    // SetCollisionProfileName이 성공한 뒤 부른다(파생이 profile에 딸린 자기 상태를 고친다 — UE
    // UStaticMeshComponent::SetCollisionProfileName이 bUseDefaultCollision을 끄는 것, EngineRuntime
    // 30.3절). 기본은 아무것도 하지 않는다.
    virtual void OnCollisionProfileNameSet() noexcept {
    }

    // 실행 중 setter가 CustomPrimitiveData()의 값을 바꾼 뒤 부른다(Docs/Design/Renderer 58.7절).
    // 기본은 렌더 상태를 다시 만든다. 값만 보낼 수 있는 파생이 재정의하고, 이것을 부르지 않는다.
    virtual void OnCustomPrimitiveDataChanged() noexcept;

    // customPrimitiveData 편집과 실행 취소의 Apply다. 실행 중 값을 버리고 Render 다시 보내기를
    // 미룬다(EngineRuntime 24.3.10절).
    void OnCustomPrimitiveDataAssigned() noexcept;

    // 실행 중 값을 버린다. Render 다시 보내기는 부르는 쪽이 표시한다.
    void DropCustomPrimitiveDataOverride() noexcept;

    // 등록 때 이름을 해석한다: profile 값이면 body에 옮기고, 표에 없으면 경고를 한 번 남긴다
    // (CollisionProfileMissing — CollisionData 9절 CD2). 파생이 재정의하면 이것을 먼저 부른다.
    Result<void> OnRegister() noexcept override;

    // override 재질 요청을 놓고 받은 값을 지운다(PhysicsModule 7.1.31절 PH7a2). 파생이 재정의하면
    // 이것을 부른다.
    void OnUnregister() noexcept override;

    // override 값이 없을 때의 재질이다(PhysicsModule 7.1.31절 PH7a2 — UE BodySetup PhysMaterial
    // 다음의 기본 재질). 기본은 UE 기본 재질이고 StaticMeshComponent는 메시 물리 재질이다. 값이
    // 바뀌면 파생이 RefreshBodyMaterial을 부른다.
    virtual BodyMaterial FallbackBodyMaterial() const noexcept {
        return BodyMaterial{};
    }

    // 실효 재질(override 값 또는 FallbackBodyMaterial)을 다시 정해 바뀌면 body에 반영한다.
    void RefreshBodyMaterial() noexcept;

    // 실효 재질 값만 다시 정한다(body에 보내지 않는다 — 곧 물리 상태를 다시 만들거나 이미 지운
    // 자리, 다시 만드는 body가 이 값을 쓴다).
    void UpdateBodyMaterialValue() noexcept;

    // 실효 재질을 다시 정해 body에는 접촉 값만 보낸다(PhysicsModule 7.1.32절 PH7b1b — UE
    // UMeshComponent::SetMaterial → UpdatePhysicalMaterials, 질량은 다시 계산하지 않는다).
    // 밀도·질량 거듭제곱은 body에 들어간 값을 두고 다음 물리 상태 재생성 때 새 값이 들어간다.
    void RefreshBodyContactMaterial() noexcept;

    // 삼각형 슬롯별 재질 표를 out 끝에 더한다(PhysicsModule 7.1.32절 PH7b2 — UE
    // GetComplexPhysicalMaterials: body override면 비운다, 아니면 컴포넌트 머티리얼 슬롯마다).
    // body를 만들 때·weld할 때와 재질이 바뀔 때 부른다. 기본은 비움(삼각형이 없거나 슬롯 재질을
    // 모르는 컴포넌트 — 모든 삼각형이 부분 재질). 오류: 할당 실패.
    virtual Result<void> BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept;

    // 슬롯별 물리 재질 마스크 표를 out 끝에 더한다(PhysicsModule 14.8절). 칸의 번호는
    // BuildTriangleMaterials의 표와 같고 마스크가 없는 슬롯은 null이다. 어느 슬롯에도 없으면
    // 비운다. 삼각형 재질 표와 같은 때에 부른다. 기본은 비움이다. 오류: 할당 실패.
    virtual Result<void>
    BuildTriangleMasks(Array<SharedPtr<const TriangleMaterialMask>>& out) const noexcept;

    // 물리 상태가 있거나 원하면 지금 값으로 body를 다시 만들고 풀린 자손을 합친다(편집 뒤 — 실패는
    // Warning SystemStateRecreateFailed).
    void RebuildBody() noexcept;

    // 재질을 기다리느라 만들지 않은 body를 만든다(등록돼 있고 상태가 없으며 이제 원할 때 — 실패는
    // Warning SystemStateRecreateFailed). 만들면 루트로서 자손을 합친다(UE ApplyWeldOnChildren).
    void CreateDeferredBody() noexcept;

    // override 재질을 처음 기다리는지다(받은 값이 없고 요청이 대기 중 — 이때는 body를 만들지
    // 않는다, 7.1.31절). 자기 body를 직접 만드는 파생(SkeletalMeshComponent 래그돌 — 9.5절)이
    // 판정에 쓴다.
    bool IsWaitingForBodyMaterial() const noexcept;

    // 이 충돌 켬으로 물리 상태를 원하는지다(UE ShouldCreatePhysicsState의 충돌 조건 — 9.9.10절):
    // NoCollision이 아니거나 alwaysCreatePhysicsState다. 자기 판정을 가진
    // 파생(SkeletalMeshComponent)도 쓴다.
    bool WantsBodyForCollision(CollisionEnabled enabled) const noexcept {
        return enabled != CollisionEnabled::NoCollision || alwaysCreatePhysicsState_;
    }

    // 물리 시스템 상태(2.3절): World에 장면이 있고 형상이 있으며 실효 충돌 켬이 NoCollision이
    // 아니면(또는 alwaysCreatePhysicsState) body를 만들고, 등록 해제 때 지운다. 다른 종류는 기반
    // 동작이다. 파생이 재정의하면 이것을 부른다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    // 물리 상태가 확정되면 componentPhysicsStateChanged를 낸다(7.1.19절). 파생이 재정의하면 이것을
    // 부른다.
    void OnSystemStateChanged(SystemStateKind kind, bool created) noexcept override;

    // body가 있으면 월드 transform으로 옮긴다(3.3절 — UE OnUpdateTransform → SendPhysicsTransform).
    // scale이 바뀌었으면 장면이 형상을 다시 만든다(7.1.5절). 파생이 재정의하면 이것을 부른다.
    void OnTransformUpdated() noexcept override;

    // 시작할 때 simulatePhysics이고 부모가 있으면 월드 transform을 유지하며 뗀다(UE
    // UPrimitiveComponent::BeginPlay — PhysicsModule 2.3.1절). 파생이 재정의하면 이것을 부른다.
    void OnStart() noexcept override;

    // 파괴될 때 generateOverlapEvents를 끄고 겹침을 모두 끝낸다(알림 있음 — UE
    // OnComponentDestroyed, 7.1.11절). 파생이 재정의하면 이것을 부른다.
    void OnDestroy(EndPlayReason reason) noexcept override;

    // 부모에서 떼기 전 weld를 푼다(UE DetachFromComponent → UnWeldFromParent — 7.1.23절).
    void OnDetachingFromParent() noexcept override;

    // weldSimulatedBodies 부착이면 weld한다(UE AttachToComponent — 7.1.23절).
    void OnAttachedToParent(const AttachmentRules& rules) noexcept override;

    // body의 운동 종류를 다시 정한다. 다시 이쪽이 옮기게 됐고 용접되지 않은 채 붙어 있으면 켤 때와
    // 같이 뗀다. 뼈마다 body를 가진 파생은 따로 재정의한다.
    void OnMovedByServerChanged() noexcept override;
    // 서버와 같게 용접하거나 푼다. 자기나 부모의 body가 아직 없으면 기억했다가 body가 생길 때 한다.
    // 떼면 잊는다.
    void ApplyReceivedWeld(bool welded) noexcept override;
    // 다시 이쪽이 옮긴다. 서버의 용접을 따르던 것을 잊는다. 아직 하지 못한 용접은 남긴다.
    void ReleaseReceivedWeld() noexcept;

    // 소유 Actor 충돌 표지가 바뀌면 body 필터만 갱신한다(UE OnActorEnableCollisionChanged —
    // UpdatePhysicsFilterData). body를 만들거나 지우지 않고 overlap도 갱신하지 않는다(Actor가 한
    // 번). 파생이 재정의하면 이것을 부른다.
    void OnActorEnableCollisionChanged() noexcept override;

    // 형상 값이 바뀐 뒤 파생 setter가 부른다(UE UpdateBodyScale(scale, true) — 7.1.5절). weld면 새
    // 형상으로 다시 weld한다(7.1.23절). body가
    // 있으면 BuildBodyGeometry의 새 값으로 형상을 바꾼다. 실패하면 이전 형상을 두고 Warning
    // BodyShapeUpdateFailed다. 그다음 overlap을 갱신한다(UE 형상 setter의 bUpdateOverlaps —
    // 7.1.11절). 이전 형상을 둔 채 끝났으면 false다.
    bool UpdateBodyGeometry() noexcept;

    // UpdateBodyGeometry와 같되, 원소가 생기거나 모두 없어지는 변경까지 맞춘다: 물리 상태가 새로
    // 필요하면 만들고(weld할 자손도 다시 합친다) 필요 없어지면 지운다. 등록 전이면 아무것도 하지
    // 않는다. body를 만들지 못했거나 이전 형상을 두었으면 false다(원인은 Warning으로 남는다).
    //
    // 사용 예(실행 중에 원소 수가 바뀌는 파생):
    //   convexes_.Clear();
    //   (void)RefreshBodyGeometry();
    bool RefreshBodyGeometry() noexcept;

    // bodySettings.simulatePhysics 값만 바꾼다(떼기·body 변경 없음 — SetSimulatePhysics를
    // 재정의하는 파생이 쓴다, PhysicsModule 9.5절 PH9d2).
    void SetSimulatePhysicsValue(bool simulate) noexcept;

    // bodySettings.enableGravity 값만 바꾼다(body 변경 없음 — SetEnableGravity를 재정의하는 파생이
    // 쓴다, PhysicsModule 9.5절 PH9d3a).
    void SetEnableGravityValue(bool enable) noexcept;

    // bodySettings.notifyRigidBodyCollision 값만 바꾼다(body 변경 없음 —
    // SetNotifyRigidBodyCollision을 재정의하는 파생이 쓴다, PhysicsModule 9.5절 PH9d3b).
    void SetNotifyRigidBodyCollisionValue(bool notify) noexcept;

    // 충돌 값이 바뀌었고 NoCollision 경계도 weld도 아닐 때 body 필터를 장면에 넣는다(UE
    // OnComponentCollisionSettingsChanged → UpdatePhysicsFilterData — 2.3.1절). 기본은 자기 body다.
    // 여러 body를 가진 파생은 모든 body를 바꾼다(PhysicsModule 9.5절 PH9d3b).
    virtual void PushBodyCollision() noexcept;

    // body가 있으면 삼각형 슬롯별 재질 표와 마스크 표를 장면에 보낸다(할당 실패는 Warning).
    // RefreshBodyMaterial·RefreshBodyContactMaterial이 슬롯 0 재질과 상관없이 부른다(슬롯 0이 아닌
    // 슬롯만 바뀌어도). 기본은 자기 body(weld면 루트 body)다. 여러 body가 같은 표를 쓰는 파생이
    // 모든 body에 보낸다(InstancedStaticMeshComponent — EngineRuntime 43.10절 ERD166).
    virtual void PushTriangleMaterials() noexcept;

    // RefreshBodyMaterial이 실효 재질을 정해 자기 body에 넣은 뒤 부른다(override 설정·로드·해제가
    // 모두 지난다). 기본은 무동작이다. 여러 body를 가진 파생이 모든 body 재질을 바꾼다(UE
    // USkeletalMeshComponent::SetPhysMaterialOverride → UpdatePhysicalMaterials — 9.5절 PH9d3b).
    virtual void OnBodyMaterialRefreshed() noexcept {
    }

    // RefreshBodyContactMaterial이 실효 재질이 바뀌어 값을 고친 뒤(자기 body에 보내기 전) 부른다
    // (머티리얼 슬롯 변경 — 7.1.32절 PH7b1b). 기본은 무동작이다. 여러 body를 가진 파생이 실효
    // 재질을 따르는 body에 접촉 값을 넣는다(SkeletalMeshComponent — PhysicsModule 9.9.12절
    // PH9e13a).
    virtual void OnBodyContactMaterialRefreshed() noexcept {
    }

    // weld 루트 찾기(WeldToImplementation)가 이 컴포넌트에서 멈추는지다(UE GetRootWelded의
    // GetBodyInstance(socket) 판정 — PhysicsModule 9.5절 PH9d3c). socket은 아래 컴포넌트가 이
    // 컴포넌트에 붙은 socket이다. 멈추면 boneBody에 socket 자리 body(없으면 빈 handle)를,
    // boneSimulating에 그 body가 시뮬레이션 중인지(UE IsSimulatingPhysics(bone))를 쓰고, 찾기는
    // weld하지 않는다. 기본은 거짓이다(자기 body가 없거나 weld면 지나친다). 뼈마다 body를 가진
    // 파생(SkeletalMeshComponent)이 재정의한다.
    virtual bool StopsWeldRootSearch(StringView socket, PhysicsBodyHandle& boneBody,
                                     bool& boneSimulating) const noexcept {
        (void)socket;
        (void)boneBody;
        (void)boneSimulating;
        return false;
    }

    // weld 상대 transform을 잴 루트 body의 월드 transform이다(UE FBodyInstance::Weld의
    // GetUnrealWorldTransform + Scale3D — PhysicsModule 9.9.7절 PH9e8a). body는 이 컴포넌트에서
    // 찾은 weld body(StopsWeldRootSearch의 boneBody 또는 자기 body)다. 기본은 컴포넌트
    // transform(BodyWorldTransform)이다. 뼈마다 body를 가진 파생(SkeletalMeshComponent)은 그 뼈
    // body의 장면 자세와 생성 scale을 돌려준다.
    virtual Transform WeldTargetWorldTransform(PhysicsBodyHandle body) const noexcept {
        (void)body;
        return BodyWorldTransform();
    }

    // 이 컴포넌트가 가진 body의 실행 값이다(weld 자식 API가 weld body 값을 쓸 때 — UE WeldParent
    // BodyInstance, PhysicsModule 9.9.7절 PH9e8b). 기본은 자기 body면 bodySettings, 아니면
    // null이다. 뼈마다 body를 가진 파생(SkeletalMeshComponent)은 그 뼈 body 실행 값을 돌려준다.
    virtual BodySettings* WeldBodySettings(PhysicsBodyHandle body) noexcept {
        return !body.IsNull() && body == bodyHandle_ ? &bodySettings_ : nullptr;
    }

    // 서버가 옮기는 동안 이 component가 가진 body의 시뮬레이션도 멈추는지다. 뼈마다 body를 가진
    // 파생은 루트일 때만 멈춘다(SceneComponent::IsRootMovedByServer).
    virtual bool ServerHoldsBodies() const noexcept {
        return IsMovedByServer();
    }

    virtual const BodySettings* WeldBodySettings(PhysicsBodyHandle body) const noexcept {
        return !body.IsNull() && body == bodyHandle_ ? &bodySettings_ : nullptr;
    }

    // 내 body(뼈마다 body를 가진 파생이면 그 뼈 body들)에 weld된 자손을 모두 푼다(상태 파괴 — body
    // 없는 중간 컴포넌트를 거친 자손 포함). 풀린 자손은 자기 body를 다시 만든다. skeletal은 래그돌
    // body를 지우기 전에 부른다(UE UnWeldChildren → TermArticulated — 9.9.7절).
    void UnWeldFromThis() noexcept;

    // 이 컴포넌트가 부모 쪽 루트 body에 weld해도 되는지다(PhysicsModule 9.9.1절 PH9e2b2).
    // WeldToImplementation(자동 weld·WeldTo·부착 weld가 모두 지난다)이 weld 조건(시뮬레이션·충돌
    // 켬)을 확인한 뒤 루트를 찾기 전에 부른다. 거짓이면 weld하지 않고 자기 body로 남는다(거부
    // 진단은 재정의가 남긴다). 기본은 참이다. per-poly SkeletalMeshComponent가 재정의한다.
    virtual bool AllowsWeldToParent() noexcept {
        return true;
    }

    // 자기 body와 컴포넌트 transform이 서로 따르는지다(PhysicsModule 9.9.1절 PH9e2b2). 거짓이면
    // OnTransformUpdated가 자기 body를 옮기지 않고(UE SkipPhysicsUpdate — 파생이 따로 옮긴다),
    // ApplyPhysicsTransform이 body 결과를 컴포넌트에 쓰지 않는다(UE SyncComponentToRBPhysics의
    // GetBodyInstance가 null). 기본은 참이다. per-poly SkeletalMeshComponent가 재정의한다.
    virtual bool CouplesTransformWithBody() const noexcept {
        return true;
    }

    // 잘못된 body 값을 경고한다(InvalidBodyValue — 7.1.18절).
    void WarnInvalidBodyValue(const char* property) const noexcept;

    // 결과 반영(ApplyPhysicsTransform)이나 skipPhysicsMove 이동 안인지다. 참이면 transform 변경을
    // body로 되돌려 보내지 않는다(UE EUpdateTransformFlags::SkipPhysicsUpdate).
    bool IsApplyingPhysicsResult() const noexcept {
        return applyingPhysicsResult_;
    }

    // MoveComponent가 참을 돌려줄 때(움직임 없는 이동의 참 포함 — UE MoveComponentImpl 반환 값)
    // 끝에서 부른다. teleport는 그 이동의 방식이다. 기본은 무동작이다(SkeletalMeshComponent
    // 순간이동 통지 — PhysicsModule 9.5절 10).
    virtual void OnMoveCompleted(TeleportMode teleport) noexcept {
        (void)teleport;
    }

    // 컴포넌트 단위 body API(힘·속도·깨움·질량·body 값 setter·getter)가 쓰는 body와 그 값이다(UE
    // GetBodyInstance() — PhysicsModule 9.5절 8). weld 전달은 이 앞에서 한다. 기본은 자기 body와
    // 영속 bodySettings다. 여러 body를 가진 파생은 루트 body와 그 실행 값을 돌려주고, body가 없으면
    // 빈 handle·null이다(null이면 setter는 무동작, getter는 0·거짓).
    virtual PhysicsBodyHandle RootPhysicsBody() const noexcept {
        return bodyHandle_;
    }

    virtual BodySettings* RootBodySettings() noexcept {
        return &bodySettings_;
    }

    virtual const BodySettings* RootBodySettings() const noexcept {
        return &bodySettings_;
    }

    // 기다리던 형상을 apply가 넣는다. IsNavigationGeometryPending을 재정의한 클래스가 형상이 왔을
    // 때 부른다. 형상 때문에 나가는 navigation 통지는 모두 apply 안에서 나가야 한다.
    //
    // 사용 예:
    //   ArriveNavigationGeometry([&]() noexcept { OnLoadedMeshChanged(); });
    template <class Apply>
    void ArriveNavigationGeometry(Apply&& apply) noexcept {
        navigationGeometryArriving_ = true;
        apply();
        navigationGeometryArriving_ = false;
    }

private:
    // 재질 값을 실효 값으로 두고 body가 있으면 장면에 반영한다(weld면 루트 body의 이 부분).
    void ApplyBodyMaterial(const BodyMaterial& material) noexcept;
    // override 재질을 해석 접점에 요청한다(override가 없으면 무동작, 접점이 없거나 요청이 실패하면
    // Warning PhysMaterialUnresolved). 놓기는 World 연결로 판단한다(OnUnregister에서도 부른다).
    void RequestOverrideMaterial() noexcept;
    void ReleaseOverrideMaterial() noexcept;
    // 접점이 override 요청을 기다리는지다(등록 표지를 보지 않는다 — 등록 중 body 생성 판정이
    // 쓴다, 등록 해제가 요청을 놓는다).
    bool OverrideRequestPending() const noexcept;

    // weld(7.1.23절)다. WeldToImplementation은 UE 같은 이름(부모가 지금 부모일 때 루트를 찾아 합침
    // — 합쳤으면 참). WeldInto는 root(그 body·월드 transform)에 바로 합친다(자기 body를 지움).
    // 실패하면 Warning WeldFailed와 자기 body를 다시 만든다. UnWeldInternal은 recreateBody면 자기
    // body를 만든다(상태 파괴 중에는 거짓).
    bool WeldToImplementation(ObjectHandle parent, bool weldSimulatedChild,
                              bool weldToKinematicParent) noexcept;
    bool WeldInto(ObjectHandle root, PhysicsBodyHandle rootBody,
                  const Transform& rootWorld) noexcept;
    void UnWeldInternal(bool recreateBody) noexcept;
    // 지금 루트에 지금 형상·자리로 다시 합친다(UE SetWeldedBodyTransform — 7.1.23절).
    void ReweldToRoot() noexcept;
    // 자기 body가 있고 Dynamic이면 weld됐거나 autoWeld인 자식을 따라 물리 충돌이 있는 자손을 합친다
    // (UE ApplyWeldOnChildren — 대상을 먼저 모은다).
    void ApplyWeldOnChildren() noexcept;
    // body를 다시 만든 뒤 풀렸던 자손을 합친다(자기가 weld 부분이면 그 루트가 합친다).
    void WeldChildrenAfterRecreate() noexcept;
    // 용접할 때 Dynamic으로 칠 루트인지다. 서버가 위치를 정하는 루트의 body는 이쪽에서만
    // Kinematic이므로 설정값으로 본다. 그래야 용접된 모양이 서버와 같고, 다시 이쪽이 옮길 때 body의
    // 운동 종류만 바꾸면 된다.
    bool WeldsLikeDynamic() const noexcept;
    // 자기 body의 운동 종류를 지금 설정과 상태에 맞춘다. 용접됐거나 Static이면 하지 않는다.
    void RefreshBodyMotion() noexcept;
    // 서버의 용접을 기다리는 자손을 합친다. body가 생긴 뒤에 부른다.
    void WeldReceivedDescendants() noexcept;
    static void WeldReceivedBelow(World& world, ObjectHandle node) noexcept;
    // weld됐거나 autoWeld인 자식을 따라 내려가며 targets 끝에 더한다(UE GetWeldedBodies(…, true)).
    void CollectWeldTargets(Array<ObjectHandle>& targets) noexcept;
    // 자기 body를 다시 만들어도 되는지다(등록·물리 상태 있음, 파괴 대기·World 정리 아님).
    bool CanRecreateBody() const noexcept;
    // weld가 아니고 body가 없으면 자기 body를 만든다(실패는 Warning WeldFailed).
    void EnsureOwnBody() noexcept;
    // 자기 body를 만든다(CreateSystemState의 body 몫).
    Result<void> CreateOwnBody() noexcept;
    // weld면 루트 컴포넌트로 call(PrimitiveComponent&)을 부르고 참이다(루트를 빌리지 못하면 call
    // 없이 참). weld가 아니면 거짓이다.
    template <class Call>
    bool ForwardToWeldRoot(Call&& call) const noexcept;

    // 막는 hit를 자기 Actor와 상대 Actor에 발행한다(UE DispatchBlockingHit — 7.1.10절).
    void DispatchBlockingHit(const HitResult& hit) noexcept;

    // overlap 장부(7.1.11절 — UE UpdateOverlapsImpl·BeginComponentOverlap·EndComponentOverlap·
    // ClearComponentOverlaps). pending은 이동 sweep이 지나며 만난 겹침(시작할 후보)이다.
    void UpdateOverlapsWith(Span<const MovementOverlap> pending) noexcept;
    void RefreshOverlaps(World& world) noexcept;
    void BeginComponentOverlap(const MovementOverlap& overlap) noexcept;
    void EndComponentOverlap(ObjectHandle other) noexcept;
    void ClearComponentOverlaps() noexcept;
    // 두 컴포넌트가 겹침을 만들 수 있는지다(UE CanComponentsGenerateOverlap).
    bool CanGenerateOverlapWith(const PrimitiveComponent& other) const noexcept;
    // 질의·sweep 결과를 장부 후보로 삼을지다(UE ShouldIgnoreOverlapResult의 반대 — 자기 아님, 상대
    // generateOverlapEvents, 상대 Actor가 있고 Constructed가 아님).
    bool IsOverlapCandidate(World& world, ObjectHandle component,
                            ObjectHandle actor) const noexcept;

    // body에 넘기는 월드 transform(위치·회전·scale 따로 — 행렬 분해 없음)이다.
    Transform BodyWorldTransform() const noexcept;

    // 힘·충격량을 body에 넘긴다(body·장면이 없으면 무시 — 7.1.17절).
    void ApplyBodyForce(const BodyForce& force) noexcept;

    // 바뀐 body 값 묶음을 body에 넣는다(body·장면이 없으면 무시 — 7.1.18절).
    void PushBodySettings(BodySettingsChange change) noexcept;

    // body 운동 상태를 읽는다(body·장면이 없으면 거짓).
    bool ReadBodyKinematics(BodyKinematics& out) const noexcept;

    // 컴포넌트 단위 body API가 쓰는 body와 그 실행 값이다(UE GetBodyInstance()). weld 자식이
    // 전달하는 동안이면 그 weld body와 WeldBodySettings, 아니면 RootPhysicsBody·RootBodySettings다
    // (PhysicsModule 9.9.7절 PH9e8b). ApiSimulating은 그 body가 시뮬레이션하는지다.
    PhysicsBodyHandle ApiBody() const noexcept;
    BodySettings* ApiSettings() noexcept;
    const BodySettings* ApiSettings() const noexcept;
    bool ApiSimulating() const noexcept;

    // 잘못된 물리 호출을 경고한다(UE WarnInvalidPhysicsOperations — 7.1.17절). checkBody가 거짓이면
    // Mobility만 본다(UE 속도 setter).
    void WarnInvalidPhysicsOperation(const char* action, bool checkBody) const noexcept;

    // 충돌 값이 바뀐 뒤 부른다(2.3.1절): NoCollision 경계를 넘으면 body를 그 자리에서 만들거나
    // 지우고 (RecreateSystemStateNow), 아니면 body 필터만 바꾼다.
    void UpdateBodyCollision() noexcept;
    // navigation system에 바뀜을 보낸다(2.5절 NV4 — Registered·Unregistered는 등록 표지가 서기
    // 전·내려간 뒤에도 보낸다. Moved는 navigationTracked일 때만).
    void SendNavigationElementChange(NavElementChange change) noexcept;

    // 실효 값을 편집해 바뀌면 "Custom"으로 옮긴다(위 네 setter의 공통 경로).
    template <class Edit>
    Result<void> EditCustomCollision(Edit&& edit) noexcept;

    // 빈 값 = 클래스 기본(DefaultCollisionProfileName).
    void OnBoundsScaleAssigned() noexcept;
    // 직접 바꾼 충돌 필드 둘을 통지한다(실행 중 API — 값은 이미 썼다).
    Result<void> NotifyCollisionFields() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsFieldAssigned",
                   Name = "collisionProfileName", Edit, Category = "Collision",
                   DisplayName = "Collision Presets",
                   Help = "Collision profile name. Empty uses the class default profile.")
    String collisionProfileName_;
    ROCKS_SETTER(AssignCollisionProfileName, collisionProfileName_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsFieldAssigned", Name = "bodySettings", Edit,
                   Category = "Collision", FlattenStruct)
    BodySettings bodySettings_;
    ROCKS_SETTER(AssignBodySettings, bodySettings_)
    // 실효 body 물리 재질 값이다(실행 상태 — 원천은 재질 에셋 참조, PH7a2).
    ROCKS_NATIVE() BodyMaterial bodyMaterial_;
    // 해석 접점이 넣은 override 재질 값이다(실행 상태 — hasOverrideMaterial_이 참일 때만 뜻이
    // 있다).
    ROCKS_NATIVE() BodyMaterial overrideMaterial_;
    ROCKS_NATIVE() bool hasOverrideMaterial_ = false;
    // 지금 요청해 둔 override 재질이다(놓으면 null).
    ROCKS_NATIVE() AssetId requestedMaterial_;
    // body(또는 weld 부분)에 들어간 재질 값이다(접촉 값만 바꿀 때 질량 값을 두려고 쥔다).
    ROCKS_NATIVE() BodyMaterial sceneMaterial_;
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "ignoreRadialImpulse", Edit, Category = "Physics",
                   Help = "Ignore radial impulses.")
    bool ignoreRadialImpulse_ = false;
    ROCKS_SETTER(AssignIgnoreRadialImpulse, ignoreRadialImpulse_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "ignoreRadialForce", Edit, Category = "Physics",
                   Help = "Ignore radial forces.")
    bool ignoreRadialForce_ = false;
    ROCKS_SETTER(AssignIgnoreRadialForce, ignoreRadialForce_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "returnMaterialOnMove", Edit, Advanced,
                   Category = "Collision",
                   Help = "Return the physical material in sweep hits when moving.")
    bool returnMaterialOnMove_ = false;
    ROCKS_SETTER(AssignReturnMaterialOnMove, returnMaterialOnMove_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "traceComplexOnMove", Edit, Advanced,
                   Category = "Collision", Help = "Sweep against complex collision when moving.")
    bool traceComplexOnMove_ = false;
    ROCKS_SETTER(AssignTraceComplexOnMove, traceComplexOnMove_)
    // 물리 body다(실행 상태 — 저장하지 않는다).
    ROCKS_NATIVE() PhysicsBodyHandle bodyHandle_;
    // weld 루트 컴포넌트와 그 body다(7.1.23절 — 실행 상태).
    ROCKS_NATIVE() ObjectHandle weldRoot_;
    ROCKS_NATIVE() PhysicsBodyHandle weldBody_;
    // 서버에서 받은 용접 여부다(ApplyReceivedWeld). Local이면 이쪽 설정이 정한다.
    enum class WeldAuthority : uint8 {
        Local,
        Welded,
        Separate
    };
    ROCKS_NATIVE() WeldAuthority weldAuthority_ = WeldAuthority::Local;
    // weldAuthority_를 바꾸고 World의 받은 용접 수를 맞춘다.
    void SetWeldAuthority(WeldAuthority authority) noexcept;
    // weld 자식이 API를 전달하는 동안 루트 API가 쓸 weld body다(ForwardToWeldRoot가 호출 동안만
    // 둔다 — PhysicsModule 9.9.7절 PH9e8b, 실행 상태).
    ROCKS_NATIVE() PhysicsBodyHandle forwardedWeldBody_;
    // ApplyPhysicsTransform 안이다(OnTransformUpdated가 body로 되돌려 보내지 않는다).
    ROCKS_NATIVE() bool applyingPhysicsResult_ = false;
    // 렌더 대기다(SetRenderStandby — 실행 상태).
    ROCKS_NATIVE() bool renderStandby_ = false;
    // navigation system 표지다(NavigationTrackTag — 실행 상태).
    ROCKS_NATIVE() uint8 navigationTrackTag_ = 0;
    // ArriveNavigationGeometry 안이다.
    ROCKS_NATIVE() bool navigationGeometryArriving_ = false;
    // 이동 sweep 무시 목록이다(UE MoveIgnoreActors·MoveIgnoreComponents — Transient).
    ROCKS_NATIVE() Array<ObjectHandle> moveIgnoreActors_;
    ROCKS_NATIVE() Array<ObjectHandle> moveIgnoreComponents_;
    // 겹친 컴포넌트다(UE OverlappingComponents — Transient, 대칭).
    ROCKS_NATIVE() Array<ObjectHandle> overlappingComponents_;
    // OnDestroy가 겹침을 모두 끝내는 중이다(7.1.14절): 파괴 대기지만 자기 쪽·자기 Actor도 끝 알림을
    // 받는다(UE는 MarkAsGarbage 전에 끝낸다 — ActorComponent.cpp:2201-2204).
    ROCKS_NATIVE() bool clearingForDestroy_ = false;
    // 묶은 이동 갱신 범위 안에서 미룬 겹침·막는 hit다(UE FScopedMovementUpdate PendingOverlaps·
    // BlockingHits — PhysicsModule 11.3.3절, 실행 상태). 범위 기록이 시작 길이를 기억한다.
    ROCKS_NATIVE() Array<MovementOverlap> scopedOverlaps_;
    ROCKS_NATIVE() Array<HitResult> scopedHits_;
    // MoveComponent sweep이 빌려 쓰는 빈 저장소다(hit·지나친 겹침 — PhysicsModule 11.4.3절, 실행
    // 상태). 이동 중에는 비어 있고(안쪽 이동은 따로 할당), 끝나면 용량이 큰 쪽이 남는다.
    ROCKS_NATIVE() Array<HitResult> moveHits_;
    ROCKS_NATIVE() Array<MovementOverlap> moveOverlaps_;
};

} // namespace rocks
