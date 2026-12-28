#include <Renderer/RenderLightTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/IntersectionContainment.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyAtmosphere.h>

namespace rocks::render {

namespace {

bool IsFinite(const Vec3d& value) noexcept {
    return value.IsFinite();
}

// 단위·수직 판정 허용 오차다(게임 lane의 double 회전 행렬 열 — 넉넉하다).
constexpr double DirectionTolerance = 1e-3;

bool IsUnit(const Vec3d& value) noexcept {
    return math::Abs(value.Length() - 1.0) <= DirectionTolerance;
}

bool IsNonNegative(const Vec3d& value) noexcept {
    return value.x >= 0.0 && value.y >= 0.0 && value.z >= 0.0;
}

// direction·tangent가 단위이고 서로 수직인가다.
bool IsFrame(const Vec3d& direction, const Vec3d& tangent) noexcept {
    return IsUnit(direction) && IsUnit(tangent) &&
           math::Abs(Dot(direction, tangent)) <= DirectionTolerance;
}

} // namespace

RenderLightTable::RenderLightTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), descs_(allocator),
      stationaryLightOverlap_(allocator) {
}

const char* RenderLightTable::ValidateDesc(const RenderLightDesc& desc) noexcept {
    if (desc.kind != RenderLightKind::Directional && desc.kind != RenderLightKind::Point &&
        desc.kind != RenderLightKind::Spot && desc.kind != RenderLightKind::Rect) {
        return "unknown light kind";
    }

    if (!IsFinite(desc.position) || !IsFinite(desc.direction) || !IsFinite(desc.tangent) ||
        !IsFinite(desc.color) || !math::IsFinite(desc.attenuationRadius) ||
        !math::IsFinite(desc.falloffExponent) || !math::IsFinite(desc.cosOuterCone) ||
        !math::IsFinite(desc.invCosConeDifference) || !math::IsFinite(desc.sourceRadius) ||
        !math::IsFinite(desc.softSourceRadius) || !math::IsFinite(desc.sourceLength) ||
        !math::IsFinite(desc.specularScale) || !math::IsFinite(desc.diffuseScale) ||
        !math::IsFinite(desc.indirectLightingScale) || !math::IsFinite(desc.maxDrawDistance) ||
        !math::IsFinite(desc.maxDistanceFadeRange)) {
        return "light values are not finite";
    }

    if (!IsFrame(desc.direction, desc.tangent)) {
        return "light direction and tangent are not perpendicular unit vectors";
    }

    if ((desc.lightingChannels & ~RenderLightChannelMask) != 0) {
        return "light lighting channels are out of range";
    }

    if (!IsNonNegative(desc.color)) {
        return "light color is negative";
    }

    if (desc.sourceRadius < 0.0f || desc.softSourceRadius < 0.0f || desc.sourceLength < 0.0f ||
        desc.falloffExponent < 0.0f) {
        return "light size or falloff exponent is negative";
    }

    if (desc.kind != RenderLightKind::Directional && desc.attenuationRadius <= 0.0) {
        return "local light attenuation radius is not positive";
    }

    if (!math::IsFinite(desc.shadowBias) || !math::IsFinite(desc.shadowSlopeBias) ||
        !math::IsFinite(desc.shadowResolutionScale) || !math::IsFinite(desc.shadowSharpen) ||
        !math::IsFinite(desc.dynamicShadowDistance) ||
        !math::IsFinite(desc.cascadeDistributionExponent) ||
        !math::IsFinite(desc.cascadeTransitionFraction) ||
        !math::IsFinite(desc.shadowCascadeBiasDistribution) ||
        !math::IsFinite(desc.shadowSourceAngleFactor)) {
        return "light shadow values are not finite";
    }

    if (desc.shadowBias < 0.0f || desc.shadowBias > RenderLightMaxShadowBias ||
        desc.shadowSlopeBias < 0.0f || desc.shadowSlopeBias > RenderLightMaxShadowBias ||
        !(desc.shadowResolutionScale > 0.0f) || desc.shadowSharpen < 0.0f ||
        desc.shadowSharpen > 1.0f || desc.dynamicShadowDistance < 0.0 ||
        desc.dynamicShadowCascades > RenderLightMaxShadowCascades ||
        desc.cascadeDistributionExponent < RenderLightMinCascadeDistributionExponent ||
        desc.cascadeDistributionExponent > RenderLightMaxCascadeDistributionExponent ||
        desc.cascadeTransitionFraction < 0.0f ||
        desc.cascadeTransitionFraction > RenderLightMaxCascadeTransitionFraction ||
        desc.shadowCascadeBiasDistribution < 0.0f || desc.shadowCascadeBiasDistribution > 1.0f ||
        desc.rayShadowSamples == 0 || desc.rayShadowSamples > RenderLightMaxRayShadowSamples ||
        desc.shadowSourceAngleFactor < 0.0f) {
        return "light shadow values are out of range";
    }

    if (desc.shadowMapChannel < RenderNoShadowMapChannel ||
        desc.shadowMapChannel >= RenderShadowMapChannelCount) {
        return "light shadow map channel is out of range";
    }

    if (desc.kind == RenderLightKind::Spot &&
        (desc.cosOuterCone < -1.0f || desc.cosOuterCone > 1.0f ||
         desc.invCosConeDifference <= 0.0f)) {
        return "spot cone is out of range";
    }

    // 셰이더는 종류와 무관하게 원뿔 감쇠를 곱한다(UE) — point는 원뿔이 늘 1인 값이어야 한다.
    if (desc.kind == RenderLightKind::Point &&
        (desc.cosOuterCone != RenderPointLightCosOuterCone ||
         desc.invCosConeDifference != RenderPointLightInvCosConeDifference)) {
        return "point light cone is not the point default";
    }

    if (desc.kind == RenderLightKind::Directional &&
        (desc.sourceRadius > 1.0f || desc.softSourceRadius > 1.0f)) {
        return "directional source angle sine is above one";
    }

    // 캡슐 길이는 local 광원만이다(UE directional proxy의 SourceLength는 0 — 32.14절 RS9e1).
    if (desc.kind == RenderLightKind::Directional && desc.sourceLength != 0.0f) {
        return "directional light source length is not zero";
    }

    // 광원 함수(32.14.7절 RS9e4): 축척 성분 > 0, fade > 0, 끈 밝기 ≥ 0, cone tan ≥ 0(rect만 0
    // 아님).
    if (!(desc.lightFunctionScale.x > 0.0) || !(desc.lightFunctionScale.y > 0.0) ||
        !(desc.lightFunctionScale.z > 0.0) || !math::IsFinite(desc.lightFunctionScale.x) ||
        !math::IsFinite(desc.lightFunctionScale.y) || !math::IsFinite(desc.lightFunctionScale.z) ||
        !(desc.lightFunctionFadeDistance > 0.0f) ||
        !math::IsFinite(desc.lightFunctionFadeDistance) ||
        !(desc.lightFunctionDisabledBrightness >= 0.0f) ||
        !math::IsFinite(desc.lightFunctionDisabledBrightness) ||
        !(desc.lightFunctionConeTan >= 0.0f) || !math::IsFinite(desc.lightFunctionConeTan) ||
        (desc.kind != RenderLightKind::Rect && desc.lightFunctionConeTan != 0.0f)) {
        return "light function values are out of range";
    }

    // rect(32.14절 RS9e2b — UE FRectLightSceneProxy 범위): 역제곱, 원뿔은 point 값(UE spot 각 (−2,
    // 1)), 반 크기 ≥ 0.5, 부드러운 반경 0, barn door cos ∈ [cos 88°, 1]·길이 ≥ 0.1.
    if (desc.kind == RenderLightKind::Rect) {
        if (desc.falloffExponent != 0.0f || desc.cosOuterCone != RenderPointLightCosOuterCone ||
            desc.invCosConeDifference != RenderPointLightInvCosConeDifference) {
            return "rect light is not inverse squared with the point cone";
        }

        if (desc.sourceRadius < RenderRectLightMinHalfExtent ||
            desc.sourceLength < RenderRectLightMinHalfExtent || desc.softSourceRadius != 0.0f) {
            return "rect light extent is out of range";
        }

        if (!math::IsFinite(desc.rectBarnCosAngle) || !math::IsFinite(desc.rectBarnLength) ||
            desc.rectBarnCosAngle < RenderRectLightMinBarnCosAngle ||
            desc.rectBarnCosAngle > 1.0f || desc.rectBarnLength < RenderRectLightMinBarnLength) {
            return "rect light barn door is out of range";
        }
    }

    return nullptr;
}

