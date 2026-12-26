#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>

namespace rocks {

// 추적 최대 거리를 어디서부터 재는가다(UE EVolumetricCloudTracingMaxDistanceMode).
ROCKS_ENUM()
enum class VolumetricCloudTracingMaxDistanceMode : uint8 {
    // 구름 층 진입점부터다.
    DistanceFromCloudLayerEntryPoint = 0,
    // 카메라부터다.
    DistanceFromPointOfView = 1
};

// 행성을 둘러싼 볼륨 구름 층이다(UE UVolumetricCloudComponent — Docs/Design/Renderer 44.5a절 VC1).
// 층은 행성 중심(world 원점 아래 행성 반지름)을 둘러싼 구 껍질(바닥 고도 ~ 바닥 + 두께)이고, Volume
// 영역 머티리얼이 그 안의 매질을 정한다. 거리 단위는 UE처럼 km다. 장면은 처음 보이는 구름 하나만
// 쓴다.
//   (void)cloud.SetLayerBottomAltitude(2.0f);   // km
//   (void)cloud.SetMaterial(cloudMaterial);
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Volumetric Cloud", Category = "Rendering")
class ROCKS_WORLD_API VolumetricCloudComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값이다(VolumetricCloudComponent.cpp:38–72).
    static constexpr float DefaultLayerBottomAltitude = 5.0f;
    static constexpr float DefaultLayerHeight = 10.0f;
    static constexpr float DefaultTracingStartMaxDistance = 350.0f;
    static constexpr float DefaultTracingMaxDistance = 50.0f;
    static constexpr float DefaultPlanetRadius = 6360.0f;
    static constexpr uint8 DefaultGroundAlbedo = 170;
    static constexpr float DefaultSkyLightCloudBottomOcclusion = 0.5f;
    static constexpr float DefaultShadowTracingDistance = 15.0f;
    static constexpr float DefaultStopTracingTransmittanceThreshold = 0.005f;
    // UE ClampMin·ClampMax다.
    static constexpr float MinLayerHeight = 0.1f;
    static constexpr float MinTracingStartMaxDistance = 1.0f;
    static constexpr float MinTracingMaxDistance = 0.1f;
    static constexpr float MinPlanetRadius = 0.1f;
    static constexpr float MaxPlanetRadius = 10000.0f;
    static constexpr float MinSampleCountScale = 0.05f;
    static constexpr float MinShadowTracingDistance = 0.01f;

