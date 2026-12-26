#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Lights/LightUnits.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LocalLightComponent.h>

namespace rocks {

// 하늘광의 원천이다(UE ESkyLightSourceType).
ROCKS_ENUM()
enum class SkyLightSourceType : uint8 {
    // 먼 장면을 캡처한다.
    CapturedScene,
    // 지정한 cubemap을 쓴다(cubemap 참조는 TextureCube 참조가 생길 때 — 24.2.8절).
    SpecifiedCubemap
};

// 하늘에서 오는 주변광이다(UE USkyLightComponent — Docs/Design/EngineRuntime 24.2.2절). UE처럼
// LightComponent가 아니라 LightComponentBase를 잇는다. 컴포넌트 기본 Mobility가 Stationary이고
// affectTranslucentLighting은 거짓이다(UE는 ULightComponent 생성자만 참으로 둔다).
// 데이터만 있다: 렌더 장면 등록(RS1·RS3) 전에는 아무것도 비추지 않는다(24.1절).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Sky Light", Category = "Lights")
class ROCKS_WORLD_API SkyLightComponent : public LightComponentBase {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값이다(SkyLightComponent.cpp:294–342).
    static constexpr float DefaultSkyIntensity = 1.0f;
    static constexpr int32 DefaultCubemapResolution = 128;
    static constexpr float DefaultSkyDistanceThreshold = 150000.0f;
    // cubemap 해상도 범위다(UE SanitizeCubemapSize 하한 8, 상한은 RHI 최대 cube 크기 —
    // GetMaxCubeTextureDimension의 D3D12 값 16384).
    static constexpr int32 MinCubemapResolution = 8;
    static constexpr int32 MaxCubemapResolution = 16384;
    // 구름 sky AO 기본값과 범위다(UE SkyLightComponent.cpp:332–336·SkyLightComponent.h:181–201
    // ClampMin·ClampMax — Docs/Design/Renderer 44.5e절 VC5).
    static constexpr float DefaultCloudAmbientOcclusionStrength = 1.0f;
    static constexpr float DefaultCloudAmbientOcclusionExtent = 150.0f;
    static constexpr float DefaultCloudAmbientOcclusionMapResolutionScale = 1.0f;
    static constexpr float DefaultCloudAmbientOcclusionApertureScale = 0.05f;
    static constexpr float MinCloudAmbientOcclusionExtent = 1.0f;
    static constexpr float MinCloudAmbientOcclusionMapResolutionScale = 0.25f;