Result<void> RenderLightTable::Reserve(const SceneChangeList& changes) noexcept {
    usize rows = alive_.Size();
    for (const RenderLightAdd& add : changes.lightAdds) {
        const uint32 index = add.id.slot.index;
        if (!add.id.IsNull() && index < RenderIdIndexLimit && index + usize{1} > rows) {
            rows = index + usize{1};
        }
    }

    if (changes.stationaryLightOverlapChanged) {
        const usize lights = changes.stationaryLightOverlap.Size();
        if (auto reserved = stationaryLightOverlap_.TryEnsureCapacity(lights); !reserved) {
            return reserved;
        }
    }

    if (rows == alive_.Size()) {
        return Result<void>::Success();
    }

    // 세 열의 용량을 모두 확보한 뒤 크기를 바꾼다(부분 실패로 열 크기가 어긋나지 않는다).
    if (auto reserved = generations_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = alive_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = descs_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    (void)generations_.TryResize(rows);
    (void)alive_.TryResize(rows);
    (void)descs_.TryResize(rows);
    return Result<void>::Success();
}

bool RenderLightTable::IsLive(RenderLightId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

const RenderLightDesc* RenderLightTable::Find(RenderLightId id) const noexcept {
    return IsLive(id) ? &descs_[id.slot.index] : nullptr;
}

void RenderLightTable::Violation(const char* command, RenderLightId id,
                                 const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render light {Command} ignored for light {Index}:{Generation}: {Reason}", command,
               id.slot.index, id.slot.generation, reason);
}

void RenderLightTable::Apply(const SceneChangeList& changes) noexcept {
    for (const RenderLightId id : changes.lightRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "light id is not live");
            continue;
        }

        alive_[id.slot.index] = false;
        --liveCount_;
    }

    for (const RenderLightAdd& add : changes.lightAdds) {
        const uint32 row = add.id.slot.index;
        if (add.id.IsNull() || row >= alive_.Size()) {
            Violation("add", add.id, "null light id or index exceeds RenderIdIndexLimit");
            continue;
        }

        if (alive_[row]) {
            Violation("add", add.id, "light index is already live");
            continue;
        }

        if (add.id.slot.generation <= generations_[row]) {
            Violation("add", add.id, "generation is not newer than the removed light");
            continue;
        }

        if (const char* reason = ValidateDesc(add.desc)) {
            Violation("add", add.id, reason);
            continue;
        }

        generations_[row] = add.id.slot.generation;
        alive_[row] = true;
        descs_[row] = add.desc;
        ++liveCount_;
    }

    for (const RenderLightUpdate& update : changes.lightUpdates) {
        if (!IsLive(update.id)) {
            Violation("update", update.id, "light id is not live");
            continue;
        }

        if (const char* reason = ValidateDesc(update.desc)) {
            Violation("update", update.id, reason);
            continue;
        }

        descs_[update.id.slot.index] = update.desc;
    }

    for (const RenderLightTransform& transform : changes.lightTransforms) {
        if (!IsLive(transform.id)) {
            Violation("transform", transform.id, "light id is not live");
            continue;
        }

        if (!IsFinite(transform.position) || !IsFinite(transform.direction) ||
            !IsFinite(transform.tangent) || !IsFrame(transform.direction, transform.tangent)) {
            Violation("transform", transform.id,
                      "light transform is not finite or not a perpendicular unit frame");
            continue;
        }

        RenderLightDesc& desc = descs_[transform.id.slot.index];
        desc.position = transform.position;
        desc.direction = transform.direction;
        desc.tangent = transform.tangent;
    }

    if (changes.fogChanged) {
        fog_ = changes.fog;
    }

    if (changes.skyAtmosphereChanged) {
        const RenderSkyAtmosphereDesc& atmosphere = changes.skyAtmosphere;
        const bool valid =
            !atmosphere.present ||
            (atmosphere.bottomRadiusKm > 0.0f &&
             atmosphere.topRadiusKm > atmosphere.bottomRadiusKm &&
             IsFinite(atmosphere.rayleighScattering) && IsFinite(atmosphere.mieExtinction) &&
             IsFinite(atmosphere.absorptionExtinction) && IsFinite(atmosphere.planetCenterKm) &&
             IsNonNegative(atmosphere.rayleighScattering) &&
             IsNonNegative(atmosphere.mieScattering) && IsNonNegative(atmosphere.mieAbsorption) &&
             IsNonNegative(atmosphere.absorptionExtinction));
        if (!valid) {
            Violation(
                "sky atmosphere", RenderLightId{},
                "sky atmosphere radii or coefficients are not finite, ordered and non-negative");
        } else {
            atmosphere_ = atmosphere;
        }
    }

    if (changes.volumetricCloudChanged) {
        if (const char* reason = ValidateVolumetricCloud(changes.volumetricCloud)) {
            Violation("volumetric cloud", RenderLightId{}, reason);
        } else {
            cloud_ = changes.volumetricCloud;
        }
    }

    if (changes.skyLightChanged) {
        const RenderSkyLightDesc& sky = changes.skyLight;
        if (!IsFinite(sky.color) || !IsFinite(sky.lowerHemisphereColor) ||
            !IsNonNegative(sky.color) || !IsNonNegative(sky.lowerHemisphereColor)) {
            Violation("sky light", RenderLightId{}, "sky light color is not finite or negative");
        } else if (!IsFinite(sky.capturePosition) ||
                   !(sky.lowerHemisphereCoverage == sky.lowerHemisphereCoverage) ||
                   sky.cubemapResolution == 0) {
            Violation("sky light", RenderLightId{},
                      "sky light capture position, lower hemisphere coverage or cubemap "
                      "resolution is invalid");
        } else if (const char* reason = ValidateSkyLightCloudAo(sky)) {
            Violation("sky light", RenderLightId{}, reason);
        } else {
            skyLight_ = sky;
        }
    }

    if (changes.stationaryLightOverlapChanged) {
        ApplyStationaryLightOverlap(changes);
    }

    RefreshAtmosphereLights();
}

