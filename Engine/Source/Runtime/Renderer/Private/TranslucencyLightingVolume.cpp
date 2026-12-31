#include <Renderer/TranslucencyLightingVolume.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/AtmosphereTransmittance.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/LightGrid.h>
#include <Renderer/PostExposure.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>

// 반투명 조명 볼륨 경계·상수·표본 식이다(Docs/Design/Renderer 52.5절 TLV1).
namespace rocks::render {

namespace {

// UE FMath::Fmod다(|나눗수| ≤ 1e-8이면 0 — UE는 ensure 뒤 0).
double TranslucencyVolumeFmod(double value, double divisor) noexcept {
    if (math::Abs(divisor) <= TranslucencyLightingVolumeFmodMinDivisor) {
        return 0.0;
    }

    return math::Fmod(value, divisor);
}

// 행 벡터 행렬의 열 c의 xyz다(UE FMatrix::GetColumn — world → view의 열 0·1 = 오른쪽·위 축).
Vec3d TranslucencyVolumeColumn(const Mat4d& matrix, int column) noexcept {
    return Vec3d(matrix.At(0, column), matrix.At(1, column), matrix.At(2, column));
}

double TranslucencyVolumeLuminance(const Vec3d& color) noexcept {
    return color.x * ExposureRec709LuminanceWeights[0] +
           color.y * ExposureRec709LuminanceWeights[1] +
           color.z * ExposureRec709LuminanceWeights[2];
}

double TranslucencyVolumeDot(const Vec4d& a, const Vec4d& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

// value를 [low, high]로 자른다(NaN은 low). 바뀌면 changed를 켠다.
void TranslucencyVolumeClampSetting(float& value, float low, float high, bool& changed) noexcept {
    const float clamped = !(value >= low) ? low : (value > high ? high : value);
    changed = changed || clamped != value || value != value;
    value = clamped;
}

} // namespace

bool ClampTranslucencyLightingVolumeSettings(
    TranslucencyLightingVolumeSettings& settings) noexcept {
    bool changed = false;
    const int32 dim = math::Max(math::Min(settings.dim, TranslucencyLightingVolumeMaxDim),
                                TranslucencyLightingVolumeMinDim);
    changed = dim != settings.dim;
    settings.dim = dim;
    TranslucencyVolumeClampSetting(settings.innerDistance, 0.0f,
                                   TranslucencyLightingVolumeMaxDistance, changed);
    TranslucencyVolumeClampSetting(settings.outerDistance, 0.0f,
                                   TranslucencyLightingVolumeMaxDistance, changed);
    TranslucencyVolumeClampSetting(settings.minFov, 0.0f, TranslucencyLightingVolumeMaxFov,
                                   changed);
    TranslucencyVolumeClampSetting(settings.fovSnapFactor, 0.0f, TranslucencyLightingVolumeMaxFov,
                                   changed);
    TranslucencyVolumeClampSetting(settings.positionOffsetRadius, 0.0f,
                                   TranslucencyLightingVolumeMaxDistance, changed);
    TranslucencyVolumeClampSetting(settings.historyWeight, 0.0f, 1.0f, changed);
    TranslucencyVolumeClampSetting(settings.visualizeRadiusScale, 0.0f,
                                   TranslucencyLightingVolumeMaxDistance, changed);
    const int32 cascadeIndex =
        math::Max(math::Min(settings.visualizeCascadeIndex,
                            static_cast<int32>(TranslucencyLightingVolumeCascadeCount) - 1),
                  TranslucencyLightingVolumeVisualizeAllCascades);
    changed = changed || cascadeIndex != settings.visualizeCascadeIndex;
    settings.visualizeCascadeIndex = cascadeIndex;
    return changed;
}

bool TranslucencyVolumeVisualizesCascade(const TranslucencyLightingVolumeSettings& settings,
                                         uint32 cascade) noexcept {
    return cascade < TranslucencyLightingVolumeCascadeCount &&
           (settings.visualizeCascadeIndex == TranslucencyLightingVolumeVisualizeAllCascades ||
            settings.visualizeCascadeIndex == static_cast<int32>(cascade));
}

float TranslucencyVolumeProbeRadius(const TranslucencyLightingVolumeSettings& settings,
                                    uint32 cascade) noexcept {
    return settings.visualizeRadiusScale * static_cast<float>(cascade + 1);
}

Vec3d TranslucencyVolumeProbeCenter(const TranslucencyLightingVolumeConstants& space,
                                    uint32 cascade, const IntVec3& coord) noexcept {
    const shader::ShaderFloat4& min = cascade == 0 ? space.translucencyLightingVolumeMinInner
                                                   : space.translucencyLightingVolumeMinOuter;
    const double voxelSize = cascade == 0 ? space.translucencyLightingVolumeInvSizeInner.w
                                          : space.translucencyLightingVolumeInvSizeOuter.w;
    return Vec3d(min.x + (coord.x + 0.5) * voxelSize, min.y + (coord.y + 0.5) * voxelSize,
                 min.z + (coord.z + 0.5) * voxelSize);
}

void ComputeTranslucencyLightingVolumeBounds(const RenderView& view,
                                             const TranslucencyLightingVolumeSettings& settings,
                                             const TranslucencyLightingVolumeHistory* history,
                                             TranslucencyLightingVolumeBounds& out) noexcept {
    if (settings.freezePosition && history != nullptr) {
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            out.cascades[cascade].min = history->min[cascade];
            out.cascades[cascade].size = history->size[cascade];
        }

        return;
    }

    // UE GetTranslucencyLightingVolumeInnerDistance·OuterDistance(max 0 — CVar 범위가 이미 막는다).
    const double innerDistance = math::Max(0.0, static_cast<double>(settings.innerDistance));
    const double outerDistance = math::Max(0.0, static_cast<double>(settings.outerDistance));
    // 그림자 view 행렬(UE GetShadowViewMatrices)은 Rocks에서 view 행렬 그대로다. 투영 대각
    // 성분은 jitter와 무관하다.
    const Vec3d right = TranslucencyVolumeColumn(view.translatedWorldToView, 0);
    const Vec3d up = TranslucencyVolumeColumn(view.translatedWorldToView, 1);
    const Vec3d forward = TranslucencyVolumeColumn(view.translatedWorldToView, 2);
    const Vec3d origin = view.cameraLocation;
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        const double startDistance = cascade == 0 ? 0.0 : innerDistance;
        const double endDistance = cascade == 0 ? innerDistance : outerDistance;
        double fieldOfView = TranslucencyLightingVolumeDefaultFieldOfView;
        double aspectRatio = 1.0;
        if (view.projection == ViewProjection::Perspective && settings.adaptToPerspective) {
            const double m00 = view.viewToClipNoJitter.At(0, 0);
            const double m11 = view.viewToClipNoJitter.At(1, 1);
            fieldOfView = math::Atan(1.0 / m00);
            fieldOfView = math::Max(fieldOfView, static_cast<double>(settings.minFov) *
                                                     math::Pi<double> / 180.0);
            const double roundFactor =
                static_cast<double>(settings.fovSnapFactor) * math::Pi<double> / 180.0;
            fieldOfView =
                fieldOfView + roundFactor - TranslucencyVolumeFmod(fieldOfView, roundFactor);
            aspectRatio = m11 / m00;
        }

        // UE는 max(1.0f, 3 outer²)의 √이다(float 1과 double의 max — 값은 같다).
        const double maxTanLength = math::Sqrt(math::Max(1.0, outerDistance * outerDistance * 3.0));
        const double tanFieldOfView = math::Tan(fieldOfView);
        const double startHorizontal = math::Min(maxTanLength, startDistance * tanFieldOfView);
        const double startVertical = startHorizontal / aspectRatio;
        const double endHorizontal = math::Min(maxTanLength, endDistance * tanFieldOfView);
        const double endVertical = endHorizontal / aspectRatio;
        const Vec3d startCenter = origin + forward * startDistance;
        const Vec3d endCenter = origin + forward * endDistance;
        const Vec3d startRight = right * startHorizontal;
        const Vec3d startUp = up * startVertical;
        const Vec3d endRight = right * endHorizontal;
        const Vec3d endUp = up * endVertical;
        const Vec3d vertices[8] = {
            startCenter + startRight + startUp, startCenter + startRight - startUp,
            startCenter - startRight + startUp, startCenter - startRight - startUp,
            endCenter + endRight + endUp,       endCenter + endRight - endUp,
            endCenter - endRight + endUp,       endCenter - endRight - endUp};