    explicit SkyLightComponent(Allocator& allocator) noexcept
        : LightComponentBase(allocator), cubemap_(allocator) {
        intensity_ = DefaultSkyIntensity;
        castVolumetricShadow_ = true;
        affectTranslucentLighting_ = false;
        SetMobility(ComponentMobility::Stationary);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
#endif

    bool UsesRealTimeCapture() const noexcept {
        return realTimeCapture_;
    }

    Result<void> SetRealTimeCapture(bool realTime) noexcept;

    SkyLightSourceType SourceType() const noexcept {
        return sourceType_;
    }

    // 오류: 범위 밖 enum, Mobility.
    Result<void> SetSourceType(SkyLightSourceType type) noexcept;

    // 지정 cubemap 참조다(UE Cubemap — sourceType이 SpecifiedCubemap일 때 쓴다, 없으면 null). 대상
    // 클래스(TextureCube)는 렌더 연결이 해석 때 검사한다(World는 텍스처 모듈을 모른다 — 물리 재질
    // override와 같은 선례). 하위 객체 경로는 쓰지 않는다.
    const SoftObjectRef<Object>& Cubemap() const noexcept {
        return cubemap_;
    }

    // 지정 cubemap을 바꾼다(UE SetCubemap — 같은 값이면 아무것도 하지 않는다). 렌더 장면은 텍스처가
    // 준비된 뒤 새 cube를 보낸다(Docs/Design/Renderer 30.3절 RS7b5a). 오류: 잘못된 soft 참조 값,
    // Mobility(Static은 게임 중 못 바꾼다), 할당 실패(값 유지).
    //
    // 사용 예:
    //   SoftObjectRef<Object> sky(allocator);
    //   (void)sky.TryAssign(skyCubeAsset, {});
    //   (void)light.SetSourceType(SkyLightSourceType::SpecifiedCubemap);
    //   (void)light.SetCubemap(sky);
    Result<void> SetCubemap(const SoftObjectRef<Object>& cubemap) noexcept;

    float SourceCubemapAngle() const noexcept {
        return sourceCubemapAngle_;
    }

    // 지정 cubemap 회전(도)이다. UE처럼 범위를 자르지 않는다. 오류: 비유한, Mobility.
    Result<void> SetSourceCubemapAngle(float degrees) noexcept;

    int32 CubemapResolution() const noexcept {
        return cubemapResolution_;
    }

    // 2의 거듭제곱으로 올리고 [MinCubemapResolution, MaxCubemapResolution]로 자른다(UE
    // SanitizeCubemapSize). 오류: 1 미만(InvalidArgument), Mobility.
    Result<void> SetCubemapResolution(int32 resolution) noexcept;

    // 이보다 먼 기하를 하늘로 본다(cm).
    float SkyDistanceThreshold() const noexcept {
        return skyDistanceThreshold_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetSkyDistanceThreshold(float distance) noexcept;

    bool CapturesEmissiveOnly() const noexcept {
        return captureEmissiveOnly_;
    }

    Result<void> SetCaptureEmissiveOnly(bool emissiveOnly) noexcept;

    bool IsLowerHemisphereBlack() const noexcept {
        return lowerHemisphereIsBlack_;
    }

    Result<void> SetLowerHemisphereIsBlack(bool black) noexcept;

    const LinearColor& LowerHemisphereColor() const noexcept {
        return lowerHemisphereColor_;
    }

    // 오류: 비유한 성분, Mobility.
    Result<void> SetLowerHemisphereColor(const LinearColor& color) noexcept;

    // 볼륨 구름이 위에서 가리는 정도를 맵으로 만들어 대기의 다중 산란 빛을 어둡게 하는가다
    // (Docs/Design/Renderer 44.5e절 VC5 — UE bCloudAmbientOcclusion, 기본 끔). 나머지 넷은 맵
    // 값이다: 세기(0 이상 — 1이면 구름 광학 깊이 그대로), 카메라 둘레 반지름(km, 1 이상), 해상도
    // 배율(0.25 이상 — 기준 512, CVar render.volumetric_cloud.sky_ao.max_resolution로 자른다), 원뿔
    // 크기([0, 1] — 1은 반구 전체를 모아 흐리고 0은 바로 위 한 방향이라 선명하다).
    //
    // 사용 예:
    //   (void)light.SetCloudAmbientOcclusion(true);
    //   (void)light.SetCloudAmbientOcclusionExtent(80.0f);
    bool UsesCloudAmbientOcclusion() const noexcept {
        return cloudAmbientOcclusion_;
    }

    // 오류: Mobility.
    Result<void> SetCloudAmbientOcclusion(bool enabled) noexcept;

    float CloudAmbientOcclusionStrength() const noexcept {
        return cloudAmbientOcclusionStrength_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetCloudAmbientOcclusionStrength(float strength) noexcept;

    float CloudAmbientOcclusionExtent() const noexcept {
        return cloudAmbientOcclusionExtent_;
    }

    // 오류: MinCloudAmbientOcclusionExtent 미만·비유한, Mobility.
    Result<void> SetCloudAmbientOcclusionExtent(float extentKm) noexcept;

    float CloudAmbientOcclusionMapResolutionScale() const noexcept {
        return cloudAmbientOcclusionMapResolutionScale_;
    }

    // 오류: MinCloudAmbientOcclusionMapResolutionScale 미만·비유한, Mobility.
    Result<void> SetCloudAmbientOcclusionMapResolutionScale(float scale) noexcept;

    float CloudAmbientOcclusionApertureScale() const noexcept {
        return cloudAmbientOcclusionApertureScale_;
    }

    // 오류: [0, 1] 밖·비유한, Mobility.
    Result<void> SetCloudAmbientOcclusionApertureScale(float scale) noexcept;

private:
    // 2의 거듭제곱으로 올리고 [MinCubemapResolution, MaxCubemapResolution]로 자른다.
    static int32 SanitizeCubemapResolution(int32 resolution) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "realTimeCapture", Edit,
                   Category = "Light", EnableIf = "mobility != ComponentMobility::Static",
                   Help = "Capture the sky every frame.")
    bool realTimeCapture_ = false;
    ROCKS_SETTER(AssignRealTimeCapture, realTimeCapture_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceType", Edit,
                   Category = "Light", EnableIf = "!realTimeCapture",
                   Help = "Where the sky light gets its lighting.")
    SkyLightSourceType sourceType_ = SkyLightSourceType::CapturedScene;
    ROCKS_SETTER(AssignSourceType, sourceType_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "cubemap", Edit,
                   Category = "Light",
                   EnableIf = "sourceType == SkyLightSourceType::SpecifiedCubemap",
                   Help = "Cube texture used when the source type is a specified cubemap.")
    SoftObjectRef<Object> cubemap_;
    ROCKS_SETTER(AssignCubemap, cubemap_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceCubemapAngle",
                   Edit, Category = "Light",
                   EnableIf = "sourceType == SkyLightSourceType::SpecifiedCubemap", SliderMin = 0,
                   SliderMax = 360, Units = "Degrees",
                   Help = "Rotation of the source cubemap around the up axis.")
    float sourceCubemapAngle_ = 0.0f;
    ROCKS_SETTER(AssignSourceCubemapAngle, sourceCubemapAngle_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "cubemapResolution",
                   Edit, Category = "Light", Min = 1, Help = "Resolution of the captured cubemap.")
    int32 cubemapResolution_ = DefaultCubemapResolution;
    ROCKS_SETTER(AssignCubemapResolution, cubemapResolution_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "skyDistanceThreshold",
                   Edit, Category = "Light", Min = 0, Units = "Centimeters",
                   Help = "Distance beyond which the scene is captured as sky.")
    float skyDistanceThreshold_ = DefaultSkyDistanceThreshold;
    ROCKS_SETTER(AssignSkyDistanceThreshold, skyDistanceThreshold_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "captureEmissiveOnly",
                   Edit, Advanced, Category = "Light", Help = "Capture only emissive materials.")
    bool captureEmissiveOnly_ = false;
    ROCKS_SETTER(AssignCaptureEmissiveOnly, captureEmissiveOnly_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "lowerHemisphereIsBlack", Edit, Advanced, Category = "Light",
                   DisplayName = "Lower Hemisphere Is Solid Color",
                   Help = "Replace the lower hemisphere with a solid color.")
    bool lowerHemisphereIsBlack_ = true;
    ROCKS_SETTER(AssignLowerHemisphereIsBlack, lowerHemisphereIsBlack_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "lowerHemisphereColor",
                   Edit, Advanced, Category = "Light", EnableIf = "lowerHemisphereIsBlack",
                   Help = "Color of the lower hemisphere.")
    LinearColor lowerHemisphereColor_ = LinearColor::Black();
    ROCKS_SETTER(AssignLowerHemisphereColor, lowerHemisphereColor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "cloudAmbientOcclusion",
                   Edit, Category = "Atmosphere And Cloud",
                   Help = "Occlude the sky lighting of the atmosphere with the volumetric clouds "
                          "above.")
    bool cloudAmbientOcclusion_ = false;
    ROCKS_SETTER(AssignCloudAmbientOcclusion, cloudAmbientOcclusion_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "cloudAmbientOcclusionStrength", Edit, Category = "Atmosphere And Cloud",
                   EnableIf = "cloudAmbientOcclusion", Min = 0, SliderMax = 1,
                   Help = "Strength of the cloud ambient occlusion.")
    float cloudAmbientOcclusionStrength_ = DefaultCloudAmbientOcclusionStrength;
    ROCKS_SETTER(AssignCloudAmbientOcclusionStrength, cloudAmbientOcclusionStrength_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "cloudAmbientOcclusionExtent", Edit, Category = "Atmosphere And Cloud",
                   EnableIf = "cloudAmbientOcclusion", Min = 1, Units = "Kilometers",
                   Help = "Radius of the cloud ambient occlusion map around the camera.")
    float cloudAmbientOcclusionExtent_ = DefaultCloudAmbientOcclusionExtent;
    ROCKS_SETTER(AssignCloudAmbientOcclusionExtent, cloudAmbientOcclusionExtent_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "cloudAmbientOcclusionMapResolutionScale", Edit,
                   Category = "Atmosphere And Cloud", EnableIf = "cloudAmbientOcclusion",
                   Min = 0.25, SliderMax = 8,
                   Help = "Scales the cloud ambient occlusion map resolution. The base resolution "
                          "is 512.")
    float cloudAmbientOcclusionMapResolutionScale_ = DefaultCloudAmbientOcclusionMapResolutionScale;
    ROCKS_SETTER(AssignCloudAmbientOcclusionMapResolutionScale,
                 cloudAmbientOcclusionMapResolutionScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged",
                   Name = "cloudAmbientOcclusionApertureScale", Edit,
                   Category = "Atmosphere And Cloud", EnableIf = "cloudAmbientOcclusion", Min = 0,
                   Max = 1, SliderMax = 0.1,
                   Help = "Cone size over which the cloud occlusion is gathered: 1 is the whole "
                          "hemisphere, 0 is straight up.")
    float cloudAmbientOcclusionApertureScale_ = DefaultCloudAmbientOcclusionApertureScale;
    ROCKS_SETTER(AssignCloudAmbientOcclusionApertureScale, cloudAmbientOcclusionApertureScale_)
};

} // namespace rocks