void RenderLightTable::ApplyStationaryLightOverlap(const SceneChangeList& changes) noexcept {
    for (const RenderOverlapLight& light : changes.stationaryLightOverlap) {
        if (const char* reason = ValidateOverlapLight(light)) {
            Violation("stationary light overlap", RenderLightId{}, reason);
            return;
        }
    }

    hasStationaryLightOverlap_ = changes.hasStationaryLightOverlap;
    stationaryLightOverlap_.Clear();
    if (hasStationaryLightOverlap_) {
        // 자리는 Reserve가 잡았다.
        (void)stationaryLightOverlap_.TryAppend(changes.stationaryLightOverlap);
    }
}

const char* RenderLightTable::ValidateOverlapLight(const RenderOverlapLight& light) noexcept {
    if (light.kind > RenderLightKind::Rect) {
        return "overlap light kind is unknown";
    }

    if (light.shadowMapChannel < RenderNoShadowMapChannel ||
        light.shadowMapChannel >= RenderShadowMapChannelCount) {
        return "overlap light shadow map channel is outside [-1, 3]";
    }

    const bool isLocal = light.kind != RenderLightKind::Directional;
    if (isLocal && (!IsFinite(light.position) || !math::IsFinite(light.attenuationRadius) ||
                    !(light.attenuationRadius > 0.0))) {
        return "overlap light position is not finite or attenuation radius is not positive";
    }

    if (light.kind == RenderLightKind::Spot &&
        (!IsFinite(light.direction) || !IsUnit(light.direction) ||
         !(light.cosOuterConeAngle >= 0.0f && light.cosOuterConeAngle <= 1.0f))) {
        return "overlap spot light direction is not a unit vector or cone cosine is outside [0, 1]";
    }

    return nullptr;
}

