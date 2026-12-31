#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Lights/LightBakeLightSettings.h>
#include <World/Lights/LightProfileBrightness.h>
#include <World/Lights/LightingChannels.h>
#include <World/Lights/RayTracedShadowMode.h>
#include <World/SceneComponent.h>
#include <World/Lights/LightComponentBase.h>

namespace rocks {

// 방향을 가진 광원의 기반이다(UE ULightComponent — 24.2.2절). 방향은 월드 +X 축이다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API LightComponent : public LightComponentBase {
    ROCKS_GENERATED_BODY()

public:
    // 기본 색온도(K, D65 — UE Temperature 6500)다.
    static constexpr float DefaultTemperature = 6500.0f;
    // 기본 그림자 편향(UE ShadowBias·ShadowSlopeBias 0.5)과 방향광의 상한(UE
    // DirectionalLightComponent PostEditChange clamp 10)이다.
    static constexpr float DefaultShadowBias = 0.5f;
    static constexpr float MaxShadowBias = 10.0f;
    // 광선 추적 그림자가 픽셀마다 쏘는 광선 수의 상한이다.
    static constexpr int32 MaxRayTracedShadowSamples = 64;

    explicit LightComponent(Allocator& allocator) noexcept
        : LightComponentBase(allocator), iesTexture_(allocator), lightFunctionMaterial_(allocator) {
    }

    // 세기 > 0이거나 단위가 EV여야 장면에 넣는다(UE LightComponent.cpp:971).
    bool ShouldAddToRenderScene() const noexcept override;

    // 렌더러에 줄 밝기다(UE ComputeLightBrightness — LightComponent.cpp:560–577와 종류별 단위
    // 변환, 24.2.4절). profile이 있으면 기본 밝기(EV면 휘도로 바꿔서)를 useIesBrightness일 때
    // profile 밝기 × iesBrightnessScale로 바꾸고 × textureMultiplier한 뒤(EV면 다시 EV) 단위 변환을
    // 거친다. profile은 장면 연결이 iesTexture의 로드된 TextureLightProfile에서 채운다(Renderer
    // 32.14.6절 — 쓸 수 없으면 없음).
    //   const float brightness = light.ComputeLightBrightness(); // IES 없음
    float ComputeLightBrightness(const LightProfileBrightness& profile = {}) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘은 라이트 색을 띤다(UE FSpriteSceneProxy — ALight면 LightColor). UE는 8비트 값을
    // 선형 값으로 읽어 곱하므로 그 선형 값을 sRGB로 옮긴다. Sky Light는 이 class가 아니라 흰색이다.
    // 그림자 채널을 받지 못한 광원의 그림은 X가 제 색으로 보이게 흰색이다(RocksStrata 45.9절).
    Color EditorSpriteTint() const noexcept override;
    AssetId EditorSpriteOverride() const noexcept override;

    // 지금 구우면 정적 그림자 채널을 받지 못하는 Stationary 광원이라는 표시다(RocksStrata 45.9절 —
    // UE PreviewShadowMapChannel이 없는 광원). 켜면 뷰포트 아이콘이 X 그림이 된다. 채널을 배정하는
    // 편집기 셸이 고친다. 저장·복제·실행 취소에 들지 않고, 같은 값이면 아무것도 하지 않는다.
    //
    // 사용 예:
    //   light.SetEditorShadowChannelMissing(channel == NoShadowMapChannel && light.CastsShadows());
    void SetEditorShadowChannelMissing(bool missing) noexcept;

    bool IsEditorShadowChannelMissing() const noexcept {
        return editorShadowChannelMissing_;
    }
#endif

    // 빛이 나가는 방향(월드 +X 축 단위 벡터 — UE GetDirection)이다. 월드 행렬 축이 0이면 +X다.
    Vec3d Direction() const noexcept;

