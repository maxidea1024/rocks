#include <Renderer/TranslucencyLightingVolume.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/PostExposure.h>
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

} // namespace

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

} // namespace rocks::render