const char* RenderLightTable::ValidateSkyLightCloudAo(const RenderSkyLightDesc& sky) noexcept {
    const char* reason = nullptr;
    if (!math::IsFinite(sky.cloudAmbientOcclusionStrength) ||
        sky.cloudAmbientOcclusionStrength < 0.0f) {
        reason = "sky light cloud ambient occlusion strength is not finite or negative";
    } else if (!math::IsFinite(sky.cloudAmbientOcclusionExtentKm) ||
               sky.cloudAmbientOcclusionExtentKm < MinSkyLightCloudAoExtentKm) {
        reason = "sky light cloud ambient occlusion extent is not finite or below 1 km";
    } else if (!math::IsFinite(sky.cloudAmbientOcclusionMapResolutionScale) ||
               sky.cloudAmbientOcclusionMapResolutionScale < MinSkyLightCloudAoMapResolutionScale) {
        reason = "sky light cloud ambient occlusion map resolution scale is not finite or below "
                 "0.25";
    } else if (!math::IsFinite(sky.cloudAmbientOcclusionApertureScale) ||
               sky.cloudAmbientOcclusionApertureScale < 0.0f ||
               sky.cloudAmbientOcclusionApertureScale > 1.0f) {
        reason = "sky light cloud ambient occlusion aperture scale is outside [0, 1]";
    }

    return reason;
}