        Vec3d center(0.0, 0.0, 0.0);
        for (uint32 vertex = 0; vertex < 8; ++vertex) {
            const double weight =
                vertex > 3 ? 1.0 / (4.0 + 4.0 / TranslucencyLightingVolumeFarVertexWeightScale)
                           : 1.0 / (4.0 + 4.0 * TranslucencyLightingVolumeFarVertexWeightScale);
            center = center + vertices[vertex] * weight;
        }

        double radiusSquared = 0.0;
        for (uint32 vertex = 0; vertex < 8; ++vertex) {
            radiusSquared = math::Max(radiusSquared, (center - vertices[vertex]).LengthSquared());
        }

        TranslucencyLightingVolumeCascade& bounds = out.cascades[cascade];
        if (radiusSquared > 0.0) {
            const double radius = math::Sqrt(radiusSquared);
            const double snap = radius * 2.0 / static_cast<double>(settings.dim);
            const Vec3d snapped(center.x - TranslucencyVolumeFmod(center.x, snap),
                                center.y - TranslucencyVolumeFmod(center.y, snap),
                                center.z - TranslucencyVolumeFmod(center.z, snap));
            bounds.min = snapped - Vec3d(radius, radius, radius);
            bounds.size = Vec3d(radius * 2.0, radius * 2.0, radius * 2.0);
        } else {
            bounds.min = center;
            bounds.size = Vec3d(0.0, 0.0, 0.0);
        }
    }
}

float TranslucencyLightingVolumeVoxelSize(const TranslucencyLightingVolumeCascade& cascade,
                                          int32 dim) noexcept {
    return static_cast<float>(cascade.size.x / static_cast<double>(dim));
}

void FillTranslucencyLightingVolumeConstants(const RenderView& view,
                                             const TranslucencyLightingVolumeBounds& bounds,
                                             const TranslucencyLightingVolumeSettings& settings,
                                             TranslucencyLightingVolumeConstants& out) noexcept {
    const float invDim = 1.0f / static_cast<float>(settings.dim);
    shader::ShaderFloat4* mins[TranslucencyLightingVolumeCascadeCount] = {
        &out.translucencyLightingVolumeMinInner, &out.translucencyLightingVolumeMinOuter};
    shader::ShaderFloat4* invSizes[TranslucencyLightingVolumeCascadeCount] = {
        &out.translucencyLightingVolumeInvSizeInner, &out.translucencyLightingVolumeInvSizeOuter};
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        const TranslucencyLightingVolumeCascade& box = bounds.cascades[cascade];
        const Vec3d translatedMin = box.min - view.cameraLocation;
        const float sizeX = static_cast<float>(box.size.x);
        const float sizeY = static_cast<float>(box.size.y);
        const float sizeZ = static_cast<float>(box.size.z);
        *mins[cascade] = shader::ShaderFloat4{static_cast<float>(translatedMin.x),
                                              static_cast<float>(translatedMin.y),
                                              static_cast<float>(translatedMin.z), invDim};
        *invSizes[cascade] =
            shader::ShaderFloat4{1.0f / sizeX, 1.0f / sizeY, 1.0f / sizeZ,
                                 TranslucencyLightingVolumeVoxelSize(box, settings.dim)};
    }

    out.translucencyLightingVolumeParameters =
        shader::ShaderFloat4{math::Max(0.0f, settings.positionOffsetRadius), 0.0f, 0.0f, 0.0f};
}

bool TranslucencyLightingVolumeUpdatesHistory(
    const TranslucencyLightingVolumeSettings& settings) noexcept {
    return settings.blur || settings.temporal;
}

void FillTranslucencyLightingVolumeTemporalSpace(
    const RenderView& view, const TranslucencyLightingVolumeBounds& bounds,
    const TranslucencyLightingVolumeHistory& previous, int32 dim, float historyWeight,
    TranslucencyLightingVolumeTemporalSpace& out) noexcept {
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        out.currentMin[cascade] = bounds.cascades[cascade].min - view.cameraLocation;
        out.currentVoxelSize[cascade] =
            TranslucencyLightingVolumeVoxelSize(bounds.cascades[cascade], dim);
        out.previousMin[cascade] = previous.min[cascade] - view.cameraLocation;
        out.previousVoxelSize[cascade] = previous.voxelSize[cascade];
    }

    out.historyWeight = math::Clamp(static_cast<double>(historyWeight), 0.0, 1.0);
}

TranslucencyVolumeTemporalTap
TranslucencyVolumeTemporalReproject(const TranslucencyLightingVolumeTemporalSpace& space,
                                    uint32 cascade, const IntVec3& coord, int32 dim) noexcept {
    TranslucencyVolumeTemporalTap tap;
    if (cascade >= TranslucencyLightingVolumeCascadeCount || dim <= 0) {
        return tap;
    }

    const double voxel = space.currentVoxelSize[cascade];
    const double previousVoxel = space.previousVoxelSize[cascade];
    // 직전 voxel 크기가 0 이하·비유한이면 history가 없다(셰이더와 같다).
    if (!(previousVoxel > 0.0) || !math::IsFinite(previousVoxel)) {
        return tap;
    }

    const Vec3d position =
        space.currentMin[cascade] + Vec3d(coord.x + 0.5, coord.y + 0.5, coord.z + 0.5) * voxel;
    const Vec3d offset = (position - space.previousMin[cascade]) * (1.0 / previousVoxel);
    // HLSL float → int 변환(0 쪽 자르기)이다: 자른 값이 [0, dim)이면 offset이 (−1, dim)이다. 범위
    // 밖 offset은 double에서 먼저 [0, dim − 1]로 잘라 바꾼다(int32 밖·NaN 변환 방지 — 셰이더 Load
    // clamp와 같은 좌표).
    const auto within = [dim](double value) { return value > -1.0 && value < dim; };
    const auto clamped = [dim](double value) {
        return value > 0.0 ? static_cast<int32>(math::Min(value, dim - 1.0)) : 0;
    };
    const bool inside = within(offset.x) && within(offset.y) && within(offset.z);
    double alpha = inside ? 1.0 : 0.0;
    if (cascade == 1) {
        alpha *= TranslucencyVolumeBorderLerpFactor(coord, 1.0 / dim);
    }

    tap.historyCoord = IntVec3(clamped(offset.x), clamped(offset.y), clamped(offset.z));
    tap.blend = space.historyWeight * alpha;
    return tap;
}

void UpdateTranslucencyLightingVolumeHistory(const TranslucencyLightingVolumeBounds& bounds,
                                             int32 dim,
                                             TranslucencyLightingVolumeHistory& history) noexcept {
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        history.min[cascade] = bounds.cascades[cascade].min;
        history.size[cascade] = bounds.cascades[cascade].size;
        history.voxelSize[cascade] =
            TranslucencyLightingVolumeVoxelSize(bounds.cascades[cascade], dim);
    }
}

TranslucencyVolumeUvs ComputeTranslucencyVolumeUvs(const TranslucencyLightingVolumeConstants& space,
                                                   const Vec3d& translatedPosition,
                                                   const Vec3d& offset) noexcept {
    const auto uvOf = [&](const shader::ShaderFloat4& min,
                          const shader::ShaderFloat4& invSize) noexcept {
        const double voxel = invSize.w;
        return Vec3d((translatedPosition.x + offset.x * voxel - min.x) * invSize.x,
                     (translatedPosition.y + offset.y * voxel - min.y) * invSize.y,
                     (translatedPosition.z + offset.z * voxel - min.z) * invSize.z);
    };
    TranslucencyVolumeUvs uvs;
    uvs.inner = uvOf(space.translucencyLightingVolumeMinInner,
                     space.translucencyLightingVolumeInvSizeInner);
    uvs.outer = uvOf(space.translucencyLightingVolumeMinOuter,
                     space.translucencyLightingVolumeInvSizeOuter);
    const auto factor = [](double uv) noexcept {
        return math::Clamp((0.5 - math::Abs(uv - 0.5)) * TranslucencyVolumeTransitionScale, 0.0,
                           1.0);
    };
    uvs.lerpFactor = factor(uvs.inner.x) * factor(uvs.inner.y) * factor(uvs.inner.z);
    return uvs;
}

Vec4d TranslucencyVolumeSHBasis(const Vec3d& direction) noexcept {
    return Vec4d(TranslucencyVolumeSHBand0, -TranslucencyVolumeSHBand1 * direction.y,
                 TranslucencyVolumeSHBand1 * direction.z, -TranslucencyVolumeSHBand1 * direction.x);
}

