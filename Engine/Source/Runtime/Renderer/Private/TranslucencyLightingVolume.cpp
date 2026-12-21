#include <Renderer/TranslucencyLightingVolume.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/LightGrid.h>
#include <Renderer/PostExposure.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>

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
    return changed;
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
    return light;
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
                                         TranslucencyLightingVolumeInjection& out) noexcept {
    out.entries.Clear();
    out.dispatches.Clear();
    const auto batched = [&settings](const TranslucencyLightingVolumeLight& light) noexcept {
        return settings.batch && !light.directional && (!light.rect || settings.accurateRectLights);
    };
    const auto push = [&out](uint32 index, const IntVec3& min, const IntVec3& max) noexcept {
        const uint32 values[TranslucencyLightingVolumeInjectEntryUints] = {
            index,
            static_cast<uint32>(min.x),
            static_cast<uint32>(min.y),
            static_cast<uint32>(min.z),
            static_cast<uint32>(max.x),
            static_cast<uint32>(max.y),
            static_cast<uint32>(max.z),
            0u};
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

                const uint32 entry = static_cast<uint32>(
                    out.entries.Size() / TranslucencyLightingVolumeInjectEntryUints);
                if (auto pushed = push(light.lightIndex, min, max); !pushed) {
                    return pushed;
                }

                if (!batchPass) {
                    if (auto pushed = out.dispatches.TryPushBack(
                            TranslucencyLightingVolumeInjectDispatch{cascade, entry, 1u});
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
                            cascade, batchFirst, batchEnd - batchFirst});
                    !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

TranslucencyVolumeInjectSample
TranslucencyLightingVolumeInjectVoxel(Span<const shader::ShaderFloat4> lightData,
                                      Span<const uint32> entries,
                                      const TranslucencyLightingVolumeInjectDispatch& dispatch,
                                      const TranslucencyLightingVolumeConstants& space,
                                      const IntVec3& coord, bool accurateRect) noexcept {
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

        const TranslucencyVolumeInjectLightData light =
            TranslucencyVolumeDecodeLight(lightData, entry[0]);
        if (light.kind == static_cast<uint32>(RenderLightKind::Directional)) {
            const Vec3d L = light.direction / light.direction.Length();
            TranslucencyVolumeAccumulateSH(L, light.color / math::Pi<double>, 1.0, sample);
            continue;
        }

        const Vec3d toVoxel = light.position - P;
        if (!(1.0 / (light.invRadius * light.invRadius) > toVoxel.LengthSquared())) {
            continue;
        }

        const Vec3d L = toVoxel / toVoxel.Length();
        const Vec3d lightingPosition = P - L * (0.5 * voxelSize);
        const bool isRect = light.kind == static_cast<uint32>(RenderLightKind::Rect);
        const bool rectAsSpot = isRect && !accurateRect;
        const bool rect = isRect && accurateRect;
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
        if (dispatch.cascade == 1) {
            const double invDim = volumeMin.w;
            double border = 1.0;
            const int32 coords[3] = {coord.x, coord.y, coord.z};
            for (const int32 c : coords) {
                const double uv = (c + 0.5) * invDim;
                const double fade = uv * (1.0 + 4.0 * invDim) - 2.0 * invDim;
                border *= TranslucencyVolumeSaturate((0.5 - math::Abs(fade - 0.5)) *
                                                     TranslucencyVolumeBorderTransitionScale);
            }

            attenuation *= border;
            shadow *= border;
        }

        TranslucencyVolumeAccumulateSH(L, color * (attenuation * shadow / math::Pi<double>), 0.0,
                                       sample);
    }

    return sample;
}

} // namespace rocks::render
