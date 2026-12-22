#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Lights/LightingChannels.h>
#include <World/SceneComponent.h>
#include <World/Lights/LightUnits.h>

namespace rocks {

// 모든 광원 컴포넌트의 기반이다(UE ULightComponentBase — Docs/Design/EngineRuntime 24.2절).
// 데이터만 가진다: 렌더 장면 등록(CR12·RS1·RS3)이 생기기 전에는 아무것도 비추지 않는다. 값이 바뀌면
// Render 시스템 상태가 있을 때 다시 보내기를 표시한다(지금은 상태가 없어 아무 일도 없다).
//
// 규약(24.2.3절):
// - setter는 비유한·범위 밖 값을 InvalidArgument로 거부하고 값을 바꾸지 않는다.
// - 게임 World에서 초기화 뒤에는 Static 광원의 데이터를 바꿀 수 없다(InvalidArgument + Warning
//   StaticComponentDataChanged — UE AreDynamicDataChangesAllowed). Stationary는 세기·색 등을 바꿀
//   수 있다. Spawn·OnAwake 안과 편집 World에서는 막지 않는다.
// - 세기 단위는 파생이 정한다(IntensityUnits). 세기는 단위가 EV일 때만 음수를 받는다.
// - 속성 창·undo 등 편집은 필드의 생성 setter(Assign…)로 쓴다. 위 검사를 거치지 않고, 범위 밖 값은
//   편집 뒤 범위 안으로 옮긴다(24.2.9절).
//
// 사용 예(Actor OnAwake):
//   auto light = GetWorld().AddComponent<PointLightComponent>(Handle());
//   GetWorld().With<PointLightComponent>(light.Value(), [](PointLightComponent& value) noexcept {
//       (void)value.SetIntensityUnits(LightUnits::Candelas);
//       return value.SetIntensity(8.0f);    // 8 cd
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API LightComponentBase : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 세기다(UE ULightComponentBase 생성자 π — LightComponent.cpp:436).
    static constexpr float DefaultIntensity = math::Pi<float>;

