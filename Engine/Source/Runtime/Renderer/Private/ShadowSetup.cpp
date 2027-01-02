#include <Renderer/ShadowSetup.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>

// CPU 그림자 설정이다(Docs/Design/Renderer 26.3–26.5절 RS3a). UE 근거는 공개 헤더 주석이다.
namespace rocks::render {

namespace {

// 각기둥·frustum 판정의 계산 오차 여유(cm)다.
constexpr double CasterSlack = 1.0e-6;

// VoxelSun view 원점을 창 외접구 중심에서 광원 공간 x·y texel 한 변으로 snap한다(36.6e절 BW5e).
void SnapVoxelSunShadowOrigin(ShadowViewSetup& setup) noexcept {
    const double step = 2.0 * setup.halfWidth / math::Max(setup.innerResolution, 1u);
    const double x = math::Floor(Dot(setup.cascade.center, setup.axisX) / step) * step;
    const double y = math::Floor(Dot(setup.cascade.center, setup.axisY) / step) * step;
    const double z = Dot(setup.cascade.center, setup.axisZ);
    setup.origin = setup.axisX * x + setup.axisY * y + setup.axisZ * z;
}

uint32 MinU(uint32 a, uint32 b) noexcept {
    return a < b ? a : b;
}

uint32 MaxU(uint32 a, uint32 b) noexcept {
    return a > b ? a : b;
}

double Clamp(double value, double minimum, double maximum) noexcept {
    return value < minimum ? minimum : (value > maximum ? maximum : value);
}

void FillBasis(const ShadowBasis& basis, ShadowViewSetup& out) noexcept {
    out.axisX = basis.x;
    out.axisY = basis.y;
    out.axisZ = basis.z;
}

// 안쪽 해상도에 맞춘 투영의 타일 배율(inner/tile)이다.
double TileScale(const ShadowViewSetup& setup) noexcept {
    return setup.tileResolution == 0
               ? 1.0
               : static_cast<double>(setup.innerResolution) / setup.tileResolution;
}

uint32 FloorPowerOfTwo(uint32 value) noexcept {
    uint32 result = 1;
    while (result <= value / 2) {
        result *= 2;
    }

    return result;
}

uint32 CeilPowerOfTwo(uint64 value) noexcept {
    uint64 result = 1;
    while (result < value) {
        result *= 2;
    }

    return static_cast<uint32>(result);
}

uint32 CeilLogTwo(uint32 value) noexcept {
    uint32 log = 0;
    while (value > 1u && (1u << log) < value) {
        ++log;
    }

    return log;
}

// 그림자 안쪽 해상도 상한(UE MaxShadowResolution − 2·border)이다.
uint32 MaxInnerResolution(const ShadowSettings& settings) noexcept {
    return settings.maxResolution > 2 * ShadowBorder ? settings.maxResolution - 2 * ShadowBorder
                                                     : 1u;
}

// UE ClampShadowResolution: 배율 > 1이면 상한 앞, 아니면 뒤에 곱한다.
double ClampShadowResolution(double unclamped, float resolutionScale, uint32 maxInner) noexcept {
    double clamped = unclamped;
    if (resolutionScale > 1.0f) {
        clamped *= resolutionScale;
    }

    clamped = math::Min(clamped, static_cast<double>(maxInner));
    if (resolutionScale <= 1.0f) {
        clamped *= resolutionScale;
    }

    return clamped;
}

// 물체별 그림자 bias(UE UpdateShaderDepthBias의 per-object directional 갈래 — 사용자 depth bias
// 대신 평균 0.5)다.
void ObjectBias(const RenderLightDesc& light, const ShadowSettings& settings,
                ShadowViewSetup& out) noexcept {
    if (!out.castersReceive) {
        out.depthBias = 0.0f;
        out.slopeBias = 0.0f;
        out.maxSlopeBias = settings.maxSlopeScaleDepthBias;
        return;
    }

    constexpr double AverageUserBias = 0.5;
    constexpr double MaxObjectDepthBias = 0.1;
    double depthBias = settings.objectDepthBias / (2.0 * out.depthRange);
    depthBias *= out.halfWidth / math::Max<double>(out.innerResolution, 1.0) * AverageUserBias;
    depthBias = math::Min(depthBias, MaxObjectDepthBias);
    const double slope =
        static_cast<double>(settings.objectSlopeScaleDepthBias) * light.shadowSlopeBias;
    out.depthBias = static_cast<float>(math::Max(depthBias, 0.0));
    out.slopeBias = static_cast<float>(math::Max(depthBias * slope, 0.0));
    out.maxSlopeBias = settings.maxSlopeScaleDepthBias;
}

// UE CalculateShadowFadeAlpha(ShadowSetup.cpp:534–560).
float ShadowFadeAlpha(double resolution, uint32 fadeResolution, uint32 minResolution,
                      float exponent) noexcept {
    if (resolution > fadeResolution) {
        return 1.0f;
    }

    if (!(resolution > minResolution)) {
        return 0.0f;
    }

    if (minResolution >= fadeResolution) {
        const double ratio = resolution - minResolution;
        return static_cast<float>(
            1.0 - platform::PlatformMath::Pow(ratio, static_cast<double>(exponent)));
    }

    const double inverseRange = 1.0 / (static_cast<double>(fadeResolution) - minResolution);
    const double first = platform::PlatformMath::Pow(inverseRange, static_cast<double>(exponent));
    const double ratio = (resolution - minResolution) * inverseRange;
    return static_cast<float>(
        (platform::PlatformMath::Pow(ratio, static_cast<double>(exponent)) - first) /
        (1.0 - first));
}

// spot·point 면 bias(UE UpdateShaderDepthBias — R/ShadowRendering.cpp:1962–1983 point,
// 2040–2053 spot). spot은 정규화 선형 깊이 단위로 저장 깊이에 더하고, point는 장치 깊이(z/w) 단위로
// 투영 때 수신 쪽에 건다(32.7.6절 — 그림자 depth pass는 point 면에 bias를 넣지 않는다).
void LocalBias(const RenderLightDesc& light, const ShadowSettings& settings,
               ShadowViewSetup& out) noexcept {
    const bool point = out.kind == ShadowViewKind::PointFace;
    const double resolution = math::Max<double>(out.innerResolution, 1.0);
    const double range = math::Max(out.farZ - out.nearZ, 1.0e-3);
    double depthBias =
        point ? settings.pointDepthBias * 512.0 / resolution * 2.0 * light.shadowBias
              : settings.spotDepthBias * 512.0 / (range * resolution) * 2.0 * light.shadowBias;
    depthBias = math::Min(depthBias, 0.1);
    const double slope = static_cast<double>(point ? settings.pointSlopeScaleDepthBias
                                                   : settings.spotSlopeScaleDepthBias) *
                         light.shadowSlopeBias;
    out.depthBias = static_cast<float>(math::Max(depthBias, 0.0));
    out.slopeBias = static_cast<float>(math::Max(depthBias * slope, 0.0));
    out.maxSlopeBias = settings.maxSlopeScaleDepthBias;
}

// 물체별 그림자의 해상도 규칙이다: 원하는 해상도에 곱하는 배율과, 곱한 값이 사라지기 시작하는
// 해상도와 없어지는 해상도다.
struct ObjectResolutionRule {
    double factor;
    uint32 fadeResolution;
    uint32 minResolution;
};

// UE CreatePerObjectProjectedShadow의 해상도와 fade다(ShadowSetup.cpp:3570–3592, 3660, 3729).
LocalShadowResolution ResolveObjectResolution(double screenRadius, float resolutionScale,
                                              const ShadowSettings& settings,
                                              const ObjectResolutionRule& rule) noexcept {
    LocalShadowResolution result;
    const uint32 maxInner = MaxInnerResolution(settings);
    const double clamped =
        ClampShadowResolution(screenRadius * settings.texelsPerPixel, resolutionScale, maxInner);
    // fade는 배율과 상한을 거친 해상도로 계산한다(UE r.Shadow.DoesFadeUseResolutionScale 기본 1).
    const float fade = ShadowFadeAlpha(clamped * rule.factor, rule.fadeResolution,
                                       rule.minResolution, settings.fadeExponent);
    if (fade < ShadowMinFadeAlpha) {
        return result;
    }

    // UE MaxDesiredResolution(정수 — 자름) → 2^(⌈log2⌉ − 1), 상한.
    const uint32 desired =
        MaxU(static_cast<uint32>(clamped), MinU(settings.minResolution, maxInner));
    const uint32 log =
        CeilLogTwo(MaxU(static_cast<uint32>(static_cast<double>(desired) * rule.factor), 1u));
    result.innerResolution = MinU(log > 0 ? (1u << (log - 1)) : 1u, maxInner);
    result.fadeAlpha = fade;
    return result;
}

// 물체별 그림자를 누가 받는가다(셰이더 ObjectShadowWeight — 0 모두, 1 자기만, 2 구운 mask가 없는
// 화소만).
float ObjectReceiverCode(const ShadowViewSetup& setup) noexcept {
    constexpr float SelfOnly = 1.0f;
    constexpr float Preshadow = 2.0f;
    if (setup.casters == ShadowCasterSet::Baked) {
        return Preshadow;
    }

    return setup.selfShadowOnly ? SelfOnly : 0.0f;
}

} // namespace

double CsmSplitDistance(double nearPlane, double distance, double exponent, uint32 cascadeCount,
                        uint32 index) noexcept {
    if (index == 0 || cascadeCount == 0) {
        return nearPlane;
    }

    // UE ComputeAccumulatedScale.
    double scale = 1.0;
    double total = 0.0;
    double accumulated = 0.0;
    for (uint32 cascade = 0; cascade < cascadeCount; ++cascade) {
        if (cascade < index) {
            accumulated += scale;
        }

        total += scale;
        scale *= exponent;
    }

    return nearPlane + accumulated / total * (distance - nearPlane);
}

uint32 ComputeCsmCascades(const RenderView& view, const RenderLightDesc& light,
                          const ShadowSettings& settings,
                          CsmCascade (&out)[MaxShadowCascades]) noexcept {
    if (view.projection != ViewProjection::Perspective) {
        return 0;
    }

    const uint32 count =
        MinU(MinU(light.dynamicShadowCascades, settings.csmMaxCascades), MaxShadowCascades);
    const double distance = light.dynamicShadowDistance * Clamp(settings.distanceScale, 0.0, 2.0);
    const double nearPlane = view.nearPlane;
    if (count == 0 || !(distance > nearPlane)) {
        return 0;
    }

    const double transitionScale = Clamp(settings.csmTransitionScale, 0.0, 2.0);
    const double tanX = 1.0 / view.invTanHalfFov[0];
    const double tanY = 1.0 / view.invTanHalfFov[1];
    // UE ProjectionMatrix.M[2][0]·M[2][1](비대칭 투영 계수).
    // jitter 없는 투영이다(UE GetViewToClipNoAA — TAA jitter로 cascade 구가 흔들리지 않게).
    const double asymmetricX = view.viewToClipNoJitter.At(2, 0);
    const double asymmetricY = view.viewToClipNoJitter.At(2, 1);
    const Vec3d right = view.viewToTranslatedWorld.TransformVector(Vec3d(1.0, 0.0, 0.0));
    const Vec3d up = view.viewToTranslatedWorld.TransformVector(Vec3d(0.0, 1.0, 0.0));
    const Vec3d forward = view.viewToTranslatedWorld.TransformVector(Vec3d(0.0, 0.0, 1.0));
    // 구름·대기가 마지막 단을 읽으면 그 단의 구는 첫 단 near부터 잡는다(UE
    // DirectionalLightComponent.cpp:996–1008 — split·fade 값은 그대로, 44.5d절 VC4b2).
    const bool nearOverride = (light.castShadowsOnClouds || light.castShadowsOnAtmosphere) &&
                              settings.atmosphereSampleLightShadowmap;
    for (uint32 index = 0; index < count; ++index) {
        CsmCascade& cascade = out[index];
        const double splitNear =
            CsmSplitDistance(nearPlane, distance, light.cascadeDistributionExponent, count, index);
        double splitFar = CsmSplitDistance(nearPlane, distance, light.cascadeDistributionExponent,
                                           count, index + 1);
        const double fadeExtension =
            (splitFar - splitNear) * light.cascadeTransitionFraction * transitionScale;
        double fadePlane = splitFar;
        if (index + 1 < count) {
            splitFar += fadeExtension;
        } else {
            fadePlane -= fadeExtension;
        }

        cascade.splitNear = splitNear;
        cascade.splitFar = splitFar;
        cascade.fadePlane = fadePlane;
        cascade.fadeLength = fadeExtension;

        // UE GetShadowSplitBoundsDepthRange(원근 분기).
        const double boundsNear = nearOverride && index + 1 == count ? nearPlane : splitNear;
        Vec3d(&corners)[8] = cascade.corners;
        const double depths[2] = {boundsNear, splitFar};
        for (uint32 side = 0; side < 2; ++side) {
            const double depth = depths[side];
            const Vec3d leftOffset = right * (-depth * tanX * (1.0 + asymmetricX));
            const Vec3d rightOffset = right * (depth * tanX * (1.0 - asymmetricX));
            const Vec3d bottomOffset = up * (-depth * tanY * (1.0 + asymmetricY));
            const Vec3d topOffset = up * (depth * tanY * (1.0 - asymmetricY));
            const Vec3d base = view.cameraLocation + forward * depth;
            corners[side * 4 + 0] = base + rightOffset + topOffset;
            corners[side * 4 + 1] = base + rightOffset + bottomOffset;
            corners[side * 4 + 2] = base + leftOffset + topOffset;
            corners[side * 4 + 3] = base + leftOffset + bottomOffset;
        }

        const double length = splitFar - boundsNear;
        const double farDiagonal =
            (tanX * splitFar) * (tanX * splitFar) + (tanY * splitFar) * (tanY * splitFar);
        const double nearDiagonal =
            (tanX * boundsNear) * (tanX * boundsNear) + (tanY * boundsNear) * (tanY * boundsNear);
        const double optimalOffset = (nearDiagonal - farDiagonal) / (2.0 * length) + length * 0.5;
        const double centreZ = Clamp(splitFar - optimalOffset, boundsNear, splitFar);
        cascade.center = view.cameraLocation + forward * centreZ;
        double radiusSquared = 0.0;
        for (const Vec3d& corner : corners) {
            const Vec3d offset = corner - cascade.center;
            radiusSquared = math::Max(radiusSquared, Dot(offset, offset));
        }

        // UE는 반지름을 정수로 올린다(DirectionalLightComponent.cpp:485 CeilToFloat — 최소 1).
        cascade.radius = math::Max(math::Ceil(math::Sqrt(radiusSquared)), 1.0);
    }

    return count;
}

ShadowDistanceFade MakeShadowDistanceFade(double farDistance, double fadeoutFraction) noexcept {
    constexpr double MinFadeLength = 1.0e-4;
    const double nearDistance = farDistance - farDistance * fadeoutFraction;
    ShadowDistanceFade fade;
    fade.scale = 1.0 / math::Max(farDistance - nearDistance, MinFadeLength);
    fade.offset = -nearDistance * fade.scale;
    return fade;
}

ShadowDistanceFade ComputeShadowDistanceFade(const RenderLightDesc& light,
                                             const ShadowSettings& settings) noexcept {
    // UE GetDirectionalLightDistanceFadeParameters(DirectionalLightComponent.cpp:510–531)·
    // GetCSMMaxDistance(:701–713). far cascade 거리·r.Shadow.FarShadowDistanceOverride는 Rocks에
    // far cascade가 없어 넣지 않고 r.Shadow.CSMShadowDistanceFadeoutMultiplier는 UE 기본 1이다.
    const double farDistance =
        settings.csmMaxCascades == 0
            ? 0.0
            : light.dynamicShadowDistance *
                  Clamp(static_cast<double>(settings.distanceScale), 0.0, 2.0);
    return MakeShadowDistanceFade(farDistance,
                                  static_cast<double>(light.shadowDistanceFadeoutFraction));
}

ShadowViewSetup MakeCascadeShadow(const RenderLightDesc& light, uint32 lightRow, uint32 viewIndex,
                                  uint32 cascadeIndex, const CsmCascade& cascade,
                                  const ShadowSettings& settings) noexcept {
    ShadowViewSetup setup;
    setup.kind = ShadowViewKind::Cascade;
    setup.lightRow = lightRow;
    setup.viewIndex = viewIndex;
    setup.index = cascadeIndex;
    setup.cascade = cascade;
    FillBasis(LightShadowBasis(light), setup);
    const uint32 tile = MaxU(settings.csmResolution, 2 * ShadowBorder + 1);
    setup.tileResolution = tile;
    setup.innerResolution = tile - 2 * ShadowBorder;
    setup.halfWidth = cascade.radius;
    setup.depthRange = math::Max(cascade.radius, ShadowMinDepthRange);
    setup.fadeAlpha = 1.0f;
    ApplyShadowResolution(light, settings, setup);
    return setup;
}

void SetCascadeReceiverPlanes(ShadowViewSetup& setup) noexcept {
    // UE ComputeShadowCullingVolume(DirectionalLightComponent.cpp:108). 면은 가까운 면, 왼쪽,
    // 오른쪽, 위, 아래, 먼 면 순서이고 꼭짓점 셋으로 정한다.
    constexpr uint32 FaceCount = 6;
    constexpr uint32 EdgeCount = 12;
    constexpr uint8 FaceCorners[FaceCount][3] = {{3, 2, 0}, {7, 6, 2}, {0, 4, 5},
                                                 {2, 6, 4}, {5, 7, 3}, {4, 6, 7}};
    // 모서리마다 만나는 두 면과 양 끝 꼭짓점이다.
    constexpr uint8 EdgeFaces[EdgeCount][2] = {{0, 2}, {0, 4}, {0, 1}, {0, 3}, {2, 3}, {4, 2},
                                               {1, 4}, {3, 1}, {2, 5}, {4, 5}, {1, 5}, {3, 5}};
    constexpr uint8 EdgeCorners[EdgeCount][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {0, 4}, {1, 5},
                                                 {3, 7}, {2, 6}, {4, 5}, {5, 7}, {7, 6}, {6, 4}};
    // 모서리와 빛이 이루는 각의 sin이 이보다 작으면 그 모서리로 면을 만들지 않는다. 나란한 둘의
    // 외적은 반올림 오차뿐이라 면이 아무 방향이나 보고, 카메라가 보는 곳까지 잘라낸다. 면 하나를
    // 빼면 판정이 느슨해질 뿐이다.
    constexpr double MinEdgeSine = 1.0e-5;
    const Vec3d(&corners)[8] = setup.cascade.corners;
    Vec3d middle;
    for (const Vec3d& corner : corners) {
        middle = middle + corner * 0.125;
    }

    setup.receiverPlaneCount = 0;
    // 절두체의 가운데가 안쪽이 되도록 방향을 맞춰 넣는다. 납작해서 평면을 만들 수 없으면 넣지
    // 않는다(판정이 느슨해질 뿐이다).
    const auto add = [&](const Vec3d& point, const Vec3d& normal) noexcept {
        auto plane = Plane<double>::TryFromPointNormal(
            point, Dot(normal, middle - point) < 0.0 ? normal * -1.0 : normal);
        if (plane && setup.receiverPlaneCount < MaxShadowReceiverPlanes) {
            setup.receiverPlanes[setup.receiverPlaneCount++] = plane.Value();
        }
    };

    bool facesAway[FaceCount];
    for (uint32 face = 0; face < FaceCount; ++face) {
        const Vec3d& point = corners[FaceCorners[face][0]];
        Vec3d normal =
            Cross(corners[FaceCorners[face][1]] - point, corners[FaceCorners[face][2]] - point);
        if (Dot(normal, middle - point) < 0.0) {
            normal = normal * -1.0;
        }

        // 안쪽 normal이 빛을 거스르면 빛이 그 면으로 나간다. 그 너머는 그림자를 받지 않는다.
        facesAway[face] = Dot(normal, setup.axisZ) < 0.0;
        if (facesAway[face]) {
            add(point, normal);
        }
    }

    for (uint32 edge = 0; edge < EdgeCount; ++edge) {
        if (facesAway[EdgeFaces[edge][0]] != facesAway[EdgeFaces[edge][1]]) {
            const Vec3d& start = corners[EdgeCorners[edge][0]];
            const Vec3d along = corners[EdgeCorners[edge][1]] - start;
            const Vec3d normal = Cross(along, setup.axisZ);
            if (normal.Length() > along.Length() * MinEdgeSine) {
                add(start, normal);
            }
        }
    }
}

ShadowViewSetup MakeVoxelSunShadow(const RenderLightDesc& light, uint32 lightRow, uint32 viewIndex,
                                   uint32 level, const VoxelConeTracingSettings& voxels,
                                   const Vec3d& camera) noexcept {
    ShadowViewSetup setup;
    setup.kind = ShadowViewKind::VoxelSun;
    setup.lightRow = lightRow;
    setup.viewIndex = viewIndex;
    setup.index = level;
    FillBasis(LightShadowBasis(light), setup);
    // clipmap 창(VoxelClipmap::Update와 같은 식)이다.
    const int32 pages = static_cast<int32>(voxels.pagesPerAxis);
    const double pageSize = VoxelPageSizeOfLevel(voxels, level);
    const IntVec3 centerPage = VoxelPageOf(voxels, level, camera);
    const double window = pages * pageSize;
    const Vec3d windowMin((centerPage.x - pages / 2) * pageSize,
                          (centerPage.y - pages / 2) * pageSize,
                          (centerPage.z - pages / 2) * pageSize);
    setup.cascade.center = windowMin + Vec3d(window, window, window) * 0.5;
    setup.cascade.radius = window * math::Sqrt(3.0) * 0.5;
    setup.halfWidth = setup.cascade.radius;
    setup.depthRange = math::Max(setup.cascade.radius, ShadowMinDepthRange);
    const double texels =
        2.0 * setup.cascade.radius / VoxelSizeOfLevel(voxels, level) * VoxelSunTexelsPerVoxel;
    const uint32 tile = CeilPowerOfTwo(static_cast<uint64>(math::Ceil(texels)) + 2 * ShadowBorder);
    setup.tileResolution = tile;
    setup.innerResolution = tile - 2 * ShadowBorder;
    setup.fadeAlpha = 1.0f;
    SnapVoxelSunShadowOrigin(setup);
    return setup;
}

VoxelSunLevel MakeVoxelSunLevel(const ShadowViewSetup& setup,
                                const Vec3d& cameraLocation) noexcept {
    VoxelSunLevel level;
    if (!setup.placed || setup.innerResolution == 0) {
        return level;
    }

    // 타일 clip x·y(±1 = 타일 전체)를 안쪽 영역 ±1로 늘린다(행 벡터 — 열 0·1이 clip x·y다).
    level.toClip = TranslatedWorldToShadowClip(setup, cameraLocation);
    const double scale = 1.0 / TileScale(setup);
    for (int32 row = 0; row < 4; ++row) {
        level.toClip.At(row, 0) *= scale;
        level.toClip.At(row, 1) *= scale;
    }

    level.innerX = setup.atlasX + ShadowBorder;
    level.innerY = setup.atlasY + ShadowBorder;
    level.resolution = setup.innerResolution;
    level.texelSize = 2.0 * setup.halfWidth / setup.innerResolution;
    return level;
}

void ApplyShadowResolution(const RenderLightDesc& light, const ShadowSettings& settings,
                           ShadowViewSetup& setup) noexcept {
    // VoxelSun은 저장 깊이 bias가 없다(수신 쪽 법선 offset — 36.6e절 BW5e).
    if (setup.kind == ShadowViewKind::VoxelSun) {
        SnapVoxelSunShadowOrigin(setup);
        setup.depthBias = 0.0f;
        setup.slopeBias = 0.0f;
        setup.maxSlopeBias = settings.maxSlopeScaleDepthBias;
        return;
    }

    if (setup.kind == ShadowViewKind::Object) {
        ObjectBias(light, settings, setup);
        return;
    }

    if (setup.kind != ShadowViewKind::Cascade) {
        LocalBias(light, settings, setup);
        return;
    }

    const double radius = setup.cascade.radius;
    // 4 texel 단위 snap(UE ShadowSetup.cpp:1084–1095 — [−1, 1] 공간의 2·4/해상도 = world
    // 8R/해상도).
    const double step = 2.0 * ShadowSnapTexels * radius / setup.innerResolution;
    const double x = math::Floor(Dot(setup.cascade.center, setup.axisX) / step) * step;
    const double y = math::Floor(Dot(setup.cascade.center, setup.axisY) / step) * step;
    const double z = Dot(setup.cascade.center, setup.axisZ);
    setup.origin = setup.axisX * x + setup.axisY * y + setup.axisZ * z;
    // UE UpdateShaderDepthBias CSM 분기.
    double depthBias = settings.csmDepthBias / (2.0 * setup.depthRange);
    const double worldTexelScale = radius / setup.innerResolution;
    depthBias = depthBias + (depthBias * worldTexelScale - depthBias) *
                                static_cast<double>(light.shadowCascadeBiasDistribution);
    depthBias *= light.shadowBias;
    const double slope =
        static_cast<double>(settings.csmSlopeScaleDepthBias) * light.shadowSlopeBias;
    setup.depthBias = static_cast<float>(math::Max(depthBias, 0.0));
    setup.slopeBias = static_cast<float>(math::Max(depthBias * slope, 0.0));
    setup.maxSlopeBias = settings.maxSlopeScaleDepthBias;
}

ShadowBasis LightShadowBasis(const RenderLightDesc& light) noexcept {
    ShadowBasis basis;
    basis.z = -light.direction;
    basis.y = light.tangent;
    basis.x = Cross(basis.y, basis.z);
    return basis;
}

double SpotShadowCotHalfFov(const RenderLightDesc& light) noexcept {
    // cos 89°다.
    constexpr double MinCosine = 0.0174524064;
    const double cosine = Clamp(light.cosOuterCone, MinCosine, 1.0);
    const double sine = math::Sqrt(math::Max(1.0 - cosine * cosine, 0.0));
    return sine > 0.0 ? cosine / sine : 1.0e6;
}

ShadowBasis PointShadowFaceBasis(uint32 face) noexcept {
    // −X, +X, −Y, +Y, −Z, +Z(UE CubeDirections)와 각 면의 위 축이다.
    const Vec3d directions[ShadowPointFaceCount] = {{-1.0, 0.0, 0.0}, {1.0, 0.0, 0.0},
                                                    {0.0, -1.0, 0.0}, {0.0, 1.0, 0.0},
                                                    {0.0, 0.0, -1.0}, {0.0, 0.0, 1.0}};
    const Vec3d ups[ShadowPointFaceCount] = {{0.0, 0.0, 1.0}, {0.0, 0.0, 1.0}, {0.0, 0.0, 1.0},
                                             {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}, {1.0, 0.0, 0.0}};
    const uint32 index = face < ShadowPointFaceCount ? face : 0;
    ShadowBasis basis;
    basis.z = directions[index];
    basis.y = ups[index];
    basis.x = Cross(basis.y, basis.z);
    return basis;
}

double ShadowScreenScale(const RenderView& view) noexcept {
    const bool isOrthographic = view.projection == ViewProjection::Orthographic;
    const double x = isOrthographic ? 1.0 : view.viewToClipNoJitter.At(0, 0);
    const double y = isOrthographic ? 1.0 : view.viewToClipNoJitter.At(1, 1);
    return math::Max(view.renderSize.x * 0.5 * x, view.renderSize.y * 0.5 * y);
}

double LocalLightScreenRadius(const RenderView& view, const RenderLightDesc& light) noexcept {
    const double screenScale = ShadowScreenScale(view);
    if (light.kind == RenderLightKind::Spot) {
        // UE FSpotLightSceneProxy::GetEffectiveScreenRadius(원뿔 끝 내접 구 — 나눗셈 없는 근사
        // 그대로).
        const double cosOuter = Clamp(light.cosOuterCone, -1.0, 1.0);
        const double sinOuter = math::Sqrt(math::Max(1.0 - cosOuter * cosOuter, 0.0));
        const Vec3d forward = -light.direction;
        const Vec3d position = light.position + forward * (light.attenuationRadius * cosOuter);
        const double distance = (position - view.cameraLocation).Length();
        return screenScale * light.attenuationRadius * sinOuter / math::Max(distance, 1.0);
    }

    const double distance = (light.position - view.cameraLocation).Length();
    return screenScale * light.attenuationRadius / math::Max(distance, 1.0);
}

LocalShadowResolution ComputeLocalShadowResolution(double unclampedResolution,
                                                   float resolutionScale,
                                                   const ShadowSettings& settings) noexcept {
    LocalShadowResolution result;
    const uint32 maxInner = MaxInnerResolution(settings);
    const double clamped = ClampShadowResolution(unclampedResolution, resolutionScale, maxInner);
    // fade는 배율·상한을 거친 해상도로 계산한다(UE r.Shadow.DoesFadeUseResolutionScale 기본 1).
    result.fadeAlpha = ShadowFadeAlpha(clamped, settings.fadeResolution, settings.minResolution,
                                       settings.fadeExponent);
    if (result.fadeAlpha < ShadowMinFadeAlpha) {
        return result;
    }

    const double desired = math::Max(clamped, static_cast<double>(settings.minResolution));
    // 상한 이상이면 상한, 아니면 desired 이하의 가장 큰 2의 거듭제곱 − 2·border(UE
    // ShadowSetup.cpp:4456–4457 — 해상도 변화가 늘 두 배·반이라 배치·필터가 안정된다).
    if (desired >= maxInner) {
        result.innerResolution = maxInner;
        return result;
    }

    const uint32 tile = FloorPowerOfTwo(static_cast<uint32>(desired));
    result.innerResolution = tile > 2 * ShadowBorder ? tile - 2 * ShadowBorder : 1;
    return result;
}

LocalShadowResolution ComputeObjectShadowResolution(double screenRadius, float resolutionScale,
                                                    const ShadowSettings& settings) noexcept {
    const ObjectResolutionRule rule{1.0, settings.fadeResolution, settings.minResolution};
    return ResolveObjectResolution(screenRadius, resolutionScale, settings, rule);
}

LocalShadowResolution ComputePreshadowResolution(double screenRadius, float resolutionScale,
                                                 const ShadowSettings& settings) noexcept {
    const ObjectResolutionRule rule{static_cast<double>(settings.objectPreshadowResolutionFactor),
                                    settings.objectPreshadowFadeResolution,
                                    settings.objectPreshadowMinResolution};
    return ResolveObjectResolution(screenRadius, resolutionScale, settings, rule);
}

ShadowViewSetup MakeObjectShadow(const RenderLightDesc& light, uint32 lightRow, uint32 index,
                                 uint32 casterRow, const Vec3d& center, double radius,
                                 const LocalShadowResolution& resolution, bool selfShadowOnly,
                                 const ShadowSettings& settings) noexcept {
    constexpr double MinObjectRadius = 1.0;
    ShadowViewSetup setup;
    setup.kind = ShadowViewKind::Object;
    setup.lightRow = lightRow;
    setup.index = index;
    setup.casterRow = casterRow;
    setup.selfShadowOnly = selfShadowOnly;
    FillBasis(LightShadowBasis(light), setup);
    setup.origin = center;
    setup.halfWidth = math::Max(radius, MinObjectRadius);
    setup.depthRange = setup.halfWidth;
    setup.innerResolution = resolution.innerResolution;
    setup.tileResolution = resolution.innerResolution + 2 * ShadowBorder;
    setup.fadeAlpha = resolution.fadeAlpha;
    ObjectBias(light, settings, setup);
    return setup;
}

ShadowViewSetup MakePreshadow(const RenderLightDesc& light, uint32 lightRow, uint32 index,
                              uint32 receiverRow, const Vec3d& center, double radius,
                              const LocalShadowResolution& resolution, bool castersReceive,
                              const ShadowSettings& settings) noexcept {
    ShadowViewSetup setup = MakeObjectShadow(light, lightRow, index, receiverRow, center, radius,
                                             resolution, false, settings);
    setup.casters = ShadowCasterSet::Baked;
    setup.castersReceive = castersReceive;
    setup.forMaskedViews = true;
    ObjectBias(light, settings, setup);
    return setup;
}

bool NeedsPreshadow(const RenderView& view, const ShadowDistanceFade& fade, const Vec3d& center,
                    double radius) noexcept {
    // UE는 CSM이 사라지기 시작하는 거리보다 이만큼 안쪽부터 만든다(ShadowSetup.cpp:3605–3612).
    constexpr double Margin = 200.0;
    const double fadeStart = fade.scale > 0.0 ? -fade.offset / fade.scale : 0.0;
    return (center - view.cameraLocation).Length() > fadeStart - Margin - radius;
}

double ObjectShadowCastDistance(double radius, const ShadowSettings& settings) noexcept {
    return math::Max(radius * static_cast<double>(settings.objectCastDistanceScale),
                     static_cast<double>(settings.objectCastDistanceMin));
}

ObjectShadowFade ComputeObjectShadowFade(double radius, const ShadowSettings& settings) noexcept {
    // UE SetupPerObjectProjection(ShadowSetup.cpp:952–999)·MaxDistanceToCastInLightW. 물체 깊이는
    // [−R, R]이고 받는 끝은 −R + 거리다.
    constexpr double MinFadeLength = 1.0e-6;
    const double range = 2.0 * radius;
    const double distance = ObjectShadowCastDistance(radius, settings);
    ObjectShadowFade fade;
    if (!(range > 0.0)) {
        return fade;
    }

    if (!(distance > range)) {
        // 받는 끝이 물체 안이면 사라지는 구간이 없다. 물체 뒤끝에서 자른다.
        fade.start = 1.0;
        fade.inverseLength = 1.0 / MinFadeLength;
        return fade;
    }

    const double length = math::Min(range, distance - range);
    fade.start = (distance - length) / range;
    fade.inverseLength = range / math::Max(length, MinFadeLength);
    return fade;
}

uint32 ShadowFilterOf(const ShadowViewSetup& setup, const ShadowSettings& settings) noexcept {
    constexpr uint32 LowestObjectQuality = 3;
    constexpr uint32 FullQualityResolution = 512;
    uint32 quality = math::Clamp(settings.quality, 1u, 5u);
    if (setup.kind == ShadowViewKind::Object && quality > LowestObjectQuality) {
        // UE BindShaderShaders: 해상도가 512가 될 때까지 두 배 할 때마다 한 등급.
        for (uint32 resolution = MaxU(setup.innerResolution, 1u);
             resolution < FullQualityResolution && quality > LowestObjectQuality; resolution *= 2) {
            --quality;
        }
    }

    // 4와 5는 둘 다 5×5다.
    return MinU(quality, 4u) - 1u;
}

ShadowViewSetup MakeSpotShadow(const RenderLightDesc& light, uint32 lightRow,
                               uint32 innerResolution, float fadeAlpha,
                               const ShadowSettings& settings) noexcept {
    ShadowViewSetup setup;
    setup.kind = ShadowViewKind::Spot;
    setup.lightRow = lightRow;
    FillBasis(LightShadowBasis(light), setup);
    setup.origin = light.position;
    const double cosOuter = Clamp(light.cosOuterCone, -1.0, 1.0);
    const double sinOuter = math::Sqrt(math::Max(1.0 - cosOuter * cosOuter, 0.0));
    setup.cotHalfFov = SpotShadowCotHalfFov(light);
    // UE ComputeBoundingSphereForCone(원뿔 경계 구 — Sphere.h:394–407).
    constexpr double CosQuarterPi = 0.70710678118;
    const double radius = light.attenuationRadius;
    double centreZ;
    double sphereRadius;
    if (cosOuter < CosQuarterPi) {
        centreZ = radius * cosOuter;
        sphereRadius = radius * sinOuter;
    } else {
        sphereRadius = radius / (2.0 * cosOuter);
        centreZ = sphereRadius;
    }

    // 원평면은 감쇠 반경으로 자른다(UE MaxSubjectZ = min(·, MaxDistanceToCastInLightW = Radius) —
    // ShadowSetup.cpp:1071, SpotLightSceneProxy.cpp:102).
    setup.nearZ = math::Max(centreZ - sphereRadius, ShadowSpotMinNear);
    setup.farZ = math::Max(math::Min(centreZ + sphereRadius, radius), setup.nearZ + 1.0);
    setup.innerResolution = innerResolution;
    setup.tileResolution = innerResolution + 2 * ShadowBorder;
    setup.fadeAlpha = fadeAlpha;
    LocalBias(light, settings, setup);
    return setup;
}

ShadowViewSetup MakePointFaceShadow(const RenderLightDesc& light, uint32 lightRow, uint32 face,
                                    uint32 innerResolution, float fadeAlpha,
                                    const ShadowSettings& settings) noexcept {
    ShadowViewSetup setup;
    setup.kind = ShadowViewKind::PointFace;
    setup.lightRow = lightRow;
    setup.index = face;
    setup.origin = light.position;
    FillBasis(PointShadowFaceBasis(face), setup);
    setup.cotHalfFov = 1.0;
    setup.nearZ = ShadowPointNear;
    setup.farZ = math::Max(light.attenuationRadius, ShadowPointNear + 1.0);
    setup.innerResolution = innerResolution;
    setup.tileResolution = innerResolution + 2 * ShadowBorder;
    setup.fadeAlpha = fadeAlpha;
    LocalBias(light, settings, setup);
    return setup;
}

Vector4<double> ShadowClipOf(const ShadowViewSetup& setup, const Vec3d& worldPoint) noexcept {
    const Vec3d local = worldPoint - setup.origin;
    const double x = Dot(local, setup.axisX);
    const double y = Dot(local, setup.axisY);
    const double z = Dot(local, setup.axisZ);
    const double scale = TileScale(setup);
    if (IsOrthographicShadow(setup.kind)) {
        return Vector4<double>(scale * x / setup.halfWidth, scale * y / setup.halfWidth,
                               (z + setup.depthRange) / (2.0 * setup.depthRange), 1.0);
    }

    const double f = setup.farZ;
    const double n = setup.nearZ;
    return Vector4<double>(scale * setup.cotHalfFov * x, scale * setup.cotHalfFov * y,
                           (z - n) * f / (f - n), z);
}

Mat4d TranslatedWorldToShadowClip(const ShadowViewSetup& setup,
                                  const Vec3d& cameraLocation) noexcept {
    // clip_j = a_j · p_t + b_j(p_t = p − camera, o_t = origin − camera)다.
    const Vec3d originTranslated = setup.origin - cameraLocation;
    const double scale = TileScale(setup);
    Vec3d a[4];
    double b[4];
    if (IsOrthographicShadow(setup.kind)) {
        a[0] = setup.axisX * (scale / setup.halfWidth);
        a[1] = setup.axisY * (scale / setup.halfWidth);
        a[2] = setup.axisZ * (1.0 / (2.0 * setup.depthRange));
        b[0] = -Dot(a[0], originTranslated);
        b[1] = -Dot(a[1], originTranslated);
        b[2] = -Dot(a[2], originTranslated) + 0.5;
        a[3] = Vec3d(0.0, 0.0, 0.0);
        b[3] = 1.0;
    } else {
        const double f = setup.farZ;
        const double n = setup.nearZ;
        a[0] = setup.axisX * (scale * setup.cotHalfFov);
        a[1] = setup.axisY * (scale * setup.cotHalfFov);
        a[3] = setup.axisZ;
        b[0] = -Dot(a[0], originTranslated);
        b[1] = -Dot(a[1], originTranslated);
        b[3] = -Dot(a[3], originTranslated);
        a[2] = setup.axisZ * (f / (f - n));
        b[2] = -Dot(a[2], originTranslated) - n * f / (f - n);
    }

    return Mat4d::FromColumns(Vector4<double>(a[0].x, a[0].y, a[0].z, b[0]),
                              Vector4<double>(a[1].x, a[1].y, a[1].z, b[1]),
                              Vector4<double>(a[2].x, a[2].y, a[2].z, b[2]),
                              Vector4<double>(a[3].x, a[3].y, a[3].z, b[3]));
}

double ShadowLinearDepth(const ShadowViewSetup& setup, const Vector4<double>& clip) noexcept {
    if (IsOrthographicShadow(setup.kind)) {
        return clip.z;
    }

    return (clip.w - setup.nearZ) / (setup.farZ - setup.nearZ);
}

bool ShadowCasterOverlaps(const ShadowViewSetup& setup, const Vec3d& center,
                          double radius) noexcept {
    const Vec3d local = center - setup.origin;
    const double x = Dot(local, setup.axisX);
    const double y = Dot(local, setup.axisY);
    const double z = Dot(local, setup.axisZ);
    const double slack = radius + CasterSlack;
    const double scale = TileScale(setup);
    if (IsOrthographicShadow(setup.kind)) {
        // 타일 전체(border 포함)가 덮는 반폭 R/scale, 광원 쪽(−Z)은 무한하다.
        const double half = setup.halfWidth / scale;
        if (math::Abs(x) > half + slack || math::Abs(y) > half + slack ||
            z > setup.depthRange + slack) {
            return false;
        }

        // 받는 곳의 가장자리도 필터가 읽는 이웃 texel까지 그려야 한다.
        const double filter =
            2.0 * setup.halfWidth / math::Max(setup.innerResolution, 1u) * ShadowBorder;
        for (uint32 plane = 0; plane < setup.receiverPlaneCount; ++plane) {
            if (setup.receiverPlanes[plane].SignedDistance(center) < -(slack + filter)) {
                return false;
            }
        }

        return true;
    }

    if (z > setup.farZ + slack || z < -slack) {
        return false;
    }

    // 옆 평면 넷: |x|·k ≤ z(k = scale·cot — border까지 넓힌 frustum)의 부호 거리.
    const double k = scale * setup.cotHalfFov;
    const double norm = math::Sqrt(k * k + 1.0);
    return (k * math::Abs(x) - z) / norm <= slack && (k * math::Abs(y) - z) / norm <= slack;
}

double ShadowTransitionScale(const ShadowViewSetup& setup, const RenderLightDesc& light,
                             const ShadowSettings& settings) noexcept {
    // UE FProjectedShadowInfo::ComputeTransitionSize(ShadowRendering.cpp:2059–).
    constexpr double MinTransitionSize = 0.00001;
    double size;
    if (setup.kind == ShadowViewKind::Object && !setup.castersReceive) {
        // 깊이 bias와 같은 까닭으로 caster에 바로 붙은 곳부터 그늘이다.
        size = 0.0;
    } else if (setup.kind == ShadowViewKind::Object) {
        size = 1.0 / math::Max(static_cast<double>(settings.objectTransitionScale), 1.0e-6);
        size *= 2.0 * light.shadowBias;
    } else if (IsOrthographicShadow(setup.kind)) {
        size = settings.csmDepthBias / (2.0 * setup.depthRange);
        size *= setup.cascade.radius / math::Max<double>(setup.innerResolution, 1.0);
        size *= light.shadowBias;
    } else {
        size = 1.0 / math::Max(static_cast<double>(settings.transitionScale), 1.0e-6);
        size *= 2.0 * light.shadowBias;
    }

    return 1.0 / math::Max(size, MinTransitionSize);
}

float ShadowReceiverDepthBias(const ShadowViewSetup& setup,
                              const ShadowSettings& settings) noexcept {
    float bias = setup.slopeBias;
    if (IsOrthographicShadow(setup.kind)) {
        bias = settings.csmReceiverBias;
    } else if (setup.kind == ShadowViewKind::Spot) {
        bias = settings.spotReceiverBias;
    }

    return static_cast<float>(1.0 - Clamp(static_cast<double>(bias), 0.0, 1.0));
}

void PackShadowViewData(const ShadowViewSetup& setup, const RenderLightDesc& light,
                        const ShadowSettings& settings, const Vec3d& cameraLocation,
                        uint32 atlasSize, shader::ShaderFloat4* out) noexcept {
    for (uint32 row = 0; row < ShadowViewFloat4Count; ++row) {
        out[row] = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    }

    // 단 분할은 배치와 관계없이 채운다 — 빠진 단이 단 선택을 다음 단으로 넘기지 않고 그 범위는
    // 가시도 1이다(26.7절).
    const bool cascade = setup.kind == ShadowViewKind::Cascade;
    if (cascade) {
        out[7] = shader::ShaderFloat4{static_cast<float>(setup.cascade.splitNear),
                                      static_cast<float>(setup.cascade.splitFar),
                                      static_cast<float>(setup.cascade.fadePlane),
                                      static_cast<float>(setup.cascade.fadeLength)};
    }

    if (!setup.placed || atlasSize == 0) {
        return;
    }

    // local view의 칸 7은 (1 / 안쪽 해상도 — point 투과 표본 반경, UE
    // InvShadowmapResolution, 32.7절, point 면이면 수신 쪽 depth bias·slope bias(장치 깊이 단위
    // — 32.7.6절)와 point 마커 1)이다. cascade는 단 분할 칸이다.
    const bool object = setup.kind == ShadowViewKind::Object;
    if (object) {
        const ObjectShadowFade fade = ComputeObjectShadowFade(setup.halfWidth, settings);
        out[7] = shader::ShaderFloat4{static_cast<float>(fade.start),
                                      static_cast<float>(fade.inverseLength),
                                      ObjectReceiverCode(setup), setup.fadeAlpha};
    } else if (!cascade) {
        const bool point = setup.kind == ShadowViewKind::PointFace;
        out[7] = shader::ShaderFloat4{
            static_cast<float>(1.0 / math::Max(setup.innerResolution, 1u)),
            point ? setup.depthBias : 0.0f, point ? setup.slopeBias : 0.0f, point ? 1.0f : 0.0f};
    }

    const Mat4d matrix = TranslatedWorldToShadowClip(setup, cameraLocation);
    for (int row = 0; row < 4; ++row) {
        out[row] = shader::ShaderFloat4{
            static_cast<float>(matrix.At(row, 0)), static_cast<float>(matrix.At(row, 1)),
            static_cast<float>(matrix.At(row, 2)), static_cast<float>(matrix.At(row, 3))};
    }

    // 타일 clip ±1 → 타일 전체(y는 위가 타일 윗줄 — uv v는 아래로 늘어난다).
    const double atlas = static_cast<double>(atlasSize);
    const double tile = setup.tileResolution;
    out[4] = shader::ShaderFloat4{static_cast<float>(0.5 * tile / atlas),
                                  static_cast<float>((setup.atlasX + 0.5 * tile) / atlas),
                                  static_cast<float>(-0.5 * tile / atlas),
                                  static_cast<float>((setup.atlasY + 0.5 * tile) / atlas)};
    out[5] = shader::ShaderFloat4{static_cast<float>((setup.atlasX + ShadowBorder) / atlas),
                                  static_cast<float>((setup.atlasY + ShadowBorder) / atlas),
                                  static_cast<float>((setup.atlasX + tile - ShadowBorder) / atlas),
                                  static_cast<float>((setup.atlasY + tile - ShadowBorder) / atlas)};
    // z는 정규화 깊이 1의 역수 깊이 범위(cm)다: local 1/(far − near), cascade 1/(2·depthRange) —
    // SSS 투과 그림자가 정규화 깊이 차이를 거리로 바꾼다(32.3절 RS9a1, UE MaxSubjectZ −
    // MinSubjectZ).
    // x는 투영 종류와 필터다(directional 1 + d, local −d — d = 3 − 필터 번호, 53.3절).
    const bool directional = cascade || object;
    const double depthSpan = directional ? 2.0 * setup.depthRange : setup.farZ - setup.nearZ;
    const float filterStep = static_cast<float>(3u - ShadowFilterOf(setup, settings));
    out[6] = shader::ShaderFloat4{
        directional ? 1.0f + filterStep : 0.0f - filterStep, static_cast<float>(setup.nearZ),
        static_cast<float>(1.0 / math::Max(depthSpan, ShadowMinDepthSpan)),
        static_cast<float>(ShadowTransitionScale(setup, light, settings))};
    // w는 저장 깊이에 들어간 그림자 view 깊이 bias(정규화 — UE ProjectionDepthBiasParameters.x, SSS
    // 수신 깊이에 더한다)다. point 면은 저장 깊이에 bias가 없어 0이다(32.7.6절).
    const bool pointFace = setup.kind == ShadowViewKind::PointFace;
    out[8] = shader::ShaderFloat4{static_cast<float>(atlas), static_cast<float>(1.0 / atlas),
                                  ShadowReceiverDepthBias(setup, settings),
                                  pointFace ? 0.0f : setup.depthBias};
}

Result<ShadowAtlasStats> PackShadowAtlas(Allocator& allocator, Span<ShadowViewSetup> views,
                                         uint32 maxSize, uint32 minResolution) noexcept {
    ShadowAtlasStats stats;
    Array<uint32> order(allocator);
    Array<bool> dropped(allocator);
    // 한 번이라도 내린 그림자(통계는 내린 그림자 수 — 횟수가 아니다)다.
    Array<bool> lowered(allocator);
    if (!order.TryReserve(views.Size()) || !dropped.TryResize(views.Size()) ||
        !lowered.TryResize(views.Size())) {
        return Result<ShadowAtlasStats>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < views.Size(); ++index) {
        dropped[index] = views[index].tileResolution == 0;
        lowered[index] = false;
        views[index].placed = false;
    }

    const uint32 limit = MaxU(maxSize, ShadowAtlasMinSize);
    // 같은 local 광원의 view(point의 면들, 구운 물체를 나눠 그린 타일들)는 함께 강등·생략한다.
    // 하나만 빠지면 그 광원의 그림자가 일부 물체에서만 없어진다.
    const auto sameGroup = [&](usize left, usize right) noexcept {
        return views[left].kind == views[right].kind &&
               (views[left].kind == ShadowViewKind::PointFace ||
                views[left].kind == ShadowViewKind::Spot) &&
               views[left].lightRow == views[right].lightRow;
    };

    for (;;) {
        uint64 area = 0;
        order.Clear();
        for (usize index = 0; index < views.Size(); ++index) {
            if (!dropped[index]) {
                const uint64 tile = views[index].tileResolution;
                area += tile * tile;
                (void)order.TryPushBack(static_cast<uint32>(index));
            }
        }

        // 큰 타일부터(같으면 목록 순서 — 결정적).
        algo::Sort(order.View(), [&](uint32 left, uint32 right) noexcept {
            return views[left].tileResolution != views[right].tileResolution
                       ? views[left].tileResolution > views[right].tileResolution
                       : left < right;
        });

        uint32 size = MaxU(
            CeilPowerOfTwo(static_cast<uint64>(math::Ceil(math::Sqrt(static_cast<double>(area))))),
            ShadowAtlasMinSize);
        size = MinU(size, limit);
        bool packed = false;
        for (;;) {
            // 줄 단위 선반 배치.
            uint32 x = 0;
            uint32 y = 0;
            uint32 shelf = 0;
            packed = true;
            for (const uint32 index : order) {
                const uint32 tile = views[index].tileResolution;
                if (x + tile > size) {
                    y += shelf;
                    x = 0;
                    shelf = 0;
                }

                if (tile > size || y + tile > size) {
                    packed = false;
                    break;
                }

                views[index].atlasX = x;
                views[index].atlasY = y;
                x += tile;
                shelf = MaxU(shelf, tile);
            }

            if (packed || size >= limit) {
                break;
            }

            size *= 2;
        }

        if (packed) {
            stats.size = size;
            for (const uint32 index : order) {
                views[index].placed = true;
            }

            return Result<ShadowAtlasStats>::Success(stats);
        }

        // 내릴 수 있는 그림자 가운데 가장 낮은 우선(목록 뒤)을 반으로 내린다. 모두 최소면 가장 낮은
        // 우선 그림자를 뺀다(point 면은 함께 — 26.4절).
        const auto halvable = [&](usize index) noexcept {
            const uint32 halved = views[index].tileResolution / 2;
            return halved > 2 * ShadowBorder && halved - 2 * ShadowBorder >= minResolution;
        };

        usize victim = views.Size();
        for (usize index = views.Size(); index > 0; --index) {
            if (!dropped[index - 1] && halvable(index - 1)) {
                victim = index - 1;
                break;
            }
        }

        const bool demote = victim != views.Size();
        if (!demote) {
            for (usize index = views.Size(); index > 0; --index) {
                if (!dropped[index - 1]) {
                    victim = index - 1;
                    break;
                }
            }
        }

        if (victim == views.Size()) {
            stats.size = ShadowAtlasMinSize;
            return Result<ShadowAtlasStats>::Success(stats);
        }

        const uint32 halved = views[victim].tileResolution / 2;
        for (usize index = 0; index < views.Size(); ++index) {
            if (index != victim && !sameGroup(index, victim)) {
                continue;
            }

            if (demote) {
                views[index].tileResolution = halved;
                views[index].innerResolution = halved - 2 * ShadowBorder;
                if (!lowered[index] && index == victim) {
                    ++stats.demoted;
                }

                lowered[index] = true;
            } else {
                dropped[index] = true;
                if (lowered[index] && index == victim) {
                    --stats.demoted;
                }
            }
        }

        if (!demote) {
            ++stats.dropped;
        }
    }
}

ShadowCacheMode ChooseShadowCacheMode(const ShadowCacheQuery& query) noexcept {
    if (!query.enabled || (query.entryExists && !query.projectionCompatible)) {
        return ShadowCacheMode::Uncached;
    }

    if (query.entryExists && query.projectionSame && query.castersSame && query.textureReady &&
        query.entryComplete) {
        return ShadowCacheMode::Reuse;
    }

    return query.withinBudget ? ShadowCacheMode::Refresh : ShadowCacheMode::Uncached;
}

bool SameShadowCacheKey(const ShadowViewSetup& a, const ShadowViewSetup& b) noexcept {
    return a.kind == b.kind && a.lightRow == b.lightRow && a.viewIndex == b.viewIndex &&
           a.index == b.index && a.casters == b.casters;
}

bool SameShadowCacheProjection(const ShadowViewSetup& a, const ShadowViewSetup& b) noexcept {
    return SameShadowCacheKey(a, b) && a.origin == b.origin && a.axisX == b.axisX &&
           a.axisY == b.axisY && a.axisZ == b.axisZ && a.cotHalfFov == b.cotHalfFov &&
           a.nearZ == b.nearZ && a.farZ == b.farZ && a.halfWidth == b.halfWidth &&
           a.depthRange == b.depthRange && a.innerResolution == b.innerResolution &&
           a.tileResolution == b.tileResolution && a.depthBias == b.depthBias &&
           a.slopeBias == b.slopeBias && a.maxSlopeBias == b.maxSlopeBias;
}

bool ShadowCacheProjectionCompatible(const ShadowViewSetup& cached,
                                     const ShadowViewSetup& current) noexcept {
    if (current.kind != ShadowViewKind::Cascade) {
        return true;
    }

    // UE bIsValidCachedViewDependentWholeSceneShadow(ShadowSetup.cpp:4004–4008).
    return SameShadowCacheKey(cached, current) && cached.axisX == current.axisX &&
           cached.axisY == current.axisY && cached.axisZ == current.axisZ &&
           cached.halfWidth == current.halfWidth;
}

} // namespace rocks::render