    explicit VolumetricCloudComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator), material_(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
#endif

    // 층 바닥 고도(km)다. 오류: 비유한(UE는 범위가 UI뿐이다).
    float LayerBottomAltitude() const noexcept {
        return layerBottomAltitude_;
    }

    Result<void> SetLayerBottomAltitude(float kilometers) noexcept;

    // 층 두께(km)다. 오류: MinLayerHeight 미만·비유한.
    float LayerHeight() const noexcept {
        return layerHeight_;
    }

    Result<void> SetLayerHeight(float kilometers) noexcept;

    // 이보다 먼 층 진입은 추적하지 않는다(km). 오류: MinTracingStartMaxDistance 미만·비유한.
    float TracingStartMaxDistance() const noexcept {
        return tracingStartMaxDistance_;
    }

    Result<void> SetTracingStartMaxDistance(float kilometers) noexcept;

    // 카메라에서 이 거리부터 추적한다(km). 오류: 음수·비유한.
    float TracingStartDistanceFromCamera() const noexcept {
        return tracingStartDistanceFromCamera_;
    }

    Result<void> SetTracingStartDistanceFromCamera(float kilometers) noexcept;

    VolumetricCloudTracingMaxDistanceMode TracingMaxDistanceMode() const noexcept {
        return tracingMaxDistanceMode_;
    }

    // 오류: 모르는 값.
    Result<void> SetTracingMaxDistanceMode(VolumetricCloudTracingMaxDistanceMode mode) noexcept;

    // 추적 최대 거리(km — 방식에 따라 진입점·카메라부터)다. 오류: MinTracingMaxDistance
    // 미만·비유한.
    float TracingMaxDistance() const noexcept {
        return tracingMaxDistance_;
    }

    Result<void> SetTracingMaxDistance(float kilometers) noexcept;

    // 행성 반지름(km)이다. 오류: [MinPlanetRadius, MaxPlanetRadius] 밖·비유한.
    float PlanetRadius() const noexcept {
        return planetRadius_;
    }

    Result<void> SetPlanetRadius(float kilometers) noexcept;

    // 지면 albedo(sRGB 8 bit — 기본 170, 선형 약 0.4)다.
    Color GroundAlbedo() const noexcept {
        return groundAlbedo_;
    }

    Result<void> SetGroundAlbedo(Color albedo) noexcept;

    // 구름 매질 머티리얼(Volume 영역)이다. 없으면 구름을 그리지 않는다.
    const SoftObjectRef<Object>& Material() const noexcept {
        return material_;
    }

    // 오류: 참조 검사 실패.
    Result<void> SetMaterial(const SoftObjectRef<Object>& material) noexcept;

    bool UsesPerSampleAtmosphericLightTransmittance() const noexcept {
        return usePerSampleAtmosphericLightTransmittance_;
    }

    Result<void> SetUsePerSampleAtmosphericLightTransmittance(bool use) noexcept;

    // 구름 아래 sky light 가림(0 — 없음, 1 — 전부)이다. 오류: [0, 1] 밖·비유한.
    float SkyLightCloudBottomOcclusion() const noexcept {
        return skyLightCloudBottomOcclusion_;
    }

    Result<void> SetSkyLightCloudBottomOcclusion(float occlusion) noexcept;

    // 표본 수 배율 넷(view·반사 view·그림자·반사 그림자)이다. 오류: MinSampleCountScale
    // 미만·비유한.
    float ViewSampleCountScale() const noexcept {
        return viewSampleCountScale_;
    }

    Result<void> SetViewSampleCountScale(float scale) noexcept;

    float ReflectionViewSampleCountScale() const noexcept {
        return reflectionViewSampleCountScale_;
    }

    Result<void> SetReflectionViewSampleCountScale(float scale) noexcept;

    float ShadowViewSampleCountScale() const noexcept {
        return shadowViewSampleCountScale_;
    }

    Result<void> SetShadowViewSampleCountScale(float scale) noexcept;

    float ShadowReflectionViewSampleCountScale() const noexcept {
        return shadowReflectionViewSampleCountScale_;
    }

    Result<void> SetShadowReflectionViewSampleCountScale(float scale) noexcept;

    // 광원 쪽 그림자 추적 거리(km)다. 오류: MinShadowTracingDistance 미만·비유한.
    float ShadowTracingDistance() const noexcept {
        return shadowTracingDistance_;
    }

    Result<void> SetShadowTracingDistance(float kilometers) noexcept;

    // 투과율이 이보다 작아지면 추적을 멈춘다. 오류: [0, 1] 밖·비유한.
    float StopTracingTransmittanceThreshold() const noexcept {
        return stopTracingTransmittanceThreshold_;
    }

    Result<void> SetStopTracingTransmittanceThreshold(float threshold) noexcept;

    // 공중 원근 Rayleigh·Mie의 시작·fade 거리(km)다. 오류: 음수·비유한.
    float AerialPerspectiveRayleighScatteringStartDistance() const noexcept {
        return aerialPerspectiveRayleighScatteringStartDistance_;
    }

    Result<void> SetAerialPerspectiveRayleighScatteringStartDistance(float kilometers) noexcept;

    float AerialPerspectiveRayleighScatteringFadeDistance() const noexcept {
        return aerialPerspectiveRayleighScatteringFadeDistance_;
    }

    Result<void> SetAerialPerspectiveRayleighScatteringFadeDistance(float kilometers) noexcept;

    float AerialPerspectiveMieScatteringStartDistance() const noexcept {
        return aerialPerspectiveMieScatteringStartDistance_;
    }

    Result<void> SetAerialPerspectiveMieScatteringStartDistance(float kilometers) noexcept;

    float AerialPerspectiveMieScatteringFadeDistance() const noexcept {
        return aerialPerspectiveMieScatteringFadeDistance_;
    }

    Result<void> SetAerialPerspectiveMieScatteringFadeDistance(float kilometers) noexcept;

    bool IsHoldout() const noexcept {
        return holdout_;
    }

    Result<void> SetHoldout(bool holdout) noexcept;

    bool RendersInMainPass() const noexcept {
        return renderInMainPass_;
    }

    Result<void> SetRenderInMainPass(bool render) noexcept;

    bool IsVisibleInRealTimeSkyCaptures() const noexcept {
        return visibleInRealTimeSkyCaptures_;
    }

    Result<void> SetVisibleInRealTimeSkyCaptures(bool visible) noexcept;

    // 머티리얼이 구름을 흘려보내는 속도(world, cm/s)다. 구름을 움직이지는 않는다: 여러 프레임에
    // 걸쳐 모으는 구름 결과가 지난 프레임의 구름을 제자리에서 찾는 데만 쓴다. 0이면(기본) 구름이
    // 가만히 있다고 본다. 머티리얼의 바람과 다르면 빠르게 흐르는 구름의 가장자리에 자국이 끌린다.
    // UE에는 없는 값이다.
    //   (void)cloud.SetWindVelocity(Vec3d(-9000.0, 0.0, 0.0)); // -X로 초속 90 m
    // 오류: 비유한.
    const Vec3d& WindVelocity() const noexcept {
        return windVelocity_;
    }

    Result<void> SetWindVelocity(const Vec3d& velocity) noexcept;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 값이 바뀌었으면 렌더 장면 항목을 다시 보내게 한다.
    void MarkCloudValuesDirty() noexcept;
    // 유한하고 [minimum, maximum] 안이면 넣는다(바뀌면 dirty).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "layerBottomAltitude",
                   Edit, Category = "Layer", SliderMin = 0, SliderMax = 20, Units = "Kilometers",
                   Help = "Altitude of the bottom of the cloud layer.")
    float layerBottomAltitude_ = DefaultLayerBottomAltitude;
    ROCKS_SETTER(AssignLayerBottomAltitude, layerBottomAltitude_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "layerHeight", Edit,
                   Category = "Layer", Min = 0.1, SliderMax = 20, Units = "Kilometers",
                   Help = "Height of the cloud layer.")
    float layerHeight_ = DefaultLayerHeight;
    ROCKS_SETTER(AssignLayerHeight, layerHeight_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "tracingStartMaxDistance", Edit, Category = "Layer", Min = 1,
                   SliderMin = 100, SliderMax = 500, Units = "Kilometers",
                   Help = "Clouds whose layer entry is farther than this are not traced.")
    float tracingStartMaxDistance_ = DefaultTracingStartMaxDistance;
    ROCKS_SETTER(AssignTracingStartMaxDistance, tracingStartMaxDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "tracingStartDistanceFromCamera", Edit, Category = "Layer", Min = 0,
                   SliderMax = 100, Units = "Kilometers",
                   Help = "Tracing starts this far from the camera.")
    float tracingStartDistanceFromCamera_ = 0.0f;
    ROCKS_SETTER(AssignTracingStartDistanceFromCamera, tracingStartDistanceFromCamera_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "tracingMaxDistanceMode", Edit, Category = "Layer",
                   Help = "Where the tracing max distance is measured from.")
    VolumetricCloudTracingMaxDistanceMode tracingMaxDistanceMode_ =
        VolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
    ROCKS_SETTER(AssignTracingMaxDistanceMode, tracingMaxDistanceMode_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "tracingMaxDistance",
                   Edit, Category = "Layer", Min = 0.1, SliderMin = 1, SliderMax = 500,
                   Units = "Kilometers", Help = "Maximum traced distance.")
    float tracingMaxDistance_ = DefaultTracingMaxDistance;
    ROCKS_SETTER(AssignTracingMaxDistance, tracingMaxDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "planetRadius", Edit,
                   Category = "Planet", Min = 0.1, Max = 10000, SliderMin = 100, SliderMax = 7000,
                   Units = "Kilometers", Help = "Radius of the planet the cloud layer surrounds.")
    float planetRadius_ = DefaultPlanetRadius;
    ROCKS_SETTER(AssignPlanetRadius, planetRadius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "groundAlbedo", Edit,
                   Category = "Planet", Help = "Albedo of the ground under the clouds.")
    Color groundAlbedo_ = Color(DefaultGroundAlbedo, DefaultGroundAlbedo, DefaultGroundAlbedo);
    ROCKS_SETTER(AssignGroundAlbedo, groundAlbedo_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "material", Edit,
                   Category = "Cloud Material",
                   Help = "Volume material that defines the cloud medium.")
    SoftObjectRef<Object> material_;
    ROCKS_SETTER(AssignMaterial, material_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "usePerSampleAtmosphericLightTransmittance", Edit,
                   Category = "Cloud Tracing",
                   Help = "Evaluate the atmospheric light transmittance at every sample.")
    bool usePerSampleAtmosphericLightTransmittance_ = false;
    ROCKS_SETTER(AssignUsePerSampleAtmosphericLightTransmittance,
                 usePerSampleAtmosphericLightTransmittance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "skyLightCloudBottomOcclusion", Edit, Category = "Cloud Tracing", Min = 0,
                   Max = 1,
                   Help = "How much the sky light is occluded at the bottom of the clouds.")
    float skyLightCloudBottomOcclusion_ = DefaultSkyLightCloudBottomOcclusion;
    ROCKS_SETTER(AssignSkyLightCloudBottomOcclusion, skyLightCloudBottomOcclusion_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "viewSampleCountScale",
                   Edit, Category = "Cloud Tracing", Min = 0.05, SliderMax = 8,
                   Help = "Scale of the view ray sample count.")
    float viewSampleCountScale_ = 1.0f;
    ROCKS_SETTER(AssignViewSampleCountScale, viewSampleCountScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "reflectionViewSampleCountScale", Edit, Category = "Cloud Tracing",
                   Min = 0.05, SliderMax = 8,
                   Help = "Scale of the sample count in reflection views.")
    float reflectionViewSampleCountScale_ = 1.0f;
    ROCKS_SETTER(AssignReflectionViewSampleCountScale, reflectionViewSampleCountScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "shadowViewSampleCountScale", Edit, Category = "Cloud Tracing",
                   Min = 0.05, SliderMax = 8, Help = "Scale of the shadow ray sample count.")
    float shadowViewSampleCountScale_ = 1.0f;
    ROCKS_SETTER(AssignShadowViewSampleCountScale, shadowViewSampleCountScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "shadowReflectionViewSampleCountScale", Edit, Category = "Cloud Tracing",
                   Min = 0.05, SliderMax = 8,
                   Help = "Scale of the shadow ray sample count in reflection views.")
    float shadowReflectionViewSampleCountScale_ = 1.0f;
    ROCKS_SETTER(AssignShadowReflectionViewSampleCountScale, shadowReflectionViewSampleCountScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "shadowTracingDistance",
                   Edit, Category = "Cloud Tracing", Min = 0.01, SliderMin = 0.1, SliderMax = 50,
                   Units = "Kilometers",
                   Help = "Distance traced toward the light for cloud self shadowing.")
    float shadowTracingDistance_ = DefaultShadowTracingDistance;
    ROCKS_SETTER(AssignShadowTracingDistance, shadowTracingDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "stopTracingTransmittanceThreshold", Edit, Category = "Cloud Tracing",
                   Min = 0, Max = 1,
                   Help = "Tracing stops when the transmittance falls below this value.")
    float stopTracingTransmittanceThreshold_ = DefaultStopTracingTransmittanceThreshold;
    ROCKS_SETTER(AssignStopTracingTransmittanceThreshold, stopTracingTransmittanceThreshold_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "aerialPerspectiveRayleighScatteringStartDistance", Edit,
                   Category = "Art Direction", Min = 0, SliderMax = 100, Units = "Kilometers",
                   Help = "Distance at which Rayleigh aerial perspective starts on clouds.")
    float aerialPerspectiveRayleighScatteringStartDistance_ = 0.0f;
    ROCKS_SETTER(AssignAerialPerspectiveRayleighScatteringStartDistance,
                 aerialPerspectiveRayleighScatteringStartDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "aerialPerspectiveRayleighScatteringFadeDistance", Edit,
                   Category = "Art Direction", Min = 0, SliderMax = 100, Units = "Kilometers",
                   Help = "Distance over which Rayleigh aerial perspective fades in.")
    float aerialPerspectiveRayleighScatteringFadeDistance_ = 0.0f;
    ROCKS_SETTER(AssignAerialPerspectiveRayleighScatteringFadeDistance,
                 aerialPerspectiveRayleighScatteringFadeDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "aerialPerspectiveMieScatteringStartDistance", Edit,
                   Category = "Art Direction", Min = 0, SliderMax = 100, Units = "Kilometers",
                   Help = "Distance at which Mie aerial perspective starts on clouds.")
    float aerialPerspectiveMieScatteringStartDistance_ = 0.0f;
    ROCKS_SETTER(AssignAerialPerspectiveMieScatteringStartDistance,
                 aerialPerspectiveMieScatteringStartDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "aerialPerspectiveMieScatteringFadeDistance", Edit,
                   Category = "Art Direction", Min = 0, SliderMax = 100, Units = "Kilometers",
                   Help = "Distance over which Mie aerial perspective fades in.")
    float aerialPerspectiveMieScatteringFadeDistance_ = 0.0f;
    ROCKS_SETTER(AssignAerialPerspectiveMieScatteringFadeDistance,
                 aerialPerspectiveMieScatteringFadeDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "holdout", Edit,
                   Advanced, Category = "Rendering", Help = "Render the clouds as a holdout.")
    bool holdout_ = false;
    ROCKS_SETTER(AssignHoldout, holdout_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "renderInMainPass",
                   Edit, Advanced, Category = "Rendering",
                   Help = "Render the clouds in the main view.")
    bool renderInMainPass_ = true;
    ROCKS_SETTER(AssignRenderInMainPass, renderInMainPass_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty",
                   Name = "visibleInRealTimeSkyCaptures", Edit, Advanced, Category = "Rendering",
                   Help = "Render the clouds in real time sky captures.")
    bool visibleInRealTimeSkyCaptures_ = true;
    ROCKS_SETTER(AssignVisibleInRealTimeSkyCaptures, visibleInRealTimeSkyCaptures_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCloudValuesDirty", Name = "windVelocity", Edit,
                   Category = "Rendering",
                   Help = "Velocity, in centimeters per second, at which the material moves the "
                          "clouds. It does not move them: it lets the frames accumulated over time "
                          "follow the clouds. Leave it at zero when the material has no wind.")
    Vec3d windVelocity_;
    ROCKS_SETTER(AssignWindVelocity, windVelocity_)
    // 렌더 장면 항목(RenderLightScene — generation 0이면 없음)이다.
    ROCKS_NATIVE() uint32 renderCloudIndex_ = 0;
    ROCKS_NATIVE() uint32 renderCloudGeneration_ = 0;
};

} // namespace rocks