Vec4d TranslucencyVolumeLightingNonDirectional(const Vec4d& ambient) noexcept {
    // UE CalcDiffuseTransferSH1(1) = band 0 × 2π ÷ (1 + 1).
    const double transfer = TranslucencyVolumeSHBand0 * (2.0 * math::Pi<double> / 2.0);
    return Vec4d(ambient.x * transfer, ambient.y * transfer, ambient.z * transfer, ambient.w);
}

Vec4d TranslucencyVolumeLightingDirectional(const Vec4d& ambient, const Vec3d& directional,
                                            const Vec3d& normal,
                                            double directionalIntensity) noexcept {
    // UE CalcDiffuseTransferSH(N, 1): band 0 × 2π ÷ 2, band 1 × 2π ÷ 3.
    const double band0 = 2.0 * math::Pi<double> / 2.0;
    const double band1 = 2.0 * math::Pi<double> / 3.0;
    const Vec4d basis = TranslucencyVolumeSHBasis(normal * directionalIntensity);
    const Vec4d transfer(basis.x * band0, basis.y * band1, basis.z * band1, basis.w * band1);
    const double luminance = TranslucencyVolumeLuminance(Vec3d(ambient.x, ambient.y, ambient.z)) +
                             TranslucencyVolumeLuminanceEpsilon;
    const double channels[3] = {ambient.x, ambient.y, ambient.z};
    double lighting[3] = {};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double normalized = channels[channel] / luminance;
        const Vec4d coefficients(channels[channel], directional.x * normalized,
                                 directional.y * normalized, directional.z * normalized);
        lighting[channel] = math::Max(0.0, TranslucencyVolumeDot(coefficients, transfer));
    }

    return Vec4d(lighting[0], lighting[1], lighting[2], ambient.w);
}

namespace {

// UE TruncToInt32 앞에 값을 자른다(최종 clamp [0, Dim] 결과는 같다 — 큰 값의 int 넘침만 막는다).
int32 TranslucencyVolumeTrunc(double value, int32 dim) noexcept {
    return static_cast<int32>(math::Clamp(value, -2.0, static_cast<double>(dim) + 1.0));
}

// 광원 데이터 float4 칸에서 주입이 읽는 값이다(LightGrid.h PackForwardLightData 배치).
struct TranslucencyVolumeInjectLightData {
    Vec3d position;
    double invRadius = 0.0;
    Vec3d color;
    double falloffExponent = 0.0;
    Vec3d direction;
    uint32 kind = 0;
    double cosOuterCone = 0.0;
    double invCosConeDifference = 0.0;
    double sourceRadius = 0.0;
    Vec3d tangent;
    double sourceLength = 0.0;
    double barnCosAngle = 0.0;
    double barnLength = 0.0;
    // 광원 함수 정보 칸(칸 7.w — 0이면 없음)과 HV 그림자 기록(칸 10.y — 음수면 없음)이다.
    double lightFunctionRow = 0.0;
    double heterogeneousRecord = ForwardLightNoHeterogeneousVolumeShadow;
    // directional의 화소별 대기 투과율 기록 위치(칸 8.y — 0이면 없음, 53.6절)다.
    double atmosphereRecord = 0.0;
    // directional이 볼륨 라이트맵의 채널 0 가림을 정적 그림자로 쓰는가와, view 깊이에서 구운 값으로
    // 넘어가는 식(배율, 더할 값 — 칸 7.xy)이다.
    bool readsSunVisibility = false;
    double distanceFadeScale = 0.0;
    double distanceFadeBias = 0.0;
};

TranslucencyVolumeInjectLightData
TranslucencyVolumeDecodeLight(Span<const shader::ShaderFloat4> lightData, uint32 index) noexcept {
    const shader::ShaderFloat4* d = lightData.Data() + usize{index} * ForwardLightFloat4Count;
    TranslucencyVolumeInjectLightData light;
    light.position = Vec3d(d[0].x, d[0].y, d[0].z);
    light.invRadius = d[0].w;
    light.color = Vec3d(d[1].x, d[1].y, d[1].z);
    light.falloffExponent = d[1].w;
    light.direction = Vec3d(d[2].x, d[2].y, d[2].z);
    light.kind = static_cast<uint32>(d[2].w + 0.5f) % ForwardLightChannelScale;
    light.cosOuterCone = d[3].x;
    light.invCosConeDifference = d[3].y;
    light.sourceRadius = d[3].z;
    light.tangent = Vec3d(d[4].x, d[4].y, d[4].z);
    light.sourceLength = d[4].w;
    light.barnCosAngle = d[7].x;
    light.barnLength = d[7].y;
    light.lightFunctionRow = d[7].w;
    light.heterogeneousRecord = d[10].y;
    light.atmosphereRecord = d[AtmosphereTransmittanceRecordCell].y;
    const uint32 flags = static_cast<uint32>(d[5].z + 0.5f);
    light.readsSunVisibility = (flags & (1u << ForwardLightStaticShadowShift)) != 0;
    light.distanceFadeScale = d[7].x;
    light.distanceFadeBias = d[7].y;
    return light;
}

// 광원의 HV 그림자 기록이 있는가다(광원 칸 10.y ≥ 0 — 47.5e절, 52.8절 batch 조건).
bool TranslucencyVolumeHasHeterogeneousRecord(Span<const shader::ShaderFloat4> lightData,
                                              uint32 index) noexcept {
    const usize row = usize{index} * ForwardLightFloat4Count + 10;
    return row < lightData.Size() && lightData.Data()[row].y >= 0.0f;
}

double TranslucencyVolumeSaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

double TranslucencyVolumeSign(double value) noexcept {
    return value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0);
}

// UE IntegrateLight(FRect)다(Lighting/RectLight.rsh MakeRectLightRect·RectIrradianceLambert와 같은
// 식).
double TranslucencyVolumeRectFalloff(const Vec3d& toLight,
                                     const TranslucencyVolumeInjectLightData& light) noexcept {
    constexpr double BarnCosThreshold = 0.035;
    constexpr double BarnMinLength = 0.0001;
    constexpr double BarnMinCosEta = 0.001;
    constexpr double EdgeHalfPi = 1.5708;
    constexpr double EdgeSlope = 0.175;
    constexpr double SafeThreshold = 1.0e-4;
    const Vec3d axisY = light.tangent;
    const Vec3d axisZ = light.direction;
    const Vec3d axisX = Cross(axisY, axisZ);
    Vec3d origin = toLight;
    double extent[2] = {light.sourceRadius, light.sourceLength};
    if (light.barnCosAngle > BarnCosThreshold) {
        const double lightExtent[2] = {light.sourceRadius, light.sourceLength};
        double shading[3] = {Dot(axisX, toLight), Dot(axisY, toLight), Dot(axisZ, toLight)};
        const double cosTheta = light.barnCosAngle;
        const double sinTheta = math::Sqrt(1.0 - cosTheta * cosTheta);
        const double barnDepth = math::Min(shading[2], cosTheta * light.barnLength);
        const double ratio = barnDepth / math::Max(BarnMinLength, cosTheta * light.barnLength);
        const double barnSide = sinTheta * light.barnLength * ratio;
        double minXY[2];
        double maxXY[2];
        for (int axis = 0; axis < 2; ++axis) {
            const double sign = TranslucencyVolumeSign(shading[axis]);
            shading[axis] =
                sign * math::Max(math::Abs(shading[axis]), lightExtent[axis] + barnSide);
            const double corner = sign * (lightExtent[axis] + barnSide);
            const double projected = shading[axis] - corner;
            const double cosEta = math::Max(shading[2] - barnDepth, BarnMinCosEta);
            const double shadowSide = barnDepth * (math::Abs(projected) / cosEta);
            minXY[axis] =
                math::Clamp(-lightExtent[axis] + (shadowSide - barnSide) * math::Max(0.0, -sign),
                            -lightExtent[axis], lightExtent[axis]);
            maxXY[axis] =
                math::Clamp(lightExtent[axis] - (shadowSide - barnSide) * math::Max(0.0, sign),
                            -lightExtent[axis], lightExtent[axis]);
        }

        const double offset[2] = {0.5 * (minXY[0] + maxXY[0]), 0.5 * (minXY[1] + maxXY[1])};
        extent[0] = 0.5 * (maxXY[0] - minXY[0]);
        extent[1] = 0.5 * (maxXY[1] - minXY[1]);
        origin = origin - axisX * offset[0] - axisY * offset[1];
    }

    if (extent[0] == 0.0 || extent[1] == 0.0) {
        return 0.0;
    }

    const Vec3d local(Dot(axisX, origin), Dot(axisY, origin), Dot(axisZ, origin));
    const double x0 = local.x - extent[0];
    const double x1 = local.x + extent[0];
    const double y0 = local.y - extent[1];
    const double y1 = local.y + extent[1];
    const double z0 = local.z;
    const auto corner = [z0](double x, double y) noexcept {
        return Vec3d(x, y, z0) / math::Sqrt(x * x + y * y + z0 * z0);
    };
    const Vec3d l0 = corner(x0, y0);
    const Vec3d l1 = corner(x1, y0);
    const Vec3d l2 = corner(x1, y1);
    const Vec3d l3 = corner(x0, y1);
    const auto weight = [](double c) noexcept {
        return (EdgeHalfPi - EdgeSlope * c) / math::Sqrt(math::Max(c + 1.0, SafeThreshold));
    };
    const double w01 = weight(Dot(l0, l1));
    const double w12 = weight(Dot(l1, l2));
    const double w23 = weight(Dot(l2, l3));
    const double w30 = weight(Dot(l3, l0));
    const Vec3d vector = Cross(l1, l0 * -w01 + l2 * w12) + Cross(l3, l0 * w30 - l2 * w23);
    return 0.5 * vector.Length();
}