    explicit LightComponentBase(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    float Intensity() const noexcept {
        return intensity_;
    }

    // 오류: 비유한, 단위가 EV가 아닌데 음수(InvalidArgument), Mobility(24.2.3절).
    Result<void> SetIntensity(float intensity) noexcept;

    // 세기의 단위다(기본 Unitless — 국소 광원이 재정의한다).
    virtual LightUnits IntensityUnits() const noexcept {
        return LightUnits::Unitless;
    }

    // 필터 색(sRGB 인코딩 byte, UE FColor LightColor)이다.
    Color LightColor() const noexcept {
        return lightColor_;
    }

    // sRGB 해독한 선형 색이다(UE GetLightColor — alpha는 byte/255).
    LinearColor LinearLightColor() const noexcept;

    // sRGB byte를 그대로 둔다. 오류: Mobility.
    Result<void> SetLightColor(Color color) noexcept;

    // srgb면 선형 색을 sRGB로 인코딩해 둔다(ToSRGB). 거짓이면 인코딩 없이 byte로 양자화한다
    // (QuantizeRound — UE SetLightColor(FLinearColor, bSRGB), LightComponent.cpp:1130). 오류:
    // 비유한 성분(InvalidArgument), Mobility.
    Result<void> SetLightColor(const LinearColor& color, bool srgb = true) noexcept;

    bool AffectsWorld() const noexcept {
        return affectsWorld_;
    }

    // 거짓이면 광원 전체가 꺼진다. 오류: 게임 World 초기화 뒤(ComponentDataLockedInGame — UE도 실행
    // 중 바꿀 수 없다).
    Result<void> SetAffectsWorld(bool affects) noexcept;

    bool CastsShadows() const noexcept {
        return castShadows_;
    }

    Result<void> SetCastShadows(bool cast) noexcept;

    bool CastsStaticShadows() const noexcept {
        return castStaticShadows_;
    }

    Result<void> SetCastStaticShadows(bool cast) noexcept;

    bool CastsDynamicShadows() const noexcept {
        return castDynamicShadows_;
    }

    Result<void> SetCastDynamicShadows(bool cast) noexcept;

    bool AffectsTranslucentLighting() const noexcept {
        return affectTranslucentLighting_;
    }

    Result<void> SetAffectTranslucentLighting(bool affects) noexcept;

    bool HasTransmission() const noexcept {
        return transmission_;
    }

    Result<void> SetTransmission(bool transmission) noexcept;

    bool CastsVolumetricShadow() const noexcept {
        return castVolumetricShadow_;
    }

    Result<void> SetCastVolumetricShadow(bool cast) noexcept;

    float IndirectLightingIntensity() const noexcept {
        return indirectLightingIntensity_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetIndirectLightingIntensity(float intensity) noexcept;

    float VolumetricScatteringIntensity() const noexcept {
        return volumetricScatteringIntensity_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetVolumetricScatteringIntensity(float intensity) noexcept;

    // Static이고 소유 Actor가 있다(UE HasStaticLighting — 굽는 조명 대상).
    bool HasStaticLighting() const noexcept;

    // Movable이 아니고 소유 Actor가 있다(UE HasStaticShadowing).
    bool HasStaticShadowing() const noexcept;

    // Render 상태(Docs/Design/Renderer 24.3절 RS1b — UE
    // ULightComponent::CreateRenderState_Concurrent· SendRenderTransform_Concurrent): 추가 조건이
    // 맞고 World에 광원 접점이 있으면 장면에 넣고, 변환은 표지만 세운다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;

    // 렌더 장면에 넣을 조건이다: affectsWorld이고 보인다(UE
    // ShouldComponentAddToScene·ShouldRender). LightComponent는 세기 조건을 더한다.
    virtual bool ShouldAddToRenderScene() const noexcept;

    // 장면 접점에 들어가 있는지다(접점이 없거나 조건이 안 맞으면 거짓).
    bool HasRenderLight() const noexcept {
        return renderLightGeneration_ != 0;
    }

protected:
    // 광원 값이 바뀐 뒤 부른다(24.3절): Render 상태를 만들 때의 추가 조건과 지금 조건이 같으면
    // 들어가 있는 광원에 값 dirty(id 유지), 다르면 Render 상태를 다시 만든다.
    void MarkLightDataChanged() noexcept;

    // Mobility 검사 → 필드의 생성 setter다(ROCKS_SETTER — 바뀌었으면 MarkLightDataChanged와 필드
    // 통지). 값 검증은 호출 전에 한다. 예:
    //   return ChangeLightData(&PointLightComponent::AssignSourceRadius, radius, "sourceRadius");
    template <typename Light, typename Param, typename Value>
    Result<void> ChangeLightData(Result<void> (Light::*assign)(Param) noexcept, const Value& value,
                                 const char* property, bool blockStationary = false) noexcept {
        if (auto allowed = CheckDynamicDataChange(property, blockStationary); !allowed) {
            return allowed;
        }

        return (static_cast<Light*>(this)->*assign)(value);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 hook이다(Docs/Design/EngineRuntime 24.2.9절). 파생 광원은 hook을 다시 선언하지 않고 아래
    // 가상 함수를 override한다. field는 최상위 필드 id다. 파생은 자기 필드가 아니면 기반을 부른다.
    bool CanEdit(const EditQuery& query) const noexcept;
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept;
    void AfterEdit(const EditChange& change) noexcept;

    // 지금 편집할 수 있는 필드인지다(UE CanEditChange).
    virtual bool CanEditLightField(Guid field) const noexcept;
    // 그 필드의 편집이 함께 바꾸는 필드를 알린다. undo가 같이 되돌린다.
    virtual Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept;
    // 편집된 값을 범위 안으로 옮기고 함께 바뀌는 필드를 쓴다(UE PostEditChangeProperty).
    virtual Result<void> SettleEditedField(Guid field) noexcept;
#endif

    // 파생 생성자가 기본값을 바꾼다(UE 파생 생성자처럼).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "intensity", Edit,
                   Category = "Light", SliderMin = 0, SliderMax = 20,
                   Help = "Brightness of the light in its intensity units.")
    float intensity_ = DefaultIntensity;
    ROCKS_SETTER(AssignIntensity, intensity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "lightColor", Edit,
                   Category = "Light", NoAlpha, Help = "Filter color of the light.")
    Color lightColor_ = Color::White();
    ROCKS_SETTER(AssignLightColor, lightColor_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "affectsWorld", Edit,
        Category = "Light",
        Help = "Whether the light affects the world. Can change only before the game world starts.")
    bool affectsWorld_ = true;
    ROCKS_SETTER(AssignAffectsWorld, affectsWorld_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "castShadows", Edit,
                   Category = "Light", Help = "Whether the light casts shadows.")
    bool castShadows_ = true;
    ROCKS_SETTER(AssignCastShadows, castShadows_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "castStaticShadows",
                   Edit, Advanced, Category = "Light", Help = "Cast shadows into baked lighting.")
    bool castStaticShadows_ = true;
    ROCKS_SETTER(AssignCastStaticShadows, castStaticShadows_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "castDynamicShadows",
                   Edit, Advanced, Category = "Light", Help = "Cast shadows from movable objects.")
    bool castDynamicShadows_ = true;
    ROCKS_SETTER(AssignCastDynamicShadows, castDynamicShadows_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "affectTranslucentLighting", Edit, Advanced, Category = "Light",
                   Help = "Light translucent surfaces.")
    bool affectTranslucentLighting_ = true;
    ROCKS_SETTER(AssignAffectTranslucentLighting, affectTranslucentLighting_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "transmission", Edit,
                   Advanced, Category = "Light",
                   EnableIf = "mobility == ComponentMobility::Movable",
                   Help = "Light passing through thin materials such as subsurface profiles.")
    bool transmission_ = false;
    ROCKS_SETTER(AssignTransmission, transmission_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "castVolumetricShadow",
                   Edit, Advanced, Category = "Light", Help = "Cast shadows into volumetric fog.")
    bool castVolumetricShadow_ = false;
    ROCKS_SETTER(AssignCastVolumetricShadow, castVolumetricShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "indirectLightingIntensity", Edit, Category = "Light", SliderMin = 0,
                   SliderMax = 6, Help = "Scale of the light contribution to indirect lighting.")
    float indirectLightingIntensity_ = 1.0f;
    ROCKS_SETTER(AssignIndirectLightingIntensity, indirectLightingIntensity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "volumetricScatteringIntensity", Edit, Category = "Light",
                   EnableIf = "mobility != ComponentMobility::Static", SliderMin = 0.25,
                   SliderMax = 4, Help = "Scale of the light contribution to volumetric fog.")
    float volumetricScatteringIntensity_ = 1.0f;
    ROCKS_SETTER(AssignVolumetricScatteringIntensity, volumetricScatteringIntensity_)

private:
    // 장면 접점의 광원 handle이다(generation 0 = 없음).
    ROCKS_NATIVE() uint32 renderLightIndex_ = 0;
    ROCKS_NATIVE() uint32 renderLightGeneration_ = 0;
    // Render 상태를 만들 때 추가 조건이 맞았는지다(값 바뀜이 조건을 넘나드는지 본다).
    ROCKS_NATIVE() bool renderLightWanted_ = false;
};

} // namespace rocks