const char*
RenderLightTable::ValidateVolumetricCloud(const RenderVolumetricCloudDesc& cloud) noexcept {
    if (!cloud.present) {
        return nullptr;
    }

    const float distances[] = {cloud.layerBottomAltitudeKm,
                               cloud.tracingStartDistanceFromCameraKm,
                               cloud.aerialPerspectiveRayleighScatteringStartDistanceKm,
                               cloud.aerialPerspectiveRayleighScatteringFadeDistanceKm,
                               cloud.aerialPerspectiveMieScatteringStartDistanceKm,
                               cloud.aerialPerspectiveMieScatteringFadeDistanceKm};
    for (usize index = 0; index < sizeof(distances) / sizeof(distances[0]); ++index) {
        if (!math::IsFinite(distances[index]) || (index > 0 && distances[index] < 0.0f)) {
            return "volumetric cloud altitude or distances are not finite or negative";
        }
    }

    const float positives[] = {cloud.layerHeightKm,
                               cloud.tracingStartMaxDistanceKm,
                               cloud.tracingMaxDistanceKm,
                               cloud.planetRadiusKm,
                               cloud.viewSampleCountScale,
                               cloud.reflectionViewSampleCountScale,
                               cloud.shadowViewSampleCountScale,
                               cloud.shadowReflectionViewSampleCountScale,
                               cloud.shadowTracingDistanceKm};
    for (const float value : positives) {
        if (!math::IsFinite(value) || !(value > 0.0f)) {
            return "volumetric cloud height, distances, planet radius or sample count scales "
                   "are not finite and positive";
        }
    }

    if (!(cloud.skyLightCloudBottomOcclusion >= 0.0f &&
          cloud.skyLightCloudBottomOcclusion <= 1.0f) ||
        !(cloud.stopTracingTransmittanceThreshold >= 0.0f &&
          cloud.stopTracingTransmittanceThreshold <= 1.0f)) {
        return "volumetric cloud occlusion or transmittance threshold is outside [0, 1]";
    }

    if (!IsFinite(cloud.groundAlbedo) || !IsNonNegative(cloud.groundAlbedo)) {
        return "volumetric cloud ground albedo is not finite or negative";
    }

    if (!IsFinite(cloud.windVelocity)) {
        return "volumetric cloud wind velocity is not finite";
    }

    if (cloud.tracingMaxDistanceMode !=
            RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint &&
        cloud.tracingMaxDistanceMode !=
            RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView) {
        return "volumetric cloud tracing max distance mode is unknown";
    }

    return nullptr;
}