    float Temperature() const noexcept {
        return temperature_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetTemperature(float kelvin) noexcept;

    bool UsesTemperature() const noexcept {
        return useTemperature_;
    }

    Result<void> SetUseTemperature(bool use) noexcept;

    // 그리기를 멈추는 거리(cm, 0 이하 = 제한 없음)다.
    float MaxDrawDistance() const noexcept {
        return maxDrawDistance_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetMaxDrawDistance(float distance) noexcept;

    float MaxDistanceFadeRange() const noexcept {
        return maxDistanceFadeRange_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetMaxDistanceFadeRange(float range) noexcept;

    float SpecularScale() const noexcept {
        return specularScale_;
    }

    // 오류: [0, 1] 밖·비유한, Mobility.
    Result<void> SetSpecularScale(float scale) noexcept;

    float DiffuseScale() const noexcept {
        return diffuseScale_;
    }

    // 오류: [0, 1] 밖·비유한, Mobility.
    Result<void> SetDiffuseScale(float scale) noexcept;

    float ShadowResolutionScale() const noexcept {
        return shadowResolutionScale_;
    }

    // 0이면 그림자 맵을 끈다. 오류: 음수·비유한, Mobility.
    Result<void> SetShadowResolutionScale(float scale) noexcept;

    float ShadowBias() const noexcept {
        return shadowBias_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetShadowBias(float bias) noexcept;

    float ShadowSlopeBias() const noexcept {
        return shadowSlopeBias_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetShadowSlopeBias(float bias) noexcept;

    float ShadowSharpen() const noexcept {
        return shadowSharpen_;
    }

    // 오류: 비유한, Mobility.
    Result<void> SetShadowSharpen(float sharpen) noexcept;

    // 접촉 그림자 길이다(0 = 끔). 기본은 화면 공간 비율이고 ContactShadowLengthInWorldSpace면 cm다.
    float ContactShadowLength() const noexcept {
        return contactShadowLength_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetContactShadowLength(float length) noexcept;

    bool ContactShadowLengthInWorldSpace() const noexcept {
        return contactShadowLengthInWorldSpace_;
    }

    Result<void> SetContactShadowLengthInWorldSpace(bool worldSpace) noexcept;

    // contact shadow가 맞은 표면이 그림자를 드리우는 프리미티브일 때·아닐 때의 가림 세기다(UE
    // ContactShadowCastingIntensity 1·ContactShadowNonCastingIntensity 0 — Renderer 34.2절 RS10e).
    float ContactShadowCastingIntensity() const noexcept {
        return contactShadowCastingIntensity_;
    }

    float ContactShadowNonCastingIntensity() const noexcept {
        return contactShadowNonCastingIntensity_;
    }

    // 오류: [0, 1] 밖·비유한, Mobility.
    Result<void> SetContactShadowCastingIntensity(float intensity) noexcept;
    Result<void> SetContactShadowNonCastingIntensity(float intensity) noexcept;

    bool CastsTranslucentShadows() const noexcept {
        return castTranslucentShadows_;
    }

    Result<void> SetCastTranslucentShadows(bool cast) noexcept;

    // 그림자를 하드웨어 광선 추적으로 구하는지다(UE CastRaytracedShadow — Docs/Design/RayScene
    // 7장). 크기가 있는 광원은 가리는 물체가 멀수록 그림자의 경계가 넓게 번진다.
    //   (void)light.SetCastRayTracedShadows(RayTracedShadowMode::Enabled);
    //   (void)light.SetRayTracedShadowSamples(4);
    RayTracedShadowMode CastRayTracedShadows() const noexcept {
        return castRayTracedShadows_;
    }

    Result<void> SetCastRayTracedShadows(RayTracedShadowMode mode) noexcept;

    // 픽셀마다 쏘는 광선 수다(UE SamplesPerPixel). 많을수록 잡음이 적고 느리다.
    int32 RayTracedShadowSamples() const noexcept {
        return rayTracedShadowSamples_;
    }

    // 오류: [1, MaxRayTracedShadowSamples] 밖, Mobility.
    Result<void> SetRayTracedShadowSamples(int32 samples) noexcept;

    const rocks::LightingChannels& LightingChannels() const noexcept {
        return lightingChannels_;
    }

    // UE처럼 Mobility를 보지 않는다(LightComponent.cpp:1366).
    Result<void> SetLightingChannels(const rocks::LightingChannels& channels) noexcept;

    // IES light profile이다(UE IESTexture — TextureLightProfile 참조, 없으면 null). 렌더 장면이
    // Ready TextureLightProfile만 쓰고(Renderer 32.14.6절 RS9e3 — 광원 profile atlas), 아니면
    // Warning 한 번 뒤 IES 없이 그린다. local 광원(point·spot·rect)만 쓴다(UE와 같다 —
    // directional은 칸이 있어도 그리지 않는다).
    //   SoftObjectRef<Object> profile(allocator);
    //   (void)profile.TryAssign(...);
    //   (void)light.SetIesTexture(profile);
    const SoftObjectRef<Object>& IesTexture() const noexcept {
        return iesTexture_;
    }

    // 오류: 참조 검사 실패, Mobility(UE SetIESTexture — 같은 값이면 아무것도 하지 않는다).
    Result<void> SetIesTexture(const SoftObjectRef<Object>& texture) noexcept;

    // profile의 밝기를 쓰는지다(UE bUseIESBrightness — 끄면 profile은 모양만 준다).
    bool UsesIesBrightness() const noexcept {
        return useIesBrightness_;
    }

    // 오류: Mobility.
    Result<void> SetUseIesBrightness(bool use) noexcept;

    // profile 밝기 배율이다(UE IESBrightnessScale — 기본 1).
    float IesBrightnessScale() const noexcept {
        return iesBrightnessScale_;
    }

    // 오류: 음수·비유한, Mobility(UE는 편집 범위만 둔다 — Rocks setter는 거부한다).
    Result<void> SetIesBrightnessScale(float scale) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 굽기 설정이다(EditorOnly — UE LightmassSettings, Docs/Design/Ignis 4.2·14.8.1절). 굽기
    // 추출만 읽는다. 하늘 광원(LightComponentBase 파생)에는 없다.
    const LightBakeLightSettings& LightBakeSettings() const noexcept {
        return lightBakeSettings_;
    }

    // 굽기 설정을 바꾼다. 예:
    //   LightBakeLightSettings settings = light.LightBakeSettings();
    //   settings.indirectLightingSaturation = 0.5f;
    //   (void)light.SetLightBakeSettings(settings);
    // 오류: indirectLightingSaturation이 음수·비유한이면 InvalidArgument(값을 바꾸지 않는다).
    Result<void> SetLightBakeSettings(const LightBakeLightSettings& settings) noexcept;
#endif

    // 광원 함수 기본값이다(UE 생성자 — LightComponent.cpp:484–487).
    static constexpr double DefaultLightFunctionScale = 1024.0;
    static constexpr float DefaultLightFunctionFadeDistance = 100000.0f;
    static constexpr float DefaultDisabledBrightness = 0.5f;
    // 편집한 광원 함수 축척과 fade 거리의 하한이다(0 이하는 투영이 없어 렌더러가 광원을 거부한다).
    static constexpr double MinLightFunctionScale = 1.0e-4;
    static constexpr float MinLightFunctionFadeDistance = 1.0e-4f;

    // 광원 함수 머티리얼이다(UE LightFunctionMaterial — LightFunction 영역 머티리얼 참조, 없으면
    // null). 렌더 장면이 Ready LightFunction 머티리얼만 쓰고(Renderer 32.14.7절 RS9e4 — 광원 함수
    // atlas), 아니면 Warning 한 번 뒤 광원 함수 없이 그린다. 모든 광원 종류가 쓴다.
    //   SoftObjectRef<Object> pattern(allocator);
    //   (void)pattern.TryAssign(...);
    //   (void)light.SetLightFunctionMaterial(pattern);
    const SoftObjectRef<Object>& LightFunctionMaterial() const noexcept {
        return lightFunctionMaterial_;
    }

    // 오류: 참조 검사 실패, Mobility(UE SetLightFunctionMaterial — Stationary도 막는다).
    Result<void> SetLightFunctionMaterial(const SoftObjectRef<Object>& material) noexcept;

    // 광원 함수 투영 축척(cm)이다(UE LightFunctionScale — X·Y는 광원 방향에 수직, Z는 광원 방향,
    // 기본 1024³).
    const Vec3d& LightFunctionScale() const noexcept {
        return lightFunctionScale_;
    }

    // 오류: 성분이 0 이하·비유한(UE는 0 나눗셈을 막지 않는다 — Rocks setter는 거부한다), Mobility.
    Result<void> SetLightFunctionScale(const Vec3d& scale) noexcept;

    // 광원 함수가 끈 밝기로 다 바뀌는 카메라 거리(cm)다(UE LightFunctionFadeDistance — 기본 100000,
    // 그 80%부터 섞인다).
    float LightFunctionFadeDistance() const noexcept {
        return lightFunctionFadeDistance_;
    }

    // 오류: 0 이하·비유한, Mobility.
    Result<void> SetLightFunctionFadeDistance(float distance) noexcept;

    // 광원 함수를 쓰지 않는 자리(fade 밖)의 밝기 배율이다(UE DisabledBrightness — 기본 0.5).
    float DisabledBrightness() const noexcept {
        return disabledBrightness_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetDisabledBrightness(float brightness) noexcept;

    // 광선 축 bloom 기본값이다(UE 생성자 — LightComponent.cpp:492–495, Renderer 40.5g절 LS1).
    static constexpr float DefaultBloomScale = 0.2f;
    static constexpr float DefaultBloomMaxBrightness = 100.0f;

    // 광선 축 bloom이다(UE bEnableLightShaftBloom — 기본 끔). 켜면 광원 쪽 화면 색을 방사로 흐려
    // 장면 색에 더한다. 지금은 directional만 쓴다(UE와 같다).
    //   (void)sun.SetEnableLightShaftBloom(true);
    //   (void)sun.SetBloomScale(0.5f);
    bool IsLightShaftBloomEnabled() const noexcept {
        return enableLightShaftBloom_;
    }

    // 오류: Mobility.
    Result<void> SetEnableLightShaftBloom(bool enable) noexcept;

    // 더하는 색의 배율이다(UE BloomScale — 기본 0.2).
    float BloomScale() const noexcept {
        return bloomScale_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetBloomScale(float scale) noexcept;

    // bloom이 되려면 넘어야 하는 장면 색 휘도다(UE BloomThreshold — 노출 뒤, 기본 0).
    float BloomThreshold() const noexcept {
        return bloomThreshold_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetBloomThreshold(float threshold) noexcept;

    // 노출 뒤 이보다 밝은 장면 색은 이 값으로 줄인다(UE BloomMaxBrightness — 기본 100).
    float BloomMaxBrightness() const noexcept {
        return bloomMaxBrightness_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetBloomMaxBrightness(float brightness) noexcept;

    // 장면 색에 곱하는 bloom 색이다(UE BloomTint — sRGB 8 bit, 기본 흰색).
    Color BloomTint() const noexcept {
        return bloomTint_;
    }

    // 오류: Mobility.
    Result<void> SetBloomTint(Color tint) noexcept;

protected:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 그림자 편향을 [0, MaxShadowBias]로 제한하는지다(방향광만 — UE
    // DirectionalLightComponent.cpp:1107).
    virtual bool LimitsShadowBias() const noexcept {
        return false;
    }

    // 세기(IES 반영 뒤)를 렌더러 밝기로 바꾸는 종류별 단위 변환이다(UE 종류별
    // ComputeLightBrightness의 Super 뒤 몫). 기본은 그대로다.
    virtual float BrightnessFromIntensity(float intensity) const noexcept {
        return intensity;
    }

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "temperature", Edit,
                   Category = "Light", SliderMin = 1700, SliderMax = 12000,
                   DisplayAfter = "useTemperature", EnableIf = "useTemperature",
                   Help = "Color temperature in kelvin. White is 6500.")
    float temperature_ = DefaultTemperature;
    ROCKS_SETTER(AssignTemperature, temperature_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "useTemperature", Edit,
                   Category = "Light",
                   Help = "Use the color temperature instead of white for the light color.")
    bool useTemperature_ = false;
    ROCKS_SETTER(AssignUseTemperature, useTemperature_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "maxDrawDistance", Edit,
                   Category = "Performance", Units = "Centimeters",
                   Help = "Distance beyond which the light is not drawn. Zero means no limit.")
    float maxDrawDistance_ = 0.0f;
    ROCKS_SETTER(AssignMaxDrawDistance, maxDrawDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "maxDistanceFadeRange",
                   Edit, Category = "Performance", EnableIf = "maxDrawDistance > 0",
                   Units = "Centimeters",
                   Help = "Range over which the light fades out before the max draw distance.")
    float maxDistanceFadeRange_ = 0.0f;
    ROCKS_SETTER(AssignMaxDistanceFadeRange, maxDistanceFadeRange_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "specularScale", Edit,
                   Advanced, Category = "Light", Min = 0, Max = 1,
                   Help = "Scale of the specular contribution.")
    float specularScale_ = 1.0f;
    ROCKS_SETTER(AssignSpecularScale, specularScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "diffuseScale", Edit,
                   Advanced, Category = "Light", Min = 0, Max = 1,
                   Help = "Scale of the diffuse contribution.")
    float diffuseScale_ = 1.0f;
    ROCKS_SETTER(AssignDiffuseScale, diffuseScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "shadowResolutionScale",
                   Edit, Advanced, Category = "Light", Min = 0, SliderMin = 0.125, SliderMax = 8,
                   Help = "Scale of the shadow map resolution.")
    float shadowResolutionScale_ = 1.0f;
    ROCKS_SETTER(AssignShadowResolutionScale, shadowResolutionScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "shadowBias", Edit,
                   Advanced, Category = "Light", SliderMin = 0, SliderMax = 1,
                   Help = "Bias against self shadowing artifacts.")
    float shadowBias_ = DefaultShadowBias;
    ROCKS_SETTER(AssignShadowBias, shadowBias_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "shadowSlopeBias", Edit,
                   Advanced, Category = "Light", SliderMin = 0, SliderMax = 1,
                   Help = "Bias against self shadowing artifacts on sloped surfaces.")
    float shadowSlopeBias_ = DefaultShadowBias;
    ROCKS_SETTER(AssignShadowSlopeBias, shadowSlopeBias_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "shadowSharpen", Edit,
                   Advanced, Category = "Light", SliderMin = 0, SliderMax = 1,
                   DisplayName = "Shadow Filter Sharpen", Help = "Sharpness of the shadow filter.")
    float shadowSharpen_ = 0.0f;
    ROCKS_SETTER(AssignShadowSharpen, shadowSharpen_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "contactShadowLength",
                   Edit, Advanced, Category = "Light", EnableIf = "castDynamicShadows", Min = 0,
                   SliderMax = 0.1,
                   Help = "Length of screen-space contact shadows. Zero disables them.")
    float contactShadowLength_ = 0.0f;
    ROCKS_SETTER(AssignContactShadowLength, contactShadowLength_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "contactShadowLengthInWorldSpace",
        Edit, Advanced, Category = "Light", EnableIf = "castDynamicShadows",
        DisplayName = "Contact Shadow Length In World Space Units",
        Help =
            "Treat the contact shadow length as world units instead of a fraction of the screen.")
    bool contactShadowLengthInWorldSpace_ = false;
    ROCKS_SETTER(AssignContactShadowLengthInWorldSpace, contactShadowLengthInWorldSpace_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "contactShadowCastingIntensity", Edit, Advanced, Category = "Light",
                   EnableIf = "castDynamicShadows", Min = 0, Max = 1,
                   Help = "Occlusion of contact shadows from surfaces that cast shadows.")
    float contactShadowCastingIntensity_ = 1.0f;
    ROCKS_SETTER(AssignContactShadowCastingIntensity, contactShadowCastingIntensity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "contactShadowNonCastingIntensity", Edit, Advanced, Category = "Light",
                   EnableIf = "castDynamicShadows", Min = 0, Max = 1,
                   Help = "Occlusion of contact shadows from surfaces that do not cast shadows.")
    float contactShadowNonCastingIntensity_ = 0.0f;
    ROCKS_SETTER(AssignContactShadowNonCastingIntensity, contactShadowNonCastingIntensity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "castTranslucentShadows", Edit, Advanced, Category = "Light",
                   Help = "Cast shadows from translucent surfaces.")
    bool castTranslucentShadows_ = false;
    ROCKS_SETTER(AssignCastTranslucentShadows, castTranslucentShadows_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "castRayTracedShadows",
                   Edit, Advanced, Category = "Ray Tracing", EnableIf = "castDynamicShadows",
                   Help = "Whether shadows are ray traced instead of read from shadow maps.")
    RayTracedShadowMode castRayTracedShadows_ = RayTracedShadowMode::UseProjectSetting;
    ROCKS_SETTER(AssignCastRayTracedShadows, castRayTracedShadows_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "rayTracedShadowSamples", Edit, Advanced, Category = "Ray Tracing",
                   EnableIf = "castRayTracedShadows != RayTracedShadowMode::Disabled", Min = 1,
                   Max = 64, SliderMax = 16,
                   Help = "Shadow rays traced for each pixel. More rays give less noise.")
    int32 rayTracedShadowSamples_ = 1;
    ROCKS_SETTER(AssignRayTracedShadowSamples, rayTracedShadowSamples_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "lightingChannels",
                   Edit, Advanced, Category = "Light",
                   EnableIf = "mobility != ComponentMobility::Static",
                   Help = "Lighting channels the light affects.")
    rocks::LightingChannels lightingChannels_;
    ROCKS_SETTER(AssignLightingChannels, lightingChannels_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "iesTexture", Edit,
                   Category = "Light Profiles", DisplayName = "IES Texture",
                   Help = "IES light profile that shapes the light (local lights only).")
    SoftObjectRef<Object> iesTexture_;
    ROCKS_SETTER(AssignIesTexture, iesTexture_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "useIesBrightness",
                   Edit, Category = "Light Profiles", DisplayName = "Use IES Intensity",
                   Help = "Use the brightness of the IES profile instead of the intensity.")
    bool useIesBrightness_ = false;
    ROCKS_SETTER(AssignUseIesBrightness, useIesBrightness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "iesBrightnessScale",
                   Edit, Category = "Light Profiles", DisplayName = "IES Intensity Scale", Min = 0,
                   SliderMax = 10, EnableIf = "useIesBrightness",
                   Help = "Scale of the IES profile brightness.")
    float iesBrightnessScale_ = 1.0f;
    ROCKS_SETTER(AssignIesBrightnessScale, iesBrightnessScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "lightFunctionMaterial",
                   Edit, Category = "Light Function",
                   EnableIf = "mobility != ComponentMobility::Static",
                   Help = "Light function material applied to the light.")
    SoftObjectRef<Object> lightFunctionMaterial_;
    ROCKS_SETTER(AssignLightFunctionMaterial, lightFunctionMaterial_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "lightFunctionScale", Edit,
        Category = "Light Function",
        EnableIf = "mobility != ComponentMobility::Static && lightFunctionMaterial != null",
        Units = "Centimeters",
        Help = "Scale of the light function projection. X and Y are perpendicular "
               "to the light direction, Z is along it.")
    Vec3d lightFunctionScale_{DefaultLightFunctionScale, DefaultLightFunctionScale,
                              DefaultLightFunctionScale};
    ROCKS_SETTER(AssignLightFunctionScale, lightFunctionScale_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "lightFunctionFadeDistance", Edit,
        Category = "Light Function",
        EnableIf = "mobility != ComponentMobility::Static && lightFunctionMaterial != null",
        DisplayName = "Fade Distance", Min = 0.0001, Units = "Centimeters",
        Help = "Distance at which the light function is fully faded to the disabled "
               "brightness.")
    float lightFunctionFadeDistance_ = DefaultLightFunctionFadeDistance;
    ROCKS_SETTER(AssignLightFunctionFadeDistance, lightFunctionFadeDistance_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "disabledBrightness", Edit,
        Category = "Light Function",
        EnableIf = "mobility != ComponentMobility::Static && lightFunctionMaterial != null",
        Min = 0, SliderMax = 1,
        Help = "Brightness factor used where the light function is faded out.")
    float disabledBrightness_ = DefaultDisabledBrightness;
    ROCKS_SETTER(AssignDisabledBrightness, disabledBrightness_)
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, ReadOnly, Name = "lightBakeSettings", Edit, Advanced,
                   Category = "Light", EnableIf = "mobility != ComponentMobility::Movable",
                   Help = "Settings of the light bake.")
    LightBakeLightSettings lightBakeSettings_;
    ROCKS_SETTER(AssignLightBakeSettings, lightBakeSettings_)
#endif
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "enableLightShaftBloom",
                   Edit, Category = "Light Shafts", DisplayName = "Light Shaft Bloom",
                   Help = "Blur the scene color around the light radially and add it back.")
    bool enableLightShaftBloom_ = false;
    ROCKS_SETTER(AssignEnableLightShaftBloom, enableLightShaftBloom_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "bloomScale", Edit,
                   Category = "Light Shafts", EnableIf = "enableLightShaftBloom", Min = 0,
                   SliderMax = 10, Help = "Scales the additive color.")
    float bloomScale_ = DefaultBloomScale;
    ROCKS_SETTER(AssignBloomScale, bloomScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "bloomThreshold", Edit,
                   Category = "Light Shafts", EnableIf = "enableLightShaftBloom", Min = 0,
                   SliderMax = 4, Help = "Scene color must be brighter than this to create bloom.")
    float bloomThreshold_ = 0.0f;
    ROCKS_SETTER(AssignBloomThreshold, bloomThreshold_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "bloomMaxBrightness",
                   Edit, Category = "Light Shafts", EnableIf = "enableLightShaftBloom", Min = 0,
                   SliderMax = 100,
                   Help = "Scene color brighter than this after exposure is scaled down to it.")
    float bloomMaxBrightness_ = DefaultBloomMaxBrightness;
    ROCKS_SETTER(AssignBloomMaxBrightness, bloomMaxBrightness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "bloomTint", Edit,
                   Category = "Light Shafts", EnableIf = "enableLightShaftBloom",
                   Help = "Multiplies the scene color to create the bloom color.")
    Color bloomTint_ = Color::White();
    ROCKS_SETTER(AssignBloomTint, bloomTint_)
    // SetEditorShadowChannelMissing의 값이다. 자리는 모든 빌드에 있고 쿠킹 빌드에서는 늘
    // 거짓이다(리플렉션 선언은 조건 블록 안에 둘 수 없다 — RMC2501).
    ROCKS_NATIVE() bool editorShadowChannelMissing_ = false;
};

} // namespace rocks