// 광원의 그림자 view(첫 float4 위치·수·배치 bit — 광원 데이터 칸 6 x·y, view 칸 6 w > 0)다(52.7절
// TLV3a — UE bAllocated). bit 폭을 넘는 view는 보지 않는다(단 ≤ 4·point 면 6).
struct TranslucencyVolumeShadowViews {
    uint32 first = 0;
    uint32 count = 0;
    uint32 placed = 0;
    // 가상 그림자를 읽는 광원이다. atlas의 view가 없다.
    bool isVirtual = false;

    bool HasShadow() const noexcept {
        return placed != 0 || isVirtual;
    }
};

constexpr uint32 TranslucencyVolumeMaxShadowViews = 32;

TranslucencyVolumeShadowViews
TranslucencyVolumeDecodeShadowViews(Span<const shader::ShaderFloat4> lightData,
                                    uint32 index) noexcept {
    TranslucencyVolumeShadowViews views;
    const usize base = usize{index} * ForwardLightFloat4Count;
    if (base + ForwardLightFloat4Count > lightData.Size()) {
        return views;
    }

    const shader::ShaderFloat4& d6 = lightData.Data()[base + 6];
    views.first = static_cast<uint32>(d6.x + 0.5f);
    // 음수는 가상 그림자의 맵 번호다.
    views.isVirtual = d6.y < 0.0f;
    views.count = math::Min(static_cast<uint32>(math::Max(d6.y, 0.0f) + 0.5f),
                            TranslucencyVolumeMaxShadowViews);
    for (uint32 view = 0; view < views.count; ++view) {
        const usize row = usize{views.first} + usize{view} * ShadowViewFloat4Count + 6;
        if (row < lightData.Size() && lightData.Data()[row].w > 0.0f) {
            views.placed |= 1u << view;
        }
    }

    return views;
}

Vec4d TranslucencyVolumeRow(Span<const shader::ShaderFloat4> lightData, usize row) noexcept {
    if (row >= lightData.Size()) {
        return Vec4d();
    }

    const shader::ShaderFloat4& value = lightData.Data()[row];
    return Vec4d(value.x, value.y, value.z, value.w);
}

// (P, 1) × 그림자 view 행렬(칸 0–3 — HLSL mul(float4(P, 1), float4x4(행 넷)))이다.
Vec4d TranslucencyVolumeShadowClip(Span<const shader::ShaderFloat4> lightData, usize base,
                                   const Vec3d& P) noexcept {
    const Vec4d r0 = TranslucencyVolumeRow(lightData, base);
    const Vec4d r1 = TranslucencyVolumeRow(lightData, base + 1);
    const Vec4d r2 = TranslucencyVolumeRow(lightData, base + 2);
    const Vec4d r3 = TranslucencyVolumeRow(lightData, base + 3);
    return r0 * P.x + r1 * P.y + r2 * P.z + r3;
}

// atlas 깊이 배열이 atlasSize²개를 다 갖는가다(아니면 그림자 항목의 그림자 항은 1 — 헤더 규칙).
bool TranslucencyVolumeAtlasUsable(const TranslucencyVolumeInjectOptions& options) noexcept {
    return options.atlasSize != 0 &&
           options.atlasDepths.Size() >= usize{options.atlasSize} * usize{options.atlasSize};
}

double TranslucencyVolumeAtlasDepth(const TranslucencyVolumeInjectOptions& options, int64 x,
                                    int64 y) noexcept {
    const int64 last = static_cast<int64>(options.atlasSize) - 1;
    const int64 cx = math::Clamp<int64>(x, 0, last);
    const int64 cy = math::Clamp<int64>(y, 0, last);
    return options.atlasDepths[static_cast<usize>(cy * options.atlasSize + cx)];
}

// 2D 그림자 view 하나의 가시도다(UE ComputeVolumeShadowing 2D 갈래 — point sampler 1 tap, bounds
// 밖·최대 깊이는 1, 저장 깊이 − depth bias와 비교, 52.7절). base는 그 view의 첫 float4다.
double TranslucencyVolumeShadow2D(Span<const shader::ShaderFloat4> lightData, usize base,
                                  const Vec3d& P,
                                  const TranslucencyVolumeInjectOptions& options) noexcept {
    const Vec4d parameters = TranslucencyVolumeRow(lightData, base + 6);
    if (!(parameters.w > 0.0) || !TranslucencyVolumeAtlasUsable(options)) {
        return 1.0;
    }

    const Vec4d clip = TranslucencyVolumeShadowClip(lightData, base, P);
    if (!(clip.w > 0.0)) {
        return 1.0;
    }

    const double depth = parameters.x > 0.5 ? clip.z : (clip.w - parameters.y) * parameters.z;
    const Vec4d mapping = TranslucencyVolumeRow(lightData, base + 4);
    const Vec4d bounds = TranslucencyVolumeRow(lightData, base + 5);
    const Vec4d extra = TranslucencyVolumeRow(lightData, base + 8);
    const double u = clip.x / clip.w * mapping.x + mapping.y;
    const double v = clip.y / clip.w * mapping.z + mapping.w;
    // UE ShadowmapMinMax 최대는 경계 두 칸을 포함한다(GetWorldToShadowMatrix).
    const double border = static_cast<double>(ShadowBorder) * extra.y;
    if (!(u >= bounds.x && v >= bounds.y && u <= bounds.z + border && v <= bounds.w + border)) {
        return 1.0;
    }

    const double stored =
        TranslucencyVolumeAtlasDepth(options, static_cast<int64>(math::Floor(u * extra.x)),
                                     static_cast<int64>(math::Floor(v * extra.x)));
    if (stored == 1.0) {
        return 1.0;
    }

    return depth < stored - extra.w ? 1.0 : 0.0;
}

// point·rect cube 그림자의 가시도다(UE CubemapHardwarePCF SHADOW_QUALITY 2 — 2×2 bilinear 비교,
// 수신 쪽 bias 0.03 × 512 ÷ 해상도를 Rocks point 식으로 건다, 52.7절).
double TranslucencyVolumeShadowCube(Span<const shader::ShaderFloat4> lightData,
                                    const TranslucencyVolumeShadowViews& views,
                                    const Vec3d& lightPosition, double invRadius, const Vec3d& P,
                                    const TranslucencyVolumeInjectOptions& options) noexcept {
    const Vec3d fromLight = P - lightPosition;
    if (!(fromLight.Length() * invRadius < 1.0) || !TranslucencyVolumeAtlasUsable(options)) {
        return 1.0;
    }

    const Vec3d magnitude(math::Abs(fromLight.x), math::Abs(fromLight.y), math::Abs(fromLight.z));
    uint32 face;
    if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z) {
        face = fromLight.x > 0.0 ? 1u : 0u;
    } else if (magnitude.y >= magnitude.z) {
        face = fromLight.y > 0.0 ? 3u : 2u;
    } else {
        face = fromLight.z > 0.0 ? 5u : 4u;
    }

    if (face >= views.count) {
        return 1.0;
    }

    const usize base = usize{views.first} + usize{face} * ShadowViewFloat4Count;
    const Vec4d parameters = TranslucencyVolumeRow(lightData, base + 6);
    if (!(parameters.w > 0.0)) {
        return 1.0;
    }

    const Vec4d clip = TranslucencyVolumeShadowClip(lightData, base, P);
    if (!(clip.w > 0.0)) {
        return 1.0;
    }

    const double nearZ = parameters.y;
    const double farZ = nearZ + 1.0 / parameters.z;
    const double c = nearZ * farZ * parameters.z;
    const double bias =
        TranslucencyVolumeCubeShadowDepthBiasScale * TranslucencyVolumeRow(lightData, base + 7).x;
    const double receiver = (clip.w * c / (c + bias) - nearZ) * parameters.z;
    const Vec4d mapping = TranslucencyVolumeRow(lightData, base + 4);
    const Vec4d bounds = TranslucencyVolumeRow(lightData, base + 5);
    const double atlas = TranslucencyVolumeRow(lightData, base + 8).x;
    const double u = math::Clamp(clip.x / clip.w * mapping.x + mapping.y, bounds.x, bounds.z);
    const double v = math::Clamp(clip.y / clip.w * mapping.z + mapping.w, bounds.y, bounds.w);
    const double px = u * atlas - 0.5;
    const double py = v * atlas - 0.5;
    const double fx = px - math::Floor(px);
    const double fy = py - math::Floor(py);
    const int64 x0 = static_cast<int64>(math::Floor(px));
    const int64 y0 = static_cast<int64>(math::Floor(py));
    const auto lit = [&](int64 x, int64 y) noexcept {
        return receiver <= TranslucencyVolumeAtlasDepth(options, x, y) ? 1.0 : 0.0;
    };
    const double top = lit(x0, y0) * (1.0 - fx) + lit(x0 + 1, y0) * fx;
    const double bottom = lit(x0, y0 + 1) * (1.0 - fx) + lit(x0 + 1, y0 + 1) * fx;
    return top * (1.0 - fy) + bottom * fy;
}