const RenderLightDesc* RenderLightTable::AtmosphereLight(uint32 index) const noexcept {
    if (index >= RenderAtmosphereLightCount || atmosphereRows_[index] == NoAtmosphereLightRow) {
        return nullptr;
    }

    return &descs_[atmosphereRows_[index]];
}

const RenderLightDesc* RenderLightTable::FirstDirectionalLight() const noexcept {
    // view directional 목록의 첫 광원과 같은 순서다(우선순위 높은 순, 같으면 행 순 —
    // GatherViewLights).
    const RenderLightDesc* first = nullptr;
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        const RenderLightDesc& desc = descs_[row];
        if (!alive_[row] || desc.kind != RenderLightKind::Directional || desc.directLightingBaked) {
            continue;
        }

        if (first == nullptr || desc.forwardShadingPriority > first->forwardShadingPriority) {
            first = &desc;
        }
    }

    return first;
}

Vec3d RenderLightTable::AtmosphereLightIlluminanceOnGround(uint32 index) const noexcept {
    if (index >= RenderAtmosphereLightCount || atmosphereRows_[index] == NoAtmosphereLightRow) {
        return Vec3d();
    }

    return LightingColor(atmosphereRows_[index]);
}

Vec3d RenderLightTable::AtmosphereLightIlluminanceOuterSpace(uint32 index) const noexcept {
    if (index >= RenderAtmosphereLightCount || atmosphereRows_[index] == NoAtmosphereLightRow) {
        return Vec3d();
    }

    return descs_[atmosphereRows_[index]].color;
}

Vec3d RenderLightTable::LightingColor(uint32 row) const noexcept {
    const Vec3d& color = descs_[row].color;
    if (!atmosphere_.present) {
        return color;
    }

    for (uint32 index = 0; index < RenderAtmosphereLightCount; ++index) {
        if (atmosphereRows_[index] == row) {
            const Vec3d& transmittance = atmosphereTransmittance_[index];
            return Vec3d(color.x * transmittance.x, color.y * transmittance.y,
                         color.z * transmittance.z);
        }
    }

    return color;
}

void RenderLightTable::RefreshAtmosphereLights() noexcept {
    // 광원 수는 장면 광원 수만큼이지만 대기 광원 후보는 directional뿐이라 행을 직접 훑는다(할당
    // 없이 — SelectSkyAtmosphereLights와 같은 규칙).
    for (uint32 index = 0; index < RenderAtmosphereLightCount; ++index) {
        const RenderLightDesc* best = nullptr;
        uint32 bestRow = NoAtmosphereLightRow;
        for (uint32 row = 0; row < alive_.Size(); ++row) {
            if (!alive_[row]) {
                continue;
            }

            const RenderLightDesc& desc = descs_[row];
            if (desc.kind != RenderLightKind::Directional ||
                desc.atmosphereSunLightIndex != static_cast<int32>(index)) {
                continue;
            }

            // 앞 후보와 이 행 둘에서 고른다(같으면 앞 — 행이 작은 것, null 후보는 건너뛴다).
            const RenderLightDesc* candidates[] = {best, &desc};
            const RenderLightDesc* selected[RenderAtmosphereLightCount] = {};
            SelectSkyAtmosphereLights(Span<const RenderLightDesc* const>(candidates, 2), selected);
            if (selected[index] == &desc) {
                best = &desc;
                bestRow = row;
            }
        }

        atmosphereRows_[index] = bestRow;
        atmosphereTransmittance_[index] =
            best != nullptr && atmosphere_.present
                ? ComputeSkyTransmittanceAtGround(atmosphere_, best->direction)
                : Vec3d(1.0, 1.0, 1.0);
    }
}

