#include <Renderer/HeterogeneousVolumeShadow.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/HeterogeneousVolumeAvsm.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderHeterogeneousVolumeTable.h>
#include <Renderer/RenderLightTable.h>

namespace rocks::render {

namespace {

using platform::PlatformMath;

// UE ScreenMatrix = Scale(0.5, −0.5, −0.5) · Translation(0.5, 0.5, 0.5)다(행 벡터).
Mat4d ShadowScreenMatrix() noexcept {
    return Mat4d::Scale(Vec3d(0.5, -0.5, -0.5)) * Mat4d::Translation(Vec3d(0.5, 0.5, 0.5));
}

// UE FaceMatrix(행 (0,0,1,0)·(0,1,0,0)·(−1,0,0,0)·(0,0,0,1)) — light x(빛 방향)를 깊이로 보낸다.
Mat4d ShadowFaceMatrix() noexcept {
    return Mat4d::FromRows(Vec4d(0.0, 0.0, 1.0, 0.0), Vec4d(0.0, 1.0, 0.0, 0.0),
                           Vec4d(-1.0, 0.0, 0.0, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0));
}

// UE FInverseRotationMatrix(L.Rotation())다.
Mat4d InverseRotationOf(const Vec3d& direction) noexcept {
    return MakeInverseRotation(Rotator<double>::FromDirection(direction).ToQuaternion());
}

HeterogeneousVolumeBounds PointBounds(const Vec3d& point) noexcept {
    return HeterogeneousVolumeBounds{point, Vec3d(), 0.0};
}

// 점들을 차례로 더한 bounds다(UE FBoxSphereBounds::Builder += 점 — 순서대로 합친다).
HeterogeneousVolumeBounds BoundsOfPoints(const Vec3d* points, usize count) noexcept {
    HeterogeneousVolumeBounds bounds = PointBounds(points[0]);
    for (usize index = 1; index < count; ++index) {
        bounds = UnionHeterogeneousVolumeBounds(bounds, PointBounds(points[index]));
    }

    return bounds;
}

Vec3d TransformPoint(const Mat4d& matrix, const Vec3d& point) noexcept {
    return matrix.TransformPoint(point);
}

// UE GetFrustumVertices(ClipToWorld) — clip (±1, ±1, ±1)을 동차 나눗셈으로 보낸다.
void FrustumVertices(const Mat4d& clipToWorld, Vec3d (&out)[8]) noexcept {
    for (uint32 index = 0; index < 8; ++index) {
        const double x = (index & 1u) != 0 ? 1.0 : -1.0;
        const double y = ((index >> 1) & 1u) != 0 ? 1.0 : -1.0;
        const double z = ((index >> 2) & 1u) != 0 ? 1.0 : -1.0;
        const Vec4d result = clipToWorld.TransformVector4(Vec4d(x, y, z, 1.0));
        out[index] = Vec3d(result.x / result.w, result.y / result.w, result.z / result.w);
    }
}

// 방식 1·2 공통(UE :2525–2580·:2608–2660): world 꼭짓점 8개에서 ToLight·중심·반 크기를 정하고
// pixel snapping을 건다. translation·scale·원점을 채운다.
void FitCascadeToVertices(const Vec3d (&worldVertices)[8], const Vec3d& lightDirection,
                          const Mat4d& rotation, int32 snapping, int32 resolution,
                          double& maxTraceDistance, Mat4d& translation, Mat4d& scale,
                          Vec3d& worldOrigin) noexcept {
    HeterogeneousVolumeBounds worldBounds = BoundsOfPoints(worldVertices, 8);
    const double maxRadius = math::Max(worldBounds.sphereRadius, maxTraceDistance / 2.0);
    Vec3d toLight = worldBounds.origin - lightDirection * maxRadius;
    worldOrigin = toLight;
    maxTraceDistance = maxRadius * 2.0;
    const Mat4d worldToLight = Mat4d::Translation(-toLight) * rotation;
    auto inverse = worldToLight.TryInverse();
    const Mat4d lightToWorld = inverse ? inverse.Value() : Mat4d::Identity();
    Vec3d lightVertices[9];
    for (uint32 index = 0; index < 8; ++index) {
        lightVertices[index] = TransformPoint(worldToLight, worldVertices[index]);
    }

    lightVertices[8] = Vec3d();
    HeterogeneousVolumeBounds lightBounds = BoundsOfPoints(lightVertices, 9);
    worldBounds.origin = TransformPoint(lightToWorld, lightBounds.origin);
    if (snapping > 0) {
        const double pixelDistance =
            math::Max(lightBounds.extent.y, lightBounds.extent.z) / static_cast<double>(resolution);
        const double quantum = static_cast<double>(snapping) * pixelDistance;
        if (quantum > 0.0) {
            const Vec3d snapped(PlatformMath::Floor(worldBounds.origin.x / quantum) * quantum,
                                PlatformMath::Floor(worldBounds.origin.y / quantum) * quantum,
                                PlatformMath::Floor(worldBounds.origin.z / quantum) * quantum);
            const Vec3d delta = snapped - worldBounds.origin;
            worldBounds.origin = snapped;
            const double units[2] = {
                PlatformMath::Floor(lightBounds.extent.y / quantum + 1.0) + 1.0,
                PlatformMath::Floor(lightBounds.extent.z / quantum + 1.0) + 1.0};
            lightBounds.extent.y = units[0] * quantum;
            lightBounds.extent.z = units[1] * quantum;
            toLight += delta;
            worldOrigin = toLight;
        }
    }

    translation = Mat4d::Translation(-worldBounds.origin);
    scale = Mat4d::Scale(
        Vec3d(1.0 / lightBounds.extent.x, 1.0 / lightBounds.extent.y, 1.0 / lightBounds.extent.z));
}

Result<void> FinishFace(const Mat4d& translatedToWorldShadow, const Vec3d& translatedOrigin,
                        const Vec3d& lightDirection, HeterogeneousVolumeShadowFace& face) noexcept {
    face.translatedWorldToShadow = translatedToWorldShadow;
    auto inverse = translatedToWorldShadow.TryInverse();
    if (!inverse) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    face.shadowToTranslatedWorld = inverse.Value();
    face.translatedOrigin = translatedOrigin;
    face.plane = Vector4<double>(lightDirection.x, lightDirection.y, lightDirection.z,
                                 -Dot(translatedOrigin, lightDirection));
    return Result<void>::Success();
}

// spot 맵: 그림자 view 투영(reversed-Z — 광원 쪽 1)을 맵 전체 uv로 보낸다(47.5e절 결정).
Mat4d SpotTranslatedWorldToShadow(const ShadowViewSetup& setup,
                                  const Vec3d& cameraLocation) noexcept {
    const Vec3d origin = setup.origin - cameraLocation;
    const double n = setup.nearZ;
    const double f = setup.farZ;
    const Vec3d a0 = setup.axisX * setup.cotHalfFov;
    const Vec3d a1 = setup.axisY * setup.cotHalfFov;
    const Vec3d a3 = setup.axisZ;
    const Vec3d a2 = setup.axisZ * (n / (n - f));
    const double b0 = -Dot(a0, origin);
    const double b1 = -Dot(a1, origin);
    const double b3 = -Dot(a3, origin);
    const double b2 = -Dot(a2, origin) + n * (f / (f - n));
    const Mat4d clip = Mat4d::FromColumns(
        Vector4<double>(a0.x, a0.y, a0.z, b0), Vector4<double>(a1.x, a1.y, a1.z, b1),
        Vector4<double>(a2.x, a2.y, a2.z, b2), Vector4<double>(a3.x, a3.y, a3.z, b3));
    return clip * Mat4d::Scale(Vec3d(0.5, -0.5, 1.0)) * Mat4d::Translation(Vec3d(0.5, 0.5, 0.0));
}

float SafeReciprocal(float value) noexcept {
    return value > 0.0f ? 1.0f / value : 0.0f;
}

} // namespace

bool HeterogeneousVolumeShadowsForLightType(const HeterogeneousVolumeSettings& settings,
                                            RenderLightKind kind) noexcept {
    switch (kind) {
    case RenderLightKind::Directional:
        return settings.lightTypeDirectional && settings.shadowLightTypeDirectional;
    case RenderLightKind::Point:
        return settings.lightTypePoint && settings.shadowLightTypePoint;
    case RenderLightKind::Spot:
        return settings.lightTypeSpot && settings.shadowLightTypeSpot;
    case RenderLightKind::Rect:
        return settings.lightTypeRect && settings.shadowLightTypeRect;
    }

    return false;
}

HeterogeneousVolumeCascadeMode
HeterogeneousVolumeShadowCascadeMode(const HeterogeneousVolumeSettings& settings) noexcept {
    if (!HeterogeneousVolumeShadowsForLightType(settings, RenderLightKind::Directional) ||
        settings.shadowCascades == 0) {
        return HeterogeneousVolumeCascadeMode::Disabled;
    }

    return static_cast<HeterogeneousVolumeCascadeMode>(math::Clamp(settings.shadowCascades, 0, 3));
}

int32 HeterogeneousVolumeShadowPixelSnapping(const HeterogeneousVolumeSettings& settings) noexcept {
    if (HeterogeneousVolumeShadowCascadeMode(settings) ==
        HeterogeneousVolumeCascadeMode::Disabled) {
        return 0;
    }

    return settings.shadowCascadePixelSnapping;
}

int32 HeterogeneousVolumeShadowResolution(const HeterogeneousVolumeSettings& settings) noexcept {
    return math::Clamp(settings.shadowResolution, 1, HeterogeneousVolumeShadowMaxResolution);
}

HeterogeneousVolumeBounds
UnionHeterogeneousVolumeBounds(const HeterogeneousVolumeBounds& a,
                               const HeterogeneousVolumeBounds& b) noexcept {
    const BoxSphereBounds<double> joined =
        UnionBoxSphereBounds(BoxSphereBounds<double>{a.origin, a.extent, a.sphereRadius},
                             BoxSphereBounds<double>{b.origin, b.extent, b.sphereRadius});
    return HeterogeneousVolumeBounds{joined.origin, joined.boxExtent, joined.sphereRadius};
}

Result<HeterogeneousVolumeShadowMapSetup>
SetupHeterogeneousVolumeShadowMap(const HeterogeneousVolumeSettings& settings,
                                  const HeterogeneousVolumeShadowSetupInput& input) noexcept {
    using SetupResult = Result<HeterogeneousVolumeShadowMapSetup>;
    if (input.view == nullptr || input.light == nullptr) {
        return SetupResult::Failure(ErrorCode::InvalidArgument);
    }

    const RenderView& view = *input.view;
    const RenderLightDesc& light = *input.light;
    const Vec3d camera = view.cameraLocation;
    // translated → world(UE TranslatedWorldToWorldMatrix = Translation(−PreViewTranslation))다.
    const Mat4d translatedToWorld = Mat4d::Translation(camera);
    // 빛이 나아가는 방향(UE GetDirection — Rocks desc.direction은 그 반대)이다.
    const Vec3d L = (-light.direction).NormalizedOr(Vec3d(0.0, 0.0, -1.0));
    HeterogeneousVolumeShadowMapSetup setup;
    setup.resolution = HeterogeneousVolumeShadowResolution(settings);
    setup.maxTraceDistance = static_cast<double>(settings.maxShadowTraceDistance);
    const Mat4d face = ShadowFaceMatrix();
    const Mat4d screen = ShadowScreenMatrix();
    const HeterogeneousVolumeBounds& global = input.globalBounds;
    if (light.kind == RenderLightKind::Directional) {
        setup.directional = true;
        const Mat4d rotation = InverseRotationOf(L);
        const HeterogeneousVolumeCascadeMode mode = HeterogeneousVolumeShadowCascadeMode(settings);
        if (mode == HeterogeneousVolumeCascadeMode::Disabled || input.voxelGrid) {
            // cascade 없음(UE :2770–2795, 격자 맵 :3990–4020): globalBounds 구 하나.
            setup.faceCount = 1;
            const Mat4d worldToShadow =
                Mat4d::Translation(-global.origin) * rotation *
                Mat4d::Scale(Vec3d(1.0 / global.sphereRadius, 1.0 / global.sphereRadius,
                                   1.0 / global.sphereRadius)) *
                face * screen;
            const Vec3d origin = global.origin - L * global.sphereRadius - camera;
            if (auto finished =
                    FinishFace(translatedToWorld * worldToShadow, origin, L, setup.faces[0]);
                !finished) {
                return SetupResult::Failure(finished.Error());
            }

            return Result<HeterogeneousVolumeShadowMapSetup>::Success(Move(setup));
        }

        const usize cascadeCount = math::Min(input.lightViews.Size(),
                                             static_cast<usize>(HeterogeneousVolumeShadowMaxFaces));
        if (cascadeCount == 0) {
            return SetupResult::Failure(ErrorCode::InvalidArgument);
        }

        setup.cascaded = true;
        setup.faceCount = static_cast<uint32>(cascadeCount);
        const HeterogeneousVolumeCascadeMode cascadeMode =
            cascadeCount == 1 ? HeterogeneousVolumeCascadeMode::Disabled : mode;
        const int32 snapping = HeterogeneousVolumeShadowPixelSnapping(settings);
        double maxTraceDistance = setup.maxTraceDistance;
        for (usize index = 0; index < cascadeCount; ++index) {
            const ShadowViewSetup& cascadeView = *input.lightViews[index];
            const CsmCascade& cascade = cascadeView.cascade;
            Mat4d translation = Mat4d::Identity();
            Mat4d scale = Mat4d::Identity();
            Vec3d worldOrigin;
            if (cascadeMode == HeterogeneousVolumeCascadeMode::Frustums) {
                // 단 frustum(UE :2500–2525 — 표준 깊이 FPerspectiveMatrix, 꼭짓점 z ∈ {−1, 1}).
                const Mat4d& projection = view.viewToClipNoJitter;
                const double aspect = projection.At(1, 1) / projection.At(0, 0);
                const double fov = view.projection == ViewProjection::Perspective
                                       ? math::Atan(1.0 / projection.At(0, 0))
                                       : math::Pi<double> / 4.0;
                auto perspective = TryMakePerspective(fov, aspect, 1.0, cascade.splitNear,
                                                      cascade.splitFar, DepthRange::Standard);
                if (!perspective) {
                    return SetupResult::Failure(ErrorCode::InvalidArgument);
                }

                const Mat4d worldToView = Mat4d::Translation(-camera) * view.translatedWorldToView;
                auto cascadeToWorld = (worldToView * perspective.Value()).TryInverse();
                if (!cascadeToWorld) {
                    return SetupResult::Failure(ErrorCode::InvalidArgument);
                }

                Vec3d vertices[8];
                FrustumVertices(cascadeToWorld.Value(), vertices);
                FitCascadeToVertices(vertices, L, rotation, snapping, setup.resolution,
                                     maxTraceDistance, translation, scale, worldOrigin);
            } else if (cascadeMode == HeterogeneousVolumeCascadeMode::Clipmaps) {
                // 카메라 중심 box(UE :2584–2600).
                const double far = cascade.splitFar;
                Vec3d vertices[8];
                for (uint32 corner = 0; corner < 8; ++corner) {
                    const Vec3d sign(((corner >> 2) & 1u) != 0 ? 1.0 : -1.0,
                                     ((corner >> 1) & 1u) != 0 ? 1.0 : -1.0,
                                     (corner & 1u) != 0 ? 1.0 : -1.0);
                    vertices[corner] = camera + Vec3d(sign.x * far, sign.y * far, sign.z * far);
                }

                FitCascadeToVertices(vertices, L, rotation, snapping, setup.resolution,
                                     maxTraceDistance, translation, scale, worldOrigin);
            } else {
                // autofit(단과 겹치는 볼륨 — 없으면 global)과 단 하나(UE :2663–2700).
                const HeterogeneousVolumeBounds& bounds =
                    cascadeMode == HeterogeneousVolumeCascadeMode::Autofit &&
                            index < input.cascadeBounds.Size()
                        ? input.cascadeBounds[index]
                        : global;
                translation = Mat4d::Translation(-bounds.origin);
                const double inverseRadius = 1.0 / bounds.sphereRadius;
                scale = Mat4d::Scale(Vec3d(inverseRadius, inverseRadius, inverseRadius));
                worldOrigin = bounds.origin - L * bounds.sphereRadius;
            }

            const Mat4d worldToShadow = translation * rotation * scale * face * screen;
            HeterogeneousVolumeShadowFace& out = setup.faces[index];
            if (auto finished =
                    FinishFace(translatedToWorld * worldToShadow, worldOrigin - camera, L, out);
                !finished) {
                return SetupResult::Failure(finished.Error());
            }

            // near fade는 더 가까운 단(면 i + 1 — 먼 단부터 놓는다)의 fade다(47.5e절 개정 516).
            const double nearFade =
                index + 1 < cascadeCount ? input.lightViews[index + 1]->cascade.fadeLength : 0.0;
            out.splitDepths =
                Vector4<double>(cascade.splitNear, cascade.splitFar, nearFade, cascade.fadeLength);
        }

        if (cascadeMode == HeterogeneousVolumeCascadeMode::Frustums ||
            cascadeMode == HeterogeneousVolumeCascadeMode::Clipmaps) {
            setup.maxTraceDistance = maxTraceDistance;
        }

        return Result<HeterogeneousVolumeShadowMapSetup>::Success(Move(setup));
    }

    const Vec3d lightTranslated = light.position - camera;
    if (light.kind == RenderLightKind::Spot) {
        if (input.lightViews.IsEmpty()) {
            return SetupResult::Failure(ErrorCode::InvalidArgument);
        }

        setup.faceCount = 1;
        if (auto finished = FinishFace(SpotTranslatedWorldToShadow(*input.lightViews[0], camera),
                                       lightTranslated, L, setup.faces[0]);
            !finished) {
            return SetupResult::Failure(finished.Error());
        }

        return Result<HeterogeneousVolumeShadowMapSetup>::Success(Move(setup));
    }

    // point·rect 6면(UE :2800–2832 — 회전 보정은 47.5e절 결정으로 생략).
    static constexpr double FaceDirections[6][6] = {
        {-1.0, 0.0, 0.0, 0.0, 0.0, 1.0}, {1.0, 0.0, 0.0, 0.0, 0.0, 1.0},
        {0.0, -1.0, 0.0, 0.0, 0.0, 1.0}, {0.0, 1.0, 0.0, 0.0, 0.0, 1.0},
        {0.0, 0.0, -1.0, 1.0, 0.0, 0.0}, {0.0, 0.0, 1.0, 1.0, 0.0, 0.0}};
    // 격자 맵은 near 1(UE :4060 FPerspectiveMatrix(π/4, r, r, 1.0, 반경))이다.
    const double resolution = static_cast<double>(setup.resolution);
    const double nearPlane =
        input.voxelGrid ? 1.0 : static_cast<double>(settings.shadowNearClippingDistance);
    auto perspective = TryMakePerspective(math::Pi<double> / 4.0, resolution, resolution, nearPlane,
                                          light.attenuationRadius, DepthRange::Standard);
    if (!perspective) {
        return SetupResult::Failure(ErrorCode::InvalidArgument);
    }

    setup.faceCount = HeterogeneousVolumeShadowMaxFaces;
    const Mat4d toLight = Mat4d::Translation(-lightTranslated);
    for (uint32 index = 0; index < HeterogeneousVolumeShadowMaxFaces; ++index) {
        const double* d = FaceDirections[index];
        auto lookFrom = TryMakeLookFrom(Vec3d(), Vec3d(d[0], d[1], d[2]), Vec3d(d[3], d[4], d[5]));
        if (!lookFrom) {
            return SetupResult::Failure(ErrorCode::InvalidArgument);
        }

        const Mat4d matrix = toLight * lookFrom.Value() * perspective.Value() * screen;
        if (auto finished = FinishFace(matrix, lightTranslated, L, setup.faces[index]); !finished) {
            return SetupResult::Failure(finished.Error());
        }

        // 격자 맵은 면 0만 평면을 둔다(UE :4070–4085 — 표본은 directional만 평면을 읽는다).
        if (input.voxelGrid && index > 0) {
            setup.faces[index].plane = Vector4<double>(0.0, 0.0, 0.0, 0.0);
        }
    }

    return Result<HeterogeneousVolumeShadowMapSetup>::Success(Move(setup));
}

float HeterogeneousVolumeShadowLodFactor(const HeterogeneousVolumeSettings& settings,
                                         const HeterogeneousVolumeShadowMapSetup& setup,
                                         const RenderLightDesc& light,
                                         const ShadowViewSetup* spotView,
                                         const RenderHeterogeneousVolumeDesc& volume,
                                         const HeterogeneousVolumeBounds& worldBounds,
                                         const HeterogeneousVolumeBounds& globalBounds) noexcept {
    if (setup.cascaded || !settings.continuousLod) {
        return 1.0f;
    }

    const int32 minimumResolution =
        math::Max(math::Min(volume.voxelResolution.x,
                            math::Min(volume.voxelResolution.y, volume.voxelResolution.z)),
                  1);
    const float maxLod = static_cast<float>(
        PlatformMath::Floor(PlatformMath::Log2(static_cast<double>(minimumResolution))));
    float lod = maxLod;
    float bias = 0.0f;
    if (light.kind != RenderLightKind::Spot) {
        // 직교 식(UE :818–825): bias는 0이고 볼륨·CLOD bias를 LOD에 더한다.
        const Vec3d ratio(globalBounds.extent.x / worldBounds.extent.x,
                          globalBounds.extent.y / worldBounds.extent.y,
                          globalBounds.extent.z / worldBounds.extent.z);
        const float viewLod = math::Max(static_cast<float>(PlatformMath::Log2(ratio.Length())) +
                                            volume.mipBias + settings.continuousLodBias,
                                        0.0f);
        lod = math::Min(viewLod, lod);
        return HeterogeneousVolumeLodFactor(lod, bias);
    }

    const bool overlaps = spotView == nullptr || ShadowCasterOverlaps(*spotView, worldBounds.origin,
                                                                      worldBounds.sphereRadius);
    if (overlaps) {
        // 원근 식(UE :826–850 — 가로 FOV π/4, 폭 = 해상도, 축소 1).
        const double tanHalfFov = math::Tan(math::Pi<double> / 8.0);
        const double pixelWidth = tanHalfFov / (static_cast<double>(setup.resolution) * 0.5);
        const double distance =
            math::Max((worldBounds.origin - light.position).Length() - worldBounds.sphereRadius,
                      static_cast<double>(settings.shadowNearClippingDistance));
        const double maxExtent =
            math::Max(worldBounds.extent.x, math::Max(worldBounds.extent.y, worldBounds.extent.z));
        const double coverage = 2.0 * maxExtent / (distance * pixelWidth);
        const float viewLod = math::Max(static_cast<float>(PlatformMath::Log2(
                                            static_cast<double>(minimumResolution) / coverage)),
                                        0.0f);
        lod = math::Min(viewLod, maxLod);
    }

    bias = math::Min(volume.mipBias + settings.continuousLodBias, maxLod - lod);
    return HeterogeneousVolumeLodFactor(lod, bias);
}

bool HeterogeneousVolumeCompositeAfterTranslucency(
    const HeterogeneousVolumeSettings& settings) noexcept {
    return !settings.translucencyComposite || math::Clamp(settings.composition, 0, 1) == 1;
}

bool HeterogeneousVolumeBeerCameraMap(const HeterogeneousVolumeSettings& settings) noexcept {
    return settings.translucencyComposite && math::Clamp(settings.translucencyType, 0, 1) == 1;
}

bool HeterogeneousVolumeAvsmCameraMap(const HeterogeneousVolumeSettings& settings) noexcept {
    return settings.translucencyComposite && math::Clamp(settings.translucencyType, 0, 1) == 0;
}

bool HeterogeneousVolumeOverlappingVolumes(const HeterogeneousVolumeSettings& settings) noexcept {
    return HeterogeneousVolumeAvsmCameraMap(settings) && settings.supportOverlappingVolumes;
}

int32 HeterogeneousVolumeShadowCameraDownsampleFactor(
    const HeterogeneousVolumeSettings& settings) noexcept {
    return math::Max(settings.shadowCameraDownsampleFactor, 1);
}

Result<HeterogeneousVolumeCameraMapSetup>
SetupHeterogeneousVolumeCameraMap(const HeterogeneousVolumeSettings& settings,
                                  const RenderView& view) noexcept {
    using SetupResult = Result<HeterogeneousVolumeCameraMapSetup>;
    // AVSM 카메라 맵은 카메라 축소 배율·표본 수 상한 M이다(47.5e절 HV6c2 — UE
    // RenderAdaptiveVolumetricCameraMapWithLiveShading).
    const bool avsm = HeterogeneousVolumeAvsmCameraMap(settings);
    const int32 factor = avsm ? HeterogeneousVolumeShadowCameraDownsampleFactor(settings)
                              : HeterogeneousVolumeDownsampleFactor(settings);
    const IntVec2 size = HeterogeneousVolumeDownsampledSize(view.renderSize, factor);
    const double p00 = view.viewToClip.At(0, 0);
    // 직교 view는 만들지 않는다(UE는 원근 행렬만 만든다 — 47.5e절 결정).
    if (size.x <= 0 || size.y <= 0 || view.viewToClip.At(2, 3) == 0.0 || !(p00 > 0.0)) {
        return SetupResult::Failure(ErrorCode::InvalidArgument);
    }

    auto perspective = TryMakePerspective(
        PlatformMath::Atan(1.0 / p00), static_cast<double>(size.x), static_cast<double>(size.y),
        1.0, static_cast<double>(settings.maxTraceDistance), DepthRange::Standard);
    if (!perspective) {
        return SetupResult::Failure(ErrorCode::InvalidArgument);
    }

    HeterogeneousVolumeCameraMapSetup camera;
    camera.avsm = avsm;
    camera.width = size.x;
    camera.height = size.y;
    camera.downsampleFactor = factor;
    camera.maxSampleCount = avsm ? HeterogeneousVolumeAvsmSampleCount(settings)
                                 : HeterogeneousVolumeBeerCameraSampleCount;
    const Mat4d matrix = view.translatedWorldToView * perspective.Value() * ShadowScreenMatrix();
    auto inverse = matrix.TryInverse();
    if (!inverse) {
        return SetupResult::Failure(ErrorCode::InvalidArgument);
    }

    // 원점은 카메라(translated 원점)다: Beer 카메라 데이터 T가 카메라에서 잰 거리다(UE
    // ShadowToTranslatedWorld.GetOrigin()은 투영 역행렬의 이동 행이라 카메라 옆 약 1 cm 점 —
    // 47.5e절 결정).
    camera.face.translatedWorldToShadow = matrix;
    camera.face.shadowToTranslatedWorld = inverse.Value();
    camera.face.translatedOrigin = Vec3d();
    camera.face.plane = Vector4<double>(0.0, 0.0, 0.0, 0.0);
    camera.face.splitDepths = Vector4<double>(0.0, 0.0, 0.0, 0.0);
    return Result<HeterogeneousVolumeCameraMapSetup>::Success(Move(camera));
}

float HeterogeneousVolumeCameraLodFactor(const HeterogeneousVolumeSettings& settings,
                                         const HeterogeneousVolumeCameraMapSetup& camera,
                                         const RenderView& view,
                                         const RenderHeterogeneousVolumeDesc& volume,
                                         const HeterogeneousVolumeBounds& worldBounds) noexcept {
    if (!settings.continuousLod) {
        return 1.0f;
    }

    const int32 minimumResolution =
        math::Max(math::Min(volume.voxelResolution.x,
                            math::Min(volume.voxelResolution.y, volume.voxelResolution.z)),
                  1);
    const float maxLod = static_cast<float>(
        PlatformMath::Floor(PlatformMath::Log2(static_cast<double>(minimumResolution))));
    // UE CalcLOD(LODInfo) 원근 갈래다: FOV 칸의 반화각 atan(1 ÷ P₀₀)을 다시 반으로 나누고, 이미
    // 축소한 폭을 다시 축소 배율로 나눈다(UE 식 그대로).
    const double p00 = view.viewToClip.At(0, 0);
    const double tanHalfFov = math::Tan(PlatformMath::Atan(1.0 / p00) * 0.5);
    const double halfViewWidth = static_cast<double>(camera.width) * 0.5 /
                                 static_cast<double>(math::Max(camera.downsampleFactor, 1));
    const double pixelWidth = tanHalfFov / halfViewWidth;
    const double distance =
        math::Max((worldBounds.origin - view.cameraLocation).Length() - worldBounds.sphereRadius,
                  static_cast<double>(settings.shadowNearClippingDistance));
    const double maxExtent =
        math::Max(worldBounds.extent.x, math::Max(worldBounds.extent.y, worldBounds.extent.z));
    const double coverage = 2.0 * maxExtent / (distance * pixelWidth);
    const float viewLod = math::Max(
        static_cast<float>(PlatformMath::Log2(static_cast<double>(minimumResolution) / coverage)),
        0.0f);
    const float lod = math::Min(viewLod, maxLod);
    const float bias = math::Min(volume.mipBias + settings.continuousLodBias, maxLod - lod);
    return HeterogeneousVolumeLodFactor(lod, bias);
}

void PackHeterogeneousVolumeCameraRecord(const HeterogeneousVolumeCameraMapSetup& camera,
                                         uint32 lightResolution, uint32 lightFaceSlots,
                                         uint32 lightSampleCount,
                                         shader::ShaderFloat4* out) noexcept {
    HeterogeneousVolumeShadowMapSetup setup;
    setup.faceCount = 1;
    setup.resolution = camera.width;
    setup.faces[0] = camera.face;
    HeterogeneousVolumeShadowRecordPlace place;
    place.avsm = true;
    place.maxSampleCount = camera.maxSampleCount;
    PackHeterogeneousVolumeShadowRecord(setup, place, out);
    out[0] = shader::ShaderFloat4{
        static_cast<float>(camera.width), 1.0f,
        static_cast<float>(HeterogeneousVolumeShadowFlagAvsm | HeterogeneousVolumeShadowFlagCamera),
        static_cast<float>(camera.height)};
    out[1] = shader::ShaderFloat4{
        static_cast<float>(camera.maxSampleCount), static_cast<float>(lightResolution),
        static_cast<float>(lightFaceSlots), static_cast<float>(lightSampleCount)};
}

Result<void>
BuildHeterogeneousVolumeCameraMap(const HeterogeneousVolumeSettings& settings,
                                  const RenderView& view, const HeterogeneousVolumeView& volumes,
                                  bool wanted, HeterogeneousVolumeShadowView& out,
                                  const HeterogeneousVolumeVoxelGrid* voxelGrid) noexcept {
    // 앞 호출이 붙인 카메라 시전 볼륨(늘 casters 끝)을 뗀다.
    if (out.cameraCasterCount > 0) {
        if (auto trimmed = out.casters.TryResize(out.cameraCasterOffset); !trimmed) {
            return trimmed;
        }
    }

    out.cameraWanted = false;
    out.camera = HeterogeneousVolumeCameraMapSetup{};
    out.cameraRecordOffset = -1;
    out.cameraCasterOffset = static_cast<uint32>(out.casters.Size());
    out.cameraCasterCount = 0;
    out.cameraSetupFailures = 0;
    out.cameraTooLarge = 0;
    out.cameraGrid = false;
    if (!wanted || !settings.translucencyComposite) {
        return Result<void>::Success();
    }

    auto camera = SetupHeterogeneousVolumeCameraMap(settings, view);
    if (!camera) {
        out.cameraSetupFailures = 1;
        return Result<void>::Success();
    }

    out.camera = camera.Value();
    out.cameraWanted = true;
    if (!out.camera.avsm) {
        return Result<void>::Success();
    }

    // 격자 카메라 맵(47.5f절 HV7b1)은 시전 볼륨 없이 격자(= castShadow 볼륨)를 행진한다.
    if (voxelGrid != nullptr) {
        out.cameraGrid = !voxelGrid->IsEmpty();
        return Result<void>::Success();
    }

    // AVSM 카메라 맵(47.5e절 HV6c2)의 시전 볼륨은 view 목록 전체다(UE
    // CollectHeterogeneousVolumeMeshBatchesForView(bCollectForShadowCasting false)).
    for (const HeterogeneousVolumeViewItem& item : volumes.volumes) {
        HeterogeneousVolumeShadowCaster caster;
        caster.row = item.row;
        caster.material = item.material;
        caster.desc = item.desc;
        caster.worldBounds = item.worldBounds;
        caster.lodFactor = HeterogeneousVolumeCameraLodFactor(settings, out.camera, view, item.desc,
                                                              item.worldBounds);
        if (auto added = out.casters.TryPushBack(caster); !added) {
            return added;
        }

        ++out.cameraCasterCount;
    }

    return Result<void>::Success();
}

shader::ShaderFloat4
HeterogeneousVolumeOnTranslucentConstants(const HeterogeneousVolumeSettings& settings,
                                          const RenderView& view,
                                          const HeterogeneousVolumeShadowView& maps) noexcept {
    if (maps.cameraRecordOffset < 0) {
        return shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    }

    const int32 factor = HeterogeneousVolumeDownsampleFactor(settings);
    const IntVec2 target = HeterogeneousVolumeDownsampledSize(
        IntVec2(view.renderSize.x + view.viewRectMin.x, view.renderSize.y + view.viewRectMin.y),
        factor);
    const double width = static_cast<double>(factor) * math::Max(target.x, 1);
    const double height = static_cast<double>(factor) * math::Max(target.y, 1);
    return shader::ShaderFloat4{
        static_cast<float>(maps.cameraRecordOffset), static_cast<float>(1.0 / width),
        static_cast<float>(1.0 / height),
        settings.refractionUseAvsm ? settings.refractionTransmittanceThreshold : 0.0f};
}

uint64
HeterogeneousVolumeAvsmLightRegionElements(const HeterogeneousVolumeShadowView& maps) noexcept {
    if (!maps.avsm) {
        return 0;
    }

    const uint64 resolution = static_cast<uint64>(math::Max(maps.resolution, 0));
    return resolution * resolution * maps.faceSlotCount *
           (4u + HeterogeneousVolumeAvsmSampleStride(maps.maxSampleCount));
}

uint64 HeterogeneousVolumeAvsmViewElements(const HeterogeneousVolumeShadowView& maps) noexcept {
    uint64 elements = HeterogeneousVolumeAvsmLightRegionElements(maps);
    if (maps.cameraRecordOffset >= 0) {
        elements += static_cast<uint64>(maps.camera.width) *
                    static_cast<uint64>(maps.camera.height) *
                    (4u + HeterogeneousVolumeAvsmSampleStride(maps.camera.maxSampleCount));
    }

    return elements;
}

uint32 HeterogeneousVolumeAvsmSampleCount(const HeterogeneousVolumeSettings& settings) noexcept {
    return static_cast<uint32>(math::Clamp(
        settings.shadowMaxSampleCount, static_cast<int32>(HeterogeneousVolumeAvsmMinSampleCount),
        static_cast<int32>(HeterogeneousVolumeAvsmMaxSampleCount)));
}

uint32 HeterogeneousVolumeShadowRecordFloat4Count(
    const HeterogeneousVolumeShadowMapSetup& setup) noexcept {
    return HeterogeneousVolumeShadowHeaderFloat4Count +
           setup.faceCount * HeterogeneousVolumeShadowFaceFloat4Count;
}

void PackHeterogeneousVolumeShadowRecord(const HeterogeneousVolumeShadowMapSetup& setup,
                                         const HeterogeneousVolumeShadowRecordPlace& place,
                                         shader::ShaderFloat4* out) noexcept {
    const uint32 flags = (setup.directional ? HeterogeneousVolumeShadowFlagDirectional : 0u) |
                         (place.avsm ? HeterogeneousVolumeShadowFlagAvsm : 0u);
    out[0] = shader::ShaderFloat4{static_cast<float>(setup.resolution),
                                  static_cast<float>(setup.faceCount), static_cast<float>(flags),
                                  place.avsm ? 0.0f : static_cast<float>(place.layer)};
    out[1] = place.avsm ? shader::ShaderFloat4{static_cast<float>(place.maxSampleCount),
                                               static_cast<float>(place.faceSlot), 0.0f, 0.0f}
                        : shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    const auto row = [](const Mat4d& matrix, int index) noexcept {
        return shader::ShaderFloat4{
            static_cast<float>(matrix.At(index, 0)), static_cast<float>(matrix.At(index, 1)),
            static_cast<float>(matrix.At(index, 2)), static_cast<float>(matrix.At(index, 3))};
    };
    for (uint32 index = 0; index < setup.faceCount; ++index) {
        const HeterogeneousVolumeShadowFace& face = setup.faces[index];
        shader::ShaderFloat4* f = out + HeterogeneousVolumeShadowHeaderFloat4Count +
                                  index * HeterogeneousVolumeShadowFaceFloat4Count;
        for (int r = 0; r < 4; ++r) {
            f[r] = row(face.translatedWorldToShadow, r);
            f[4 + r] = row(face.shadowToTranslatedWorld, r);
        }

        f[8] = shader::ShaderFloat4{static_cast<float>(face.translatedOrigin.x),
                                    static_cast<float>(face.translatedOrigin.y),
                                    static_cast<float>(face.translatedOrigin.z), 0.0f};
        f[9] = shader::ShaderFloat4{
            static_cast<float>(face.plane.x), static_cast<float>(face.plane.y),
            static_cast<float>(face.plane.z), static_cast<float>(face.plane.w)};
        f[10] = shader::ShaderFloat4{
            static_cast<float>(face.splitDepths.x), static_cast<float>(face.splitDepths.y),
            static_cast<float>(face.splitDepths.z), static_cast<float>(face.splitDepths.w)};
    }
}

Result<void> BuildHeterogeneousVolumeShadowView(
    const RenderHeterogeneousVolumeTable& table, const RenderLightTable& lightTable,
    const ViewLights& lights, const ViewLightGrid& grid, Span<const ShadowViewSetup> shadowViews,
    uint32 viewIndex, const HeterogeneousVolumeSettings& settings, const RenderView& view,
    bool wanted, HeterogeneousVolumeShadowView& out,
    const HeterogeneousVolumeVoxelGrid* voxelGrid) noexcept {
    out.maps.Clear();
    out.casters.Clear();
    out.cameraCasterOffset = 0;
    out.cameraCasterCount = 0;
    out.resolution = HeterogeneousVolumeShadowResolution(settings);
    out.maxFaces = 0;
    out.precision32 = settings.shadowPrecision == 1;
    out.setupFailures = 0;
    // 종류 0이 AVSM(47.5e절 HV6b), 나머지는 Beer다(UE clamp 0–1). 격자 맵은 늘 AVSM이다(47.5f절
    // HV7b1 — UE 격자 경로는 AVSM만 만든다).
    out.voxelGrid = voxelGrid != nullptr;
    out.avsm = out.voxelGrid || settings.shadowType <= 0;
    out.maxSampleCount = HeterogeneousVolumeAvsmSampleCount(settings);
    out.faceSlotCount = 0;
    out.avsmTooLarge = 0;
    if (!wanted || !settings.shadows) {
        return Result<void>::Success();
    }

    const uint32 lightCount = grid.directionalCount + grid.localCount;
    for (uint32 slot = 0; slot < lightCount; ++slot) {
        const uint32 row = slot < grid.directionalCount
                               ? lights.directional[slot]
                               : lights.local[slot - grid.directionalCount];
        const RenderLightDesc& light = lightTable.Desc(row);
        const usize shadowSlot = static_cast<usize>(slot) * ForwardLightFloat4Count + 6;
        // 음수는 가상 그림자를 읽는 광원이다(LightGrid.h ForwardLightShadowRow).
        const bool dynamicShadow = shadowSlot < grid.forwardLightData.Size() &&
                                   grid.forwardLightData[shadowSlot].y != 0.0f;
        if (!HeterogeneousVolumeShadowsForLightType(settings, light.kind) ||
            !light.castVolumetricShadow || !dynamicShadow) {
            continue;
        }

        // 이 view의 그 광원 그림자 view다. 정적 물체의 타일은 같은 투영이라 뺀다. cascade는 먼
        // 단부터(UE ShadowsToProject — ShadowSplitIndex 내림차순, 47.5e절 개정 516), 나머지는 view
        // 번호 순서로 놓는다.
        const ShadowViewSetup* lightViews[HeterogeneousVolumeShadowMaxFaces] = {};
        usize lightViewCount = 0;
        for (const ShadowViewSetup& setup : shadowViews) {
            const bool mine =
                setup.lightRow == row && setup.kind != ShadowViewKind::VoxelSun &&
                setup.kind != ShadowViewKind::Object && setup.casters != ShadowCasterSet::Baked &&
                (setup.kind != ShadowViewKind::Cascade || setup.viewIndex == viewIndex);
            if (!mine || lightViewCount == HeterogeneousVolumeShadowMaxFaces) {
                continue;
            }

            const auto before = [&setup](const ShadowViewSetup& placed) noexcept {
                return setup.kind == ShadowViewKind::Cascade &&
                               placed.kind == ShadowViewKind::Cascade
                           ? placed.cascade.splitNear < setup.cascade.splitNear
                           : placed.index > setup.index;
            };
            usize position = lightViewCount++;
            while (position > 0 && before(*lightViews[position - 1])) {
                lightViews[position] = lightViews[position - 1];
                --position;
            }

            lightViews[position] = &setup;
        }

        if (out.voxelGrid) {
            if (voxelGrid->IsEmpty()) {
                continue;
            }

            // 격자 box(UE FBoxSphereBounds(FBox) — 구 반경 |반 크기|)다.
            HeterogeneousVolumeBounds gridBounds;
            gridBounds.origin = (voxelGrid->boundsMin + voxelGrid->boundsMax) * 0.5;
            gridBounds.extent = (voxelGrid->boundsMax - voxelGrid->boundsMin) * 0.5;
            gridBounds.sphereRadius = gridBounds.extent.Length();
            HeterogeneousVolumeShadowSetupInput input;
            input.view = &view;
            input.light = &light;
            input.lightViews = Span<const ShadowViewSetup* const>(lightViews, lightViewCount);
            input.globalBounds = gridBounds;
            input.voxelGrid = true;
            auto setup = SetupHeterogeneousVolumeShadowMap(settings, input);
            if (!setup) {
                ++out.setupFailures;
                continue;
            }

            HeterogeneousVolumeShadowMap map;
            map.lightIndex = slot;
            map.lightRow = row;
            map.setup = setup.Value();
            if (auto added = out.maps.TryPushBack(map); !added) {
                return added;
            }

            continue;
        }

        const usize casterOffset = out.casters.Size();
        HeterogeneousVolumeBounds global;
        HeterogeneousVolumeBounds cascadeBounds[HeterogeneousVolumeShadowMaxFaces];
        bool cascadeFound[HeterogeneousVolumeShadowMaxFaces] = {};
        for (uint32 volumeRow = 0; volumeRow < table.RowCount(); ++volumeRow) {
            if (!table.IsRowAlive(volumeRow)) {
                continue;
            }

            const RenderHeterogeneousVolumeDesc& desc = table.Desc(volumeRow);
            if (!desc.visible || desc.material.IsNull() || !desc.castShadow) {
                continue;
            }

            const HeterogeneousVolumeBounds local{
                Vec3d(desc.localBoundsOrigin.x, desc.localBoundsOrigin.y, desc.localBoundsOrigin.z),
                Vec3d(desc.localBoundsExtent.x, desc.localBoundsExtent.y,
                      desc.localBoundsExtent.z)};
            const HeterogeneousVolumeBounds world =
                HeterogeneousVolumeWorldBounds(local, desc.instanceToLocal, desc.localToWorld);
            bool overlaps = false;
            for (usize index = 0; index < lightViewCount; ++index) {
                if (ShadowCasterOverlaps(*lightViews[index], world.origin, world.sphereRadius)) {
                    overlaps = true;
                    cascadeBounds[index] =
                        cascadeFound[index]
                            ? UnionHeterogeneousVolumeBounds(cascadeBounds[index], world)
                            : world;
                    cascadeFound[index] = true;
                }
            }

            if (!overlaps) {
                continue;
            }

            global = out.casters.Size() == casterOffset
                         ? world
                         : UnionHeterogeneousVolumeBounds(global, world);
            HeterogeneousVolumeShadowCaster caster;
            caster.row = volumeRow;
            caster.material = desc.material;
            caster.desc = desc;
            caster.worldBounds = world;
            if (auto added = out.casters.TryPushBack(caster); !added) {
                return added;
            }
        }

        const usize casterCount = out.casters.Size() - casterOffset;
        if (casterCount == 0) {
            continue;
        }

        for (usize index = 0; index < lightViewCount; ++index) {
            if (!cascadeFound[index]) {
                cascadeBounds[index] = global;
            }
        }

        HeterogeneousVolumeShadowSetupInput input;
        input.view = &view;
        input.light = &light;
        input.lightViews = Span<const ShadowViewSetup* const>(lightViews, lightViewCount);
        input.globalBounds = global;
        input.cascadeBounds = Span<const HeterogeneousVolumeBounds>(cascadeBounds, lightViewCount);
        auto setup = SetupHeterogeneousVolumeShadowMap(settings, input);
        if (!setup) {
            ++out.setupFailures;
            if (auto trimmed = out.casters.TryResize(casterOffset); !trimmed) {
                return trimmed;
            }

            continue;
        }

        const ShadowViewSetup* spotView =
            light.kind == RenderLightKind::Spot && lightViewCount > 0 ? lightViews[0] : nullptr;
        for (usize index = casterOffset; index < out.casters.Size(); ++index) {
            HeterogeneousVolumeShadowCaster& caster = out.casters[index];
            caster.lodFactor = HeterogeneousVolumeShadowLodFactor(
                settings, setup.Value(), light, spotView, caster.desc, caster.worldBounds, global);
        }

        HeterogeneousVolumeShadowMap map;
        map.lightIndex = slot;
        map.lightRow = row;
        map.setup = setup.Value();
        map.casterOffset = static_cast<uint32>(casterOffset);
        map.casterCount = static_cast<uint32>(casterCount);
        if (auto added = out.maps.TryPushBack(map); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendHeterogeneousVolumeShadowRecords(HeterogeneousVolumeShadowView& maps,
                                                    usize maxEntries,
                                                    Array<shader::ShaderFloat4>& forwardLightData,
                                                    uint32& dropped) noexcept {
    uint32 layer = 0;
    maps.maxFaces = 0;
    maps.faceSlotCount = 0;
    maps.avsmTooLarge = 0;
    const uint64 stride = HeterogeneousVolumeAvsmSampleStride(maps.maxSampleCount);
    for (HeterogeneousVolumeShadowMap& map : maps.maps) {
        map.recorded = false;
        // AVSM 맵의 표본 자리가 PixelOffset 26 bit를 넘거나 view 버퍼(indirection·표본)·시전 볼륨
        // list가 장치 typed buffer 상한(maxEntries)을 넘으면 만들지 않는다(47.5e절 HV6b).
        const uint64 resolution = static_cast<uint64>(map.setup.resolution);
        const uint64 pixels = resolution * resolution;
        const uint64 faces = map.setup.faceCount;
        if (maps.avsm && (faces * pixels * stride > HeterogeneousVolumeAvsmMaxMapSamples ||
                          (maps.faceSlotCount + faces) * pixels * (4u + stride) > maxEntries ||
                          2u * pixels * faces * maps.maxSampleCount > maxEntries)) {
            ++maps.avsmTooLarge;
            continue;
        }

        const usize count = HeterogeneousVolumeShadowRecordFloat4Count(map.setup);
        const usize at = forwardLightData.Size();
        if (at + count > maxEntries) {
            ++dropped;
            continue;
        }

        if (auto resized = forwardLightData.TryResize(at + count); !resized) {
            return resized;
        }

        HeterogeneousVolumeShadowRecordPlace place;
        place.avsm = maps.avsm;
        place.maxSampleCount = maps.maxSampleCount;
        if (maps.avsm) {
            map.layer = 0;
            map.faceSlot = maps.faceSlotCount;
            maps.faceSlotCount += map.setup.faceCount;
        } else {
            map.layer = layer++;
            map.faceSlot = 0;
        }

        place.layer = map.layer;
        place.faceSlot = map.faceSlot;
        map.recordOffset = static_cast<uint32>(at);
        map.recorded = true;
        PackHeterogeneousVolumeShadowRecord(map.setup, place, &forwardLightData[at]);
        forwardLightData[static_cast<usize>(map.lightIndex) * ForwardLightFloat4Count + 10].y =
            static_cast<float>(at);
        maps.maxFaces = math::Max(maps.maxFaces, map.setup.faceCount);
    }

    // AVSM 기록의 둘째 머리 z = view AVSM 면 칸 수 Σn(표본 구역 시작 4·r²·Σn — 다 붙인 뒤
    // 안다)이다.
    if (maps.avsm) {
        for (const HeterogeneousVolumeShadowMap& map : maps.maps) {
            if (map.recorded) {
                forwardLightData[static_cast<usize>(map.recordOffset) + 1].z =
                    static_cast<float>(maps.faceSlotCount);
            }
        }
    }

    // 반투명 합성 카메라 기록(47.5e절 HV6c1 — 광원 기록 뒤)이다.
    maps.cameraRecordOffset = -1;
    maps.cameraTooLarge = 0;
    if (maps.cameraWanted) {
        const uint64 pixels =
            static_cast<uint64>(maps.camera.width) * static_cast<uint64>(maps.camera.height);
        const uint64 cameraStride = HeterogeneousVolumeAvsmSampleStride(maps.camera.maxSampleCount);
        // AVSM 카메라 맵은 시전 볼륨마다 list 2·w·h·M_cam을 만든다(47.5e절 HV6c2).
        const uint64 listElements =
            maps.camera.avsm ? 2u * pixels * maps.camera.maxSampleCount : 0u;
        const usize at = forwardLightData.Size();
        if (pixels * cameraStride > HeterogeneousVolumeAvsmMaxMapSamples ||
            HeterogeneousVolumeAvsmLightRegionElements(maps) + pixels * (4u + cameraStride) >
                maxEntries ||
            listElements > maxEntries ||
            at + HeterogeneousVolumeCameraRecordFloat4Count > maxEntries) {
            maps.cameraTooLarge = 1;
        } else {
            if (auto resized =
                    forwardLightData.TryResize(at + HeterogeneousVolumeCameraRecordFloat4Count);
                !resized) {
                return resized;
            }

            PackHeterogeneousVolumeCameraRecord(
                maps.camera, maps.avsm ? static_cast<uint32>(maps.resolution) : 0u,
                maps.avsm ? maps.faceSlotCount : 0u, maps.avsm ? maps.maxSampleCount : 0u,
                &forwardLightData[at]);
            maps.cameraRecordOffset = static_cast<int32>(at);
        }
    }

    return Result<void>::Success();
}

bool HeterogeneousVolumeBeerValid(const HeterogeneousVolumeBeerTexel& texel) noexcept {
    return texel.t1 > texel.t0;
}

HeterogeneousVolumeBeerTexel
HeterogeneousVolumeBeerCombine(const HeterogeneousVolumeBeerTexel& stored,
                               const HeterogeneousVolumeBeerTexel& incoming) noexcept {
    if (!HeterogeneousVolumeBeerValid(stored)) {
        return incoming;
    }

    if (!HeterogeneousVolumeBeerValid(incoming)) {
        return stored;
    }

    return HeterogeneousVolumeBeerTexel{
        math::Min(stored.t0, incoming.t0), math::Max(stored.t1, incoming.t1),
        math::Max(stored.tau0, incoming.tau0), math::Min(stored.tau1, incoming.tau1)};
}

float HeterogeneousVolumeBeerInterpolate(const HeterogeneousVolumeBeerTexel& texel,
                                         float shadowZ) noexcept {
    if (!(shadowZ > texel.t0)) {
        return 1.0f;
    }

    if (texel.tau0 <= 0.0f) {
        return 0.0f;
    }

    const float deltaX = math::Max(texel.t1 - texel.t0, 0.0f);
    const float x = math::Clamp(shadowZ - texel.t0, 0.0f, deltaX);
    if (deltaX <= 0.0f) {
        return math::Clamp(texel.tau0, 0.0f, 1.0f);
    }

    if (texel.tau1 <= 0.0f) {
        return x > 0.0f ? 0.0f : math::Clamp(texel.tau0, 0.0f, 1.0f);
    }

    const float sigma =
        -PlatformMath::Log(texel.tau1 * SafeReciprocal(texel.tau0)) * SafeReciprocal(deltaX);
    return math::Clamp(texel.tau0 * PlatformMath::Exp(-x * sigma), 0.0f, 1.0f);
}

namespace {

// 하드웨어 bilinear로 uv = corner ÷ 크기(텍셀 모서리)를 읽은 값이다: 둘레 네 텍셀의 평균(clamp
// 주소)이고, x는 n·r − 0.5 이하로 자른 좌표다(47.5e절).
HeterogeneousVolumeBeerTexel FetchCorner(Span<const HeterogeneousVolumeBeerTexel> texels,
                                         int32 width, int32 height, double cornerX,
                                         double cornerY) noexcept {
    const double u = cornerX - 0.5;
    const double v = cornerY - 0.5;
    const double fu = u - PlatformMath::Floor(u);
    const double fv = v - PlatformMath::Floor(v);
    const int32 x0 = static_cast<int32>(PlatformMath::Floor(u));
    const int32 y0 = static_cast<int32>(PlatformMath::Floor(v));
    const auto at = [&](int32 x, int32 y) noexcept {
        x = math::Clamp(x, 0, width - 1);
        y = math::Clamp(y, 0, height - 1);
        return texels[static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x)];
    };
    const HeterogeneousVolumeBeerTexel a = at(x0, y0);
    const HeterogeneousVolumeBeerTexel b = at(x0 + 1, y0);
    const HeterogeneousVolumeBeerTexel c = at(x0, y0 + 1);
    const HeterogeneousVolumeBeerTexel d = at(x0 + 1, y0 + 1);
    const auto mix = [&](float va, float vb, float vc, float vd) noexcept {
        const double top = va + (vb - va) * fu;
        const double bottom = vc + (vd - vc) * fu;
        return static_cast<float>(top + (bottom - top) * fv);
    };
    return HeterogeneousVolumeBeerTexel{mix(a.t0, b.t0, c.t0, d.t0), mix(a.t1, b.t1, c.t1, d.t1),
                                        mix(a.tau0, b.tau0, c.tau0, d.tau0),
                                        mix(a.tau1, b.tau1, c.tau1, d.tau1)};
}

float SampleFaceReference(const HeterogeneousVolumeShadowMapSetup& setup,
                          Span<const HeterogeneousVolumeBeerTexel> texels, int32 width,
                          uint32 faceIndex, const Vec3d& translated) noexcept {
    const HeterogeneousVolumeShadowFace& face = setup.faces[faceIndex];
    const Vec4d q = face.translatedWorldToShadow.TransformVector4(Vec4d::Point(translated));
    if (!(q.w > 0.0)) {
        return 1.0f;
    }

    const double n = static_cast<double>(setup.faceCount);
    const double sx = (static_cast<double>(faceIndex) + q.x / q.w) / n;
    const double sy = q.y / q.w;
    const double sz = q.z / q.w;
    if (!(sx > faceIndex / n && sy > 0.0 && sz > -1.0 && sx < (faceIndex + 1) / n && sy < 1.0 &&
          sz < 1.0)) {
        return 1.0f;
    }

    double shadowZ = (translated - face.translatedOrigin).Length();
    if (setup.directional) {
        shadowZ = Dot(Vec3d(face.plane.x, face.plane.y, face.plane.z), translated) + face.plane.w;
    }

    const double atlasX = n * static_cast<double>(setup.resolution);
    const double atlasY = static_cast<double>(setup.resolution);
    const double cx = sx * atlasX;
    const double cy = sy * atlasY;
    const double baseX = PlatformMath::Floor(cx);
    const double baseY = PlatformMath::Floor(cy);
    float values[4];
    for (uint32 corner = 0; corner < 4; ++corner) {
        const double x = math::Min(math::Clamp(baseX + (corner & 1u), 0.0, atlasX), atlasX - 0.5);
        const double y = math::Clamp(baseY + (corner >> 1), 0.0, atlasY);
        values[corner] = HeterogeneousVolumeBeerInterpolate(
            FetchCorner(texels, width, setup.resolution, x, y), static_cast<float>(shadowZ));
    }

    const double wx = cx - baseX;
    const double wy = cy - baseY;
    const double top = values[0] + (values[1] - values[0]) * wx;
    const double bottom = values[2] + (values[3] - values[2]) * wx;
    return static_cast<float>(top + (bottom - top) * wy);
}

} // namespace

HeterogeneousVolumeShadowFaceChoice
ChooseHeterogeneousVolumeShadowFaces(const HeterogeneousVolumeShadowMapSetup& setup,
                                     const Vec3d& translated) noexcept {
    HeterogeneousVolumeShadowFaceChoice choice;
    if (setup.faceCount == 0) {
        return choice;
    }

    const uint32 last = setup.faceCount - 1;
    uint32* faces = choice.faces;
    faces[0] = faces[1] = last;
    if (setup.directional) {
        const double depth = translated.Length();
        for (; faces[1] > 0; --faces[1]) {
            if (depth <= setup.faces[faces[1]].splitDepths.y) {
                break;
            }
        }

        faces[0] = faces[1] > 0 ? faces[1] - 1 : 0;
        const Vector4<double>& split = setup.faces[faces[1]].splitDepths;
        if (depth - split.x < split.z) {
            choice.alpha = math::Clamp((depth - split.x) / split.z, 0.0, 1.0);
            faces[0] = math::Min(faces[1] + 1, last);
        }

        if (split.y - depth < split.w) {
            choice.alpha = math::Clamp((split.y - depth) / split.w, 0.0, 1.0);
            faces[0] = faces[1] > 0 ? faces[1] - 1 : 0;
        }
    } else if (setup.faceCount > 1) {
        const Vec3d d = translated - setup.faces[0].translatedOrigin;
        const Vec3d a(math::Abs(d.x), math::Abs(d.y), math::Abs(d.z));
        uint32 axis = a.y > a.x ? 1u : 0u;
        const double component[3] = {a.x, a.y, a.z};
        axis = a.z > component[axis] ? 2u : axis;
        const double components[3] = {d.x, d.y, d.z};
        faces[0] = faces[1] = axis * 2u + (components[axis] > 0.0 ? 1u : 0u);
    }

    return choice;
}

float SampleHeterogeneousVolumeShadowReference(const HeterogeneousVolumeShadowMapSetup& setup,
                                               Span<const HeterogeneousVolumeBeerTexel> texels,
                                               int32 width, const Vec3d& translated) noexcept {
    if (setup.faceCount == 0 || setup.resolution <= 0) {
        return 1.0f;
    }

    const HeterogeneousVolumeShadowFaceChoice choice =
        ChooseHeterogeneousVolumeShadowFaces(setup, translated);
    const float t0 = SampleFaceReference(setup, texels, width, choice.faces[0], translated);
    const float t1 = SampleFaceReference(setup, texels, width, choice.faces[1], translated);
    return static_cast<float>((1.0 - choice.alpha) * t0 + choice.alpha * t1);
}

} // namespace rocks::render