// 광원 함수 atlas 표본²(fade 앞 — 콜백, 없으면 1)이다. row > 0인 광원만 부른다.
double
TranslucencyVolumeLightFunctionSample(uint32 lightIndex, const Vec3d& position,
                                      const TranslucencyVolumeInjectOptions& options) noexcept {
    return options.samplers.lightFunction != nullptr
               ? options.samplers.lightFunction(options.samplers.context, lightIndex, position)
               : 1.0;
}

// 가상 그림자의 가시도(콜백, 없으면 1)다. 그 표지가 없는 항목은 1이다.
double TranslucencyVolumeVirtualShadow(const uint32* entry, const Vec3d& position,
                                       const TranslucencyVolumeInjectOptions& options) noexcept {
    const bool reads = (entry[7] & TranslucencyLightingVolumeInjectEntryVirtualShadow) != 0;
    return reads && options.samplers.virtualShadow != nullptr
               ? options.samplers.virtualShadow(options.samplers.context, entry[0], position)
               : 1.0;
}

// batch 항목의 광원 함수다(UE GetLocalLightFunctionCommon — voxel 중심, 카메라 거리 fade로 끈 밝기,
// Lighting/LightFunction.rsh ComputeLightFunctionMultiplier와 같은 식, 52.8절).
double TranslucencyVolumeBatchedLightFunction(
    Span<const shader::ShaderFloat4> lightData, uint32 lightIndex,
    const TranslucencyVolumeInjectLightData& light, const Vec3d& position,
    const TranslucencyVolumeInjectOptions& options) noexcept {
    if (!(light.lightFunctionRow > 0.0)) {
        return 1.0;
    }

    const Vec4d parameters =
        TranslucencyVolumeRow(lightData, static_cast<usize>(light.lightFunctionRow));
    const double value = TranslucencyVolumeLightFunctionSample(lightIndex, position, options);
    const double viewDistance = (options.cameraPosition - position).Length();
    // fade 거리 0 이하는 끈 밝기다(셰이더와 같다).
    const double alpha =
        parameters.x > 0.0
            ? math::Clamp((parameters.x - viewDistance) / (parameters.x * 0.2), 0.0, 1.0)
            : 0.0;
    return parameters.y + (value - parameters.y) * alpha;
}

// 따로 항목의 그림자 map 밖 그림자 항이다(UE 광원 PS — 조명 위치 P′의 광원 함수(fade 없음)·구름
// (directional만, lerp(1, T, 강도))·HV 투과율, 52.8절).
double TranslucencyVolumeSeparateShadowFactors(
    uint32 lightIndex, const TranslucencyVolumeInjectLightData& light, const Vec3d& position,
    const TranslucencyVolumeInjectOptions& options) noexcept {
    double factor = 1.0;
    if (light.lightFunctionRow > 0.0) {
        factor *= TranslucencyVolumeLightFunctionSample(lightIndex, position, options);
    }

    if (light.kind == static_cast<uint32>(RenderLightKind::Directional)) {
        for (uint32 atmosphere = 0; atmosphere < VolumetricCloudShadowMaxLights; ++atmosphere) {
            if (options.cloudShadowLights[atmosphere] >= 0 &&
                lightIndex == static_cast<uint32>(options.cloudShadowLights[atmosphere])) {
                const double transmittance =
                    options.samplers.cloudTransmittance != nullptr
                        ? options.samplers.cloudTransmittance(options.samplers.context, atmosphere,
                                                              position)
                        : 1.0;
                factor *= 1.0 + (transmittance - 1.0) * options.cloudShadowStrength[atmosphere];
                break;
            }
        }
    }

    if (light.heterogeneousRecord >= 0.0 && options.samplers.heterogeneousVolume != nullptr) {
        factor *= options.samplers.heterogeneousVolume(
            options.samplers.context, static_cast<uint32>(light.heterogeneousRecord), position);
    }

    return factor;
}

double TranslucencyVolumeBorderLerp(const IntVec3& coord, double invDim) noexcept {
    double border = 1.0;
    const int32 coords[3] = {coord.x, coord.y, coord.z};
    for (const int32 c : coords) {
        const double uv = (c + 0.5) * invDim;
        const double fade = uv * (1.0 + 4.0 * invDim) - 2.0 * invDim;
        border *= TranslucencyVolumeSaturate((0.5 - math::Abs(fade - 0.5)) *
                                             TranslucencyVolumeBorderTransitionScale);
    }

    return border;
}

void TranslucencyVolumeAccumulateSH(const Vec3d& L, const Vec3d& lighting,
                                    double directionalContribution,
                                    TranslucencyVolumeInjectSample& sample) noexcept {
    const Vec4d basis = TranslucencyVolumeSHBasis(L);
    sample.ambient = sample.ambient + Vec4d(lighting.x * basis.x, lighting.y * basis.x,
                                            lighting.z * basis.x, directionalContribution);
    sample.directional =
        sample.directional + Vec4d(TranslucencyVolumeLuminance(lighting * basis.y),
                                   TranslucencyVolumeLuminance(lighting * basis.z),
                                   TranslucencyVolumeLuminance(lighting * basis.w), 0.0);
}

} // namespace