LocalLightFade ComputeLocalLightFade(const RenderView& view, const RenderLightDesc& light,
                                     const LightDistanceSettings& settings) noexcept {
    // UE LightRendering.cpp GetLightFadeFactor와 SceneVisibility.cpp의 광원 판정이다.
    constexpr double MaxScreenRadiusPerCentimeter = 0.0002;
    constexpr double SizeFadeSlope = 6.0;
    constexpr double MinFadeRange = 0.001;
    LocalLightFade fade;
    if (light.kind == RenderLightKind::Directional) {
        return fade;
    }

    const HeterogeneousVolumeLightSphere bounds = HeterogeneousVolumeLightBoundingSphere(light);
    const double distanceSquared = (bounds.center - view.cameraLocation).LengthSquared();
    const double sizeScale =
        math::Min(MaxScreenRadiusPerCentimeter,
                  static_cast<double>(settings.minScreenRadius) / bounds.radius) *
        view.lodDistanceFactor;
    const double size = sizeScale * sizeScale * distanceSquared;
    const double sizeFade = math::Clamp(SizeFadeSlope - SizeFadeSlope * size, 0.0, 1.0);
    const bool limited = light.maxDrawDistance > 0.0f;
    const double maxDistance =
        static_cast<double>(light.maxDrawDistance) * settings.maxDrawDistanceScale;
    const double range = math::Max(MinFadeRange, static_cast<double>(light.maxDistanceFadeRange) *
                                                     settings.maxDrawDistanceScale);
    const double distanceFade =
        limited ? math::Clamp((maxDistance - math::Sqrt(distanceSquared)) / range, 0.0, 1.0) : 1.0;
    fade.factor = static_cast<float>(sizeFade * distanceFade);
    fade.culled = view.projection == ViewProjection::Perspective &&
                  (size >= 1.0 || (limited && distanceSquared >= maxDistance * maxDistance));
    return fade;
}

Result<void>
RenderLightTable::GatherViewLights(const RenderView& view, ViewLights& out,
                                   const LightDistanceSettings& distance) const noexcept {
    out.directional.Clear();
    out.local.Clear();
    out.localFade.Clear();
    out.droppedDirectional = 0;
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (!alive_[row]) {
            continue;
        }

        const RenderLightDesc& desc = descs_[row];
        // 구운 직접광은 라이트맵에 있다(30.6.6절 RS7e1).
        if (desc.directLightingBaked) {
            continue;
        }

        if (desc.kind == RenderLightKind::Directional) {
            if (auto pushed = out.directional.TryPushBack(row); !pushed) {
                return pushed;
            }

            continue;
        }

        // 감쇠 구가 frustum(translated world — 카메라 상대)과 겹치면 가시다. 원근은 카메라에서
        // 만나는 옆 평면 넷이라 뒤쪽 구는 빠지고 카메라를 감싼 구는 남는다. 직교는 옆 넷과 far라
        // 카메라 뒤는 보수적으로 남고 far 너머가 빠진다.
        const Sphere<double> sphere(desc.position - view.cameraLocation, desc.attenuationRadius);
        const Containment containment = ClassifyContainment(view.frustum, sphere);
        if (containment != Containment::Inside && containment != Containment::Intersecting) {
            continue;
        }

        const LocalLightFade fade = ComputeLocalLightFade(view, desc, distance);
        if (fade.culled) {
            continue;
        }

        if (auto pushed = out.local.TryPushBack(row); !pushed) {
            return pushed;
        }

        if (auto pushed = out.localFade.TryPushBack(fade.factor); !pushed) {
            return pushed;
        }
    }

    // directional은 우선순위 높은 순, 같으면 id(행·세대) 순이다(삽입 정렬 — 수가 적다).
    Array<uint32>& directional = out.directional;
    for (usize index = 1; index < directional.Size(); ++index) {
        const uint32 row = directional[index];
        usize slot = index;
        while (slot > 0) {
            const uint32 previous = directional[slot - 1];
            const int32 left = descs_[previous].forwardShadingPriority;
            const int32 right = descs_[row].forwardShadingPriority;
            const bool before = right > left || (right == left && row < previous);
            if (!before) {
                break;
            }

            directional[slot] = previous;
            --slot;
        }

        directional[slot] = row;
    }

    if (directional.Size() > RendererMaxDirectionalLights) {
        out.droppedDirectional =
            static_cast<uint32>(directional.Size() - RendererMaxDirectionalLights);
        (void)directional.TryResize(RendererMaxDirectionalLights);
    }

    return Result<void>::Success();
}

} // namespace rocks::render