Result<void>
GatherTranslucencyLightingVolumeLights(const ViewLights& lights, const ViewLightGrid& grid,
                                       const RenderLightTable& table,
                                       Array<TranslucencyLightingVolumeLight>& out) noexcept {
    out.Clear();
    const auto add = [&](uint32 slot, uint32 row) noexcept -> Result<void> {
        const RenderLightDesc& desc = table.Desc(row);
        if (!desc.affectTranslucentLighting) {
            return Result<void>::Success();
        }

        const HeterogeneousVolumeLightSphere sphere = HeterogeneousVolumeLightBoundingSphere(desc);
        TranslucencyLightingVolumeLight light;
        light.lightIndex = slot;
        light.directional = desc.kind == RenderLightKind::Directional;
        light.rect = desc.kind == RenderLightKind::Rect;
        light.center = sphere.center;
        light.radius = sphere.radius;
        return out.TryPushBack(light);
    };

    uint32 slot = 0;
    for (const uint32 row : lights.directional) {
        if (auto added = add(slot++, row); !added) {
            return added;
        }
    }

    for (uint32 index = 0; index < grid.localCount; ++index) {
        if (auto added = add(slot++, lights.local[index]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool TranslucencyLightingVolumeLightVoxelRange(const TranslucencyLightingVolumeCascade& cascade,
                                               int32 dim,
                                               const TranslucencyLightingVolumeLight& light,
                                               IntVec3& outMin, IntVec3& outMax) noexcept {
    if (light.directional) {
        outMin = IntVec3(0, 0, 0);
        outMax = IntVec3(dim, dim, dim);
        return dim > 0;
    }

    const double voxelSize = TranslucencyLightingVolumeVoxelSize(cascade, dim);
    if (!(voxelSize > 0.0) || !math::IsFinite(voxelSize)) {
        return false;
    }

    int32 mins[3];
    int32 maxs[3];
    bool valid = true;
    for (int axis = 0; axis < 3; ++axis) {
        const double low = (light.center[axis] - light.radius - cascade.min[axis]) / voxelSize;
        const double high = (light.center[axis] + light.radius - cascade.min[axis]) / voxelSize;
        if (!math::IsFinite(low) || !math::IsFinite(high)) {
            return false;
        }

        mins[axis] = math::Max(TranslucencyVolumeTrunc(low, dim), 0);
        maxs[axis] = math::Min(TranslucencyVolumeTrunc(high, dim) + 1, dim);
        valid = valid && maxs[axis] > mins[axis];
    }

    outMin = IntVec3(mins[0], mins[1], mins[2]);
    outMax = IntVec3(maxs[0], maxs[1], maxs[2]);
    return valid;
}

Result<void>
BuildTranslucencyLightingVolumeInjection(const TranslucencyLightingVolumeBounds& bounds,
                                         const TranslucencyLightingVolumeSettings& settings,
                                         Span<const TranslucencyLightingVolumeLight> lights,
                                         Span<const shader::ShaderFloat4> lightData,
                                         TranslucencyLightingVolumeInjection& out) noexcept {
    out.entries.Clear();
    out.dispatches.Clear();
    // 그림자 광원은 batch 묶음에 들지 않는다(UE InProjectedShadowInfo == nullptr 조건 — 52.7절).
    // HV 그림자 광원도 따로다(UE !bUseAdaptiveVolumetricShadowMap — 52.8절).
    const auto batched = [&settings,
                          lightData](const TranslucencyLightingVolumeLight& light) noexcept {
        return settings.batch && !light.directional &&
               (!light.rect || settings.accurateRectLights) &&
               !TranslucencyVolumeDecodeShadowViews(lightData, light.lightIndex).HasShadow() &&
               !TranslucencyVolumeHasHeterogeneousRecord(lightData, light.lightIndex);
    };
    const auto push = [&out](uint32 index, const IntVec3& min, const IntVec3& max,
                             uint32 shadow) noexcept {
        const uint32 values[TranslucencyLightingVolumeInjectEntryUints] = {
            index,
            static_cast<uint32>(min.x),
            static_cast<uint32>(min.y),
            static_cast<uint32>(min.z),
            static_cast<uint32>(max.x),
            static_cast<uint32>(max.y),
            static_cast<uint32>(max.z),
            shadow};
        for (const uint32 value : values) {
            if (auto pushed = out.entries.TryPushBack(value); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    };

    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        const TranslucencyLightingVolumeCascade& box = bounds.cascades[cascade];
        // batch 묶음 먼저, 그 뒤 따로 광원(UE InjectBatchedLightsForCascade → Unbatched)이다.
        for (uint32 pass = 0; pass < 2; ++pass) {
            const bool batchPass = pass == 0;
            const uint32 batchFirst = static_cast<uint32>(
                out.entries.Size() / TranslucencyLightingVolumeInjectEntryUints);
            for (const TranslucencyLightingVolumeLight& light : lights) {
                if (batched(light) != batchPass) {
                    continue;
                }

                IntVec3 min;
                IntVec3 max;
                if (!TranslucencyLightingVolumeLightVoxelRange(box, settings.dim, light, min,
                                                               max)) {
                    continue;
                }

                if (batchPass) {
                    if (auto pushed = push(light.lightIndex, min, max,
                                           TranslucencyLightingVolumeInjectEntryBatched);
                        !pushed) {
                        return pushed;
                    }

                    continue;
                }

                // 따로 광원: 그림자 광원은 directional이면 배치된 단마다, local이면 하나의 항목이다
                // (UE ShadowsToProject마다 AddLightForInjection — 52.7절). 그림자 없는 광원은 선택
                // 0.
                const TranslucencyVolumeShadowViews views =
                    TranslucencyVolumeDecodeShadowViews(lightData, light.lightIndex);
                const uint32 shadowItems =
                    views.placed == 0 || !light.directional ? 1u : views.count;
                for (uint32 view = 0; view < shadowItems; ++view) {
                    uint32 shadow =
                        views.isVirtual ? TranslucencyLightingVolumeInjectEntryVirtualShadow : 0u;
                    if (views.placed != 0) {
                        if (light.directional && (views.placed & (1u << view)) == 0) {
                            continue;
                        }

                        shadow = view + 1;
                    }

                    const uint32 entry = static_cast<uint32>(
                        out.entries.Size() / TranslucencyLightingVolumeInjectEntryUints);
                    if (auto pushed = push(light.lightIndex, min, max, shadow); !pushed) {
                        return pushed;
                    }

                    if (auto pushed = out.dispatches.TryPushBack(
                            TranslucencyLightingVolumeInjectDispatch{cascade, entry, 1u, false});
                        !pushed) {
                        return pushed;
                    }
                }
            }

            const uint32 batchEnd = static_cast<uint32>(out.entries.Size() /
                                                        TranslucencyLightingVolumeInjectEntryUints);
            if (batchPass && batchEnd > batchFirst) {
                if (auto pushed =
                        out.dispatches.TryPushBack(TranslucencyLightingVolumeInjectDispatch{
                            cascade, batchFirst, batchEnd - batchFirst, true});
                    !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

TranslucencyVolumeInjectSample TranslucencyLightingVolumeInjectVoxel(
    Span<const shader::ShaderFloat4> lightData, Span<const uint32> entries,
    const TranslucencyLightingVolumeInjectDispatch& dispatch,
    const TranslucencyLightingVolumeConstants& space, const IntVec3& coord,
    const TranslucencyVolumeInjectOptions& options) noexcept {
    TranslucencyVolumeInjectSample sample;
    const shader::ShaderFloat4& volumeMin = dispatch.cascade == 0
                                                ? space.translucencyLightingVolumeMinInner
                                                : space.translucencyLightingVolumeMinOuter;
    const double voxelSize = dispatch.cascade == 0 ? space.translucencyLightingVolumeInvSizeInner.w
                                                   : space.translucencyLightingVolumeInvSizeOuter.w;
    const Vec3d P(volumeMin.x + (coord.x + 0.5) * voxelSize,
                  volumeMin.y + (coord.y + 0.5) * voxelSize,
                  volumeMin.z + (coord.z + 0.5) * voxelSize);
    for (uint32 item = 0; item < dispatch.entryCount; ++item) {
        const uint32* entry = entries.Data() + usize{dispatch.firstEntry + item} *
                                                   TranslucencyLightingVolumeInjectEntryUints;
        const bool inside =
            coord.x >= static_cast<int32>(entry[1]) && coord.y >= static_cast<int32>(entry[2]) &&
            coord.z >= static_cast<int32>(entry[3]) && coord.x < static_cast<int32>(entry[4]) &&
            coord.y < static_cast<int32>(entry[5]) && coord.z < static_cast<int32>(entry[6]);
        if (!inside) {
            continue;
        }

        const uint32 shadowSelect = entry[7] & TranslucencyLightingVolumeInjectEntryShadowMask;
        const bool batchedEntry = (entry[7] & TranslucencyLightingVolumeInjectEntryBatched) != 0;
        const TranslucencyVolumeInjectLightData light =
            TranslucencyVolumeDecodeLight(lightData, entry[0]);
        const TranslucencyVolumeShadowViews views =
            TranslucencyVolumeDecodeShadowViews(lightData, entry[0]);
        if (light.kind == static_cast<uint32>(RenderLightKind::Directional)) {
            const Vec3d L = light.direction / light.direction.Length();
            const Vec3d lightingPosition = P - L * (0.5 * voxelSize);
            const double depth = Dot(P, options.viewForward);
            double masking = 1.0;
            double shadow = 1.0;
            if (shadowSelect != 0) {
                // 단 k 항목(UE 단 near·far 평면 clip·masking — 깊이는 voxel 중심, 52.7절).
                const uint32 cascadeIndex = shadowSelect - 1;
                const usize base = usize{views.first} + usize{cascadeIndex} * ShadowViewFloat4Count;
                const Vec4d split = TranslucencyVolumeRow(lightData, base + 7);
                const bool last = cascadeIndex + 1 >= views.count;
                const double nearDistance = depth - split.x;
                const double farDistance = last ? 1.0 : split.y - depth;
                if (nearDistance < 0.0 || farDistance < 0.0) {
                    continue;
                }

                double nearInv = 1.0;
                if (cascadeIndex > 0) {
                    const double previousFade =
                        TranslucencyVolumeRow(lightData, base - ShadowViewFloat4Count + 7).w;
                    nearInv = previousFade == 0.0 ? 1.0 : 1.0 / previousFade;
                }

                const double farInv =
                    last ? 1.0
                         : 1.0 / (split.w == 0.0 ? TranslucencyVolumeCascadeMinFarFadeRegion
                                                 : split.w);
                masking = TranslucencyVolumeSaturate(nearDistance * nearInv) *
                          TranslucencyVolumeSaturate(farDistance * farInv);
                if (options.directionalCsm) {
                    shadow = TranslucencyVolumeShadow2D(lightData, base, lightingPosition, options);
                }
            }

            // CSM 거리 밖으로 갈수록 구운 그림자다(30.7.4절 RS7e5b).
            if (light.readsSunVisibility) {
                const double ratio = TranslucencyVolumeSaturate(depth * light.distanceFadeScale +
                                                                light.distanceFadeBias);
                const double baked =
                    options.samplers.sunVisibility != nullptr
                        ? options.samplers.sunVisibility(options.samplers.context, lightingPosition)
                        : 1.0;
                shadow += (baked - shadow) * ratio * ratio;
            }

            if (options.directionalCsm) {
                shadow *= TranslucencyVolumeVirtualShadow(entry, lightingPosition, options);
            }

            // 광원 함수·구름·HV는 그림자 항에 곱한다(그림자 없는 directional도 — 52.8절).
            shadow *=
                TranslucencyVolumeSeparateShadowFactors(entry[0], light, lightingPosition, options);
            if (dispatch.cascade == 1) {
                // directional은 경계 voxel에서 그림자를 1로 푼다(UE lerp(1, 그림자, f)).
                const double border = TranslucencyVolumeBorderLerp(coord, volumeMin.w);
                shadow = 1.0 + (shadow - 1.0) * border;
            }

            // 화소별 대기 투과율(53.6절)을 켠 대기 광원은 조명 위치의 색을 쓴다.
            const Vec3d color =
                light.atmosphereRecord > 0.0
                    ? EvaluateAtmosphereTransmittanceRecord(
                          lightData.Data() + static_cast<usize>(light.atmosphereRecord + 0.5),
                          lightingPosition, L)
                    : light.color;
            TranslucencyVolumeInjectSample cascadeSample;
            TranslucencyVolumeAccumulateSH(L, color * (shadow / math::Pi<double>), shadow,
                                           cascadeSample);
            sample.ambient = sample.ambient + cascadeSample.ambient * masking;
            sample.directional = sample.directional + cascadeSample.directional * masking;
            continue;
        }

        const Vec3d toVoxel = light.position - P;
        if (!(1.0 / (light.invRadius * light.invRadius) > toVoxel.LengthSquared())) {
            continue;
        }

        const Vec3d L = toVoxel / toVoxel.Length();
        const Vec3d lightingPosition = P - L * (0.5 * voxelSize);
        const bool isRect = light.kind == static_cast<uint32>(RenderLightKind::Rect);
        const bool rectAsSpot = isRect && !options.accurateRect;
        const bool rect = isRect && options.accurateRect;
        const bool spot = light.kind == static_cast<uint32>(RenderLightKind::Spot) || rectAsSpot;
        Vec3d color = light.color;
        double falloffExponent = light.falloffExponent;
        double cosOuterCone = light.cosOuterCone;
        double invCosConeDifference = light.invCosConeDifference;
        if (rectAsSpot) {
            color = color * (2.0 * light.sourceRadius * light.sourceLength);
            falloffExponent = TranslucencyVolumeRectAsSpotFalloffExponent;
            cosOuterCone = TranslucencyVolumeRectAsSpotCosOuterCone;
            invCosConeDifference = TranslucencyVolumeRectAsSpotInvCosConeDifference;
        }

        const Vec3d toLight = light.position - lightingPosition;
        const double distSqr = toLight.LengthSquared();
        const Vec3d lightingL = toLight / math::Sqrt(distSqr);
        const bool inverseSquared = falloffExponent == 0.0;
        const double radiusRatio = distSqr * light.invRadius * light.invRadius;
        double attenuation =
            inverseSquared ? TranslucencyVolumeSaturate(1.0 - radiusRatio * radiusRatio) *
                                 TranslucencyVolumeSaturate(1.0 - radiusRatio * radiusRatio)
                           : platform::PlatformMath::Pow(
                                 1.0 - TranslucencyVolumeSaturate(radiusRatio), falloffExponent);
        if (spot) {
            const double cone = TranslucencyVolumeSaturate(
                (Dot(lightingL, light.direction) - cosOuterCone) * invCosConeDifference);
            attenuation *= cone * cone;
        }

        if (rect) {
            if (Dot(light.direction, lightingL) < 0.0) {
                attenuation = 0.0;
            }

            if (attenuation > 0.0) {
                attenuation *= TranslucencyVolumeRectFalloff(toLight, light);
            }
        } else if (inverseSquared) {
            attenuation *= 1.0 / (distSqr + 1.0);
        }

        if (!(attenuation > 0.0)) {
            continue;
        }

        double shadow = 1.0;
        if (shadowSelect != 0) {
            // spot은 2D 경로, point·rect(근사 rect 포함 — 이름 있는 차이)는 cube 경로다(52.7절).
            shadow =
                light.kind == static_cast<uint32>(RenderLightKind::Spot)
                    ? TranslucencyVolumeShadow2D(lightData, views.first, lightingPosition, options)
                    : TranslucencyVolumeShadowCube(lightData, views, light.position,
                                                   light.invRadius, lightingPosition, options);
        }

        shadow *= TranslucencyVolumeVirtualShadow(entry, lightingPosition, options);
        if (!batchedEntry) {
            // 따로 항목: 광원 함수(fade 없음)·HV는 조명 위치에서 그림자 항에 곱한다(52.8절).
            shadow *=
                TranslucencyVolumeSeparateShadowFactors(entry[0], light, lightingPosition, options);
        }

        if (dispatch.cascade == 1) {
            const double border = TranslucencyVolumeBorderLerp(coord, volumeMin.w);
            attenuation *= border;
            shadow *= border;
        }

        // batch 항목: 광원 함수는 voxel 중심에서 fade와 함께 조명에 곱한다(UE InjectBatchMainCS).
        const double lightFunction =
            batchedEntry
                ? TranslucencyVolumeBatchedLightFunction(lightData, entry[0], light, P, options)
                : 1.0;
        TranslucencyVolumeAccumulateSH(
            L, color * (lightFunction * attenuation * shadow / math::Pi<double>), 0.0, sample);
    }

    return sample;
}

Vec4d TranslucencyVolumeSpatialFilterVoxel(Span<const Vec4d> values, int32 dim,
                                           const IntVec3& coord) noexcept {
    if (dim <= 0 || values.Size() != static_cast<usize>(dim) * dim * dim || coord.x < 0 ||
        coord.y < 0 || coord.z < 0 || coord.x >= dim || coord.y >= dim || coord.z >= dim) {
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }

    const double size = static_cast<double>(dim);
    const auto texel = [&](int32 x, int32 y, int32 z) noexcept {
        const auto clamp = [dim](int32 value) noexcept {
            return value < 0 ? 0 : (value >= dim ? dim - 1 : value);
        };
        return values[static_cast<usize>(clamp(x)) +
                      static_cast<usize>(dim) *
                          (static_cast<usize>(clamp(y)) +
                           static_cast<usize>(dim) * static_cast<usize>(clamp(z)))];
    };
    // UE Texture3DSample(bilinear clamp): texel 공간 위치 uv × Dim − 0.5의 trilinear다.
    const auto sample = [&](const Vec3d& uv) noexcept {
        const Vec3d position = uv * size - Vec3d(0.5, 0.5, 0.5);
        const Vec3d base(platform::PlatformMath::Floor(position.x),
                         platform::PlatformMath::Floor(position.y),
                         platform::PlatformMath::Floor(position.z));
        const Vec3d f = position - base;
        const int32 x = static_cast<int32>(base.x);
        const int32 y = static_cast<int32>(base.y);
        const int32 z = static_cast<int32>(base.z);
        Vec4d sum(0.0, 0.0, 0.0, 0.0);
        for (int32 corner = 0; corner < 8; ++corner) {
            const int32 dx = corner & 1;
            const int32 dy = (corner >> 1) & 1;
            const int32 dz = (corner >> 2) & 1;
            const double weight = (dx != 0 ? f.x : 1.0 - f.x) * (dy != 0 ? f.y : 1.0 - f.y) *
                                  (dz != 0 ? f.z : 1.0 - f.z);
            sum = sum + texel(x + dx, y + dy, z + dz) * weight;
        }

        return sum;
    };

    const Vec3d uv = (Vec3d(static_cast<double>(coord.x), static_cast<double>(coord.y),
                            static_cast<double>(coord.z)) +
                      Vec3d(0.5, 0.5, 0.5)) /
                     size;
    const double half = 0.5 / size;
    // UE 표본 순서다((1,1,1)·(−1,1,1)·(1,−1,1)·(−1,−1,1)·(1,1,−1)·…).
    Vec4d total(0.0, 0.0, 0.0, 0.0);
    for (int32 tap = 0; tap < 8; ++tap) {
        const Vec3d offset((tap & 1) != 0 ? -half : half, (tap & 2) != 0 ? -half : half,
                           (tap & 4) != 0 ? -half : half);
        total = total + sample(uv + offset);
    }

    return total / 8.0;
}

double TranslucencyVolumeBorderLerpFactor(const IntVec3& coord, double invDim) noexcept {
    return TranslucencyVolumeBorderLerp(coord, invDim);
}

TranslucencyVolumeMarkRect TranslucencyVolumeMarkScaledRect(const IntVec2& viewRectMin,
                                                            const IntVec2& renderSize,
                                                            uint32 downsampleFactor) noexcept {
    // UE GetScaledRect: int *= float(0 쪽 자르기), max는 GetScaledExtent의 1 이상이다.
    const int32 factor = static_cast<int32>(math::Max(downsampleFactor, 1u));
    const IntVec2 min(viewRectMin.x / factor, viewRectMin.y / factor);
    const IntVec2 max(math::Max((viewRectMin.x + renderSize.x) / factor, 1),
                      math::Max((viewRectMin.y + renderSize.y) / factor, 1));
    TranslucencyVolumeMarkRect rect;
    rect.min = min;
    rect.size = IntVec2(math::Max(max.x - min.x, 0), math::Max(max.y - min.y, 0));
    return rect;
}

uint32 TranslucencyVolumeMarkHzbMip(uint32 downsampleFactor, uint32 hzbMipCount) noexcept {
    uint32 log2 = 0;
    for (uint32 value = math::Max(downsampleFactor, 1u); value > 1u; value >>= 1u) {
        ++log2;
    }

    const uint32 mip = log2 > 0 ? log2 - 1 : 0;
    return hzbMipCount == 0 ? 0 : math::Min(mip, hzbMipCount - 1);
}

void FillTranslucencyVolumeMarkConstants(const IntVec2& renderSize, const IntVec2& hzbSize,
                                         uint32 hzbMipCount, int32 dim,
                                         TranslucencyVolumeMarkConstants& out) noexcept {
    out = TranslucencyVolumeMarkConstants{};
    const bool useHzb =
        TranslucencyVolumeMarkHzbTest && hzbMipCount > 0 && hzbSize.x > 0 && hzbSize.y > 0;
    const uint32 mip =
        useHzb ? TranslucencyVolumeMarkHzbMip(TranslucencyVolumeMarkDownsampleFactor, hzbMipCount)
               : 0;
    if (useHzb) {
        out.translucencyVolumeMarkHzbUvFactorAndSize = {
            static_cast<float>(renderSize.x) / (2.0f * static_cast<float>(hzbSize.x)),
            static_cast<float>(renderSize.y) / (2.0f * static_cast<float>(hzbSize.y)),
            static_cast<float>(math::Max(hzbSize.x >> mip, 1)),
            static_cast<float>(math::Max(hzbSize.y >> mip, 1))};
    } else {
        out.translucencyVolumeMarkHzbUvFactorAndSize = {1.0f, 1.0f, 1.0f, 1.0f};
    }

    out.translucencyVolumeMarkParameters = {useHzb ? 1u : 0u, mip,
                                            static_cast<uint32>(math::Max(dim, 0)), 0u};
}

void MakeTranslucencyVolumeMarkViewConstants(const ViewConstants& scene,
                                             const TranslucencyVolumeMarkRect& rect,
                                             ViewConstants& out) noexcept {
    out = scene;
    const float width = static_cast<float>(math::Max(rect.size.x, 1));
    const float height = static_cast<float>(math::Max(rect.size.y, 1));
    out.renderSize = {width, height};
    out.invRenderSize = {1.0f / width, 1.0f / height};
    out.viewRectMin = {static_cast<float>(rect.min.x), static_cast<float>(rect.min.y)};
    out.msaaSampleCount = 1;
}

void TranslucencyVolumeMarkPosition(const TranslucencyLightingVolumeConstants& space,
                                    const Vec3d& translatedPosition, int32 dim,
                                    TranslucencyVolumeMarkVoxels& out) noexcept {
    out = TranslucencyVolumeMarkVoxels{};
    if (dim <= 0) {
        return;
    }

    const TranslucencyVolumeUvs uvs =
        ComputeTranslucencyVolumeUvs(space, translatedPosition, Vec3d(0.0, 0.0, 0.0));
    const double invDim = static_cast<double>(space.translucencyLightingVolumeMinInner.w);
    const auto mark = [&](const Vec3d& uv, uint32 cascade) noexcept {
        const IntVec3 bottom(
            static_cast<int32>(platform::PlatformMath::Floor(uv.x / invDim - 0.5)),
            static_cast<int32>(platform::PlatformMath::Floor(uv.y / invDim - 0.5)),
            static_cast<int32>(platform::PlatformMath::Floor(uv.z / invDim - 0.5)));
        for (uint32 corner = 0; corner < TranslucencyVolumeMarkCorners; ++corner) {
            const IntVec3 coord(bottom.x + static_cast<int32>(corner & 1u),
                                bottom.y + static_cast<int32>((corner >> 1u) & 1u),
                                bottom.z + static_cast<int32>((corner >> 2u) & 1u));
            if (coord.x >= 0 && coord.y >= 0 && coord.z >= 0 && coord.x < dim && coord.y < dim &&
                coord.z < dim) {
                out.corners[cascade][out.counts[cascade]++] = coord;
            }
        }
    };
    if (uvs.lerpFactor > 0.0) {
        mark(uvs.inner, 0);
    }

    if (uvs.lerpFactor < 1.0) {
        mark(uvs.outer, 1);
    }
}

uint32 TranslucencyVolumeMarkPackVoxel(const IntVec3& coord) noexcept {
    constexpr uint32 mask = (1u << TranslucencyVolumeMarkCoordBits) - 1u;
    return (static_cast<uint32>(coord.x) & mask) |
           ((static_cast<uint32>(coord.y) & mask) << TranslucencyVolumeMarkCoordBits) |
           ((static_cast<uint32>(coord.z) & mask) << (2u * TranslucencyVolumeMarkCoordBits));
}

IntVec3 TranslucencyVolumeMarkUnpackVoxel(uint32 packed) noexcept {
    constexpr uint32 mask = (1u << TranslucencyVolumeMarkCoordBits) - 1u;
    return IntVec3(static_cast<int32>(packed & mask),
                   static_cast<int32>((packed >> TranslucencyVolumeMarkCoordBits) & mask),
                   static_cast<int32>((packed >> (2u * TranslucencyVolumeMarkCoordBits)) & mask));
}

ComputeGroupCount TranslucencyVolumeMarkDispatchGroups(uint32 count) noexcept {
    return WrapGroupCount(GroupsFor(count, TranslucencyVolumeMarkIndirectThreads));
}

bool TranslucencyVolumeMarkDilate(Span<const uint32> marks, int32 dim, Span<uint32> out) noexcept {
    if (dim <= 0) {
        return false;
    }

    const usize count = static_cast<usize>(dim) * static_cast<usize>(dim) * static_cast<usize>(dim);
    if (marks.Size() != count || out.Size() != count) {
        return false;
    }

    for (uint32& value : out) {
        value = 0;
    }

    const auto index = [dim](int32 x, int32 y, int32 z) noexcept {
        return static_cast<usize>(x) +
               static_cast<usize>(dim) *
                   (static_cast<usize>(y) + static_cast<usize>(dim) * static_cast<usize>(z));
    };
    for (int32 z = 0; z < dim; ++z) {
        for (int32 y = 0; y < dim; ++y) {
            for (int32 x = 0; x < dim; ++x) {
                if (marks[index(x, y, z)] == 0) {
                    continue;
                }

                out[index(x, y, z)] = TranslucencyVolumeMarkValue;
                for (int32 dz = -1; dz <= 1; dz += 2) {
                    for (int32 dy = -1; dy <= 1; dy += 2) {
                        for (int32 dx = -1; dx <= 1; dx += 2) {
                            const int32 nx = x + dx;
                            const int32 ny = y + dy;
                            const int32 nz = z + dz;
                            if (nx >= 0 && ny >= 0 && nz >= 0 && nx < dim && ny < dim && nz < dim) {
                                out[index(nx, ny, nz)] = TranslucencyVolumeMarkValue;
                            }
                        }
                    }
                }
            }
        }
    }

    return true;
}

} // namespace rocks::render
