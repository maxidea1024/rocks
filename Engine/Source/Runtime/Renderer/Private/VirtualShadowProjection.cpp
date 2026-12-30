#include <Renderer/VirtualShadowProjection.h>

#include <Core/Math/MathUtility.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/ShadowSetup.h>
#include <Shared/VirtualShadowLayout.h>

namespace rocks::render {

using namespace virtual_shadow_layout;

namespace {

void FillProjectionAxes(const ShadowBasis& basis, VirtualShadowProjection& out) noexcept {
    out.axisX = basis.x;
    out.axisY = basis.y;
    out.axisZ = basis.z;
}

} // namespace

Vec4d VirtualShadowClipOf(const VirtualShadowProjection& projection,
                          const Vec3d& worldPoint) noexcept {
    const Vec3d local = worldPoint - projection.origin;
    const double x = Dot(local, projection.axisX) * projection.scale;
    const double y = Dot(local, projection.axisY) * projection.scale;
    const double z = Dot(local, projection.axisZ);
    if (projection.orthographic) {
        return Vec4d(x, y, 0.5 - z / (2.0 * projection.depthRange), 1.0);
    }

    return Vec4d(x, y, projection.nearZ, z);
}

Mat4d VirtualShadowOriginToClip(const VirtualShadowProjection& projection) noexcept {
    const Vec3d x = projection.axisX * projection.scale;
    const Vec3d y = projection.axisY * projection.scale;
    if (projection.orthographic) {
        const Vec3d z = projection.axisZ * (-0.5 / projection.depthRange);
        return Mat4d::FromColumns(Vec4d(x.x, x.y, x.z, 0.0), Vec4d(y.x, y.y, y.z, 0.0),
                                  Vec4d(z.x, z.y, z.z, 0.5), Vec4d(0.0, 0.0, 0.0, 1.0));
    }

    const Vec3d& w = projection.axisZ;
    return Mat4d::FromColumns(Vec4d(x.x, x.y, x.z, 0.0), Vec4d(y.x, y.y, y.z, 0.0),
                              Vec4d(0.0, 0.0, 0.0, projection.nearZ), Vec4d(w.x, w.y, w.z, 0.0));
}

Vec2d VirtualShadowTexelOf(const Vec4d& clip) noexcept {
    const double half = 0.5 * VirtualShadowMapTexels;
    return Vec2d((1.0 + clip.x / clip.w) * half, (1.0 - clip.y / clip.w) * half);
}

double VirtualShadowTexelSize(const VirtualShadowProjection& projection, double depth) noexcept {
    const double width = 2.0 / projection.scale;
    return (projection.orthographic ? width : width * depth) / VirtualShadowMapTexels;
}

uint32 VirtualShadowLocalMapCount(const RenderLightDesc& light) noexcept {
    switch (light.kind) {
    case RenderLightKind::Directional:
        return 0;
    case RenderLightKind::Spot:
        return 1;
    case RenderLightKind::Point:
    case RenderLightKind::Rect:
        return ShadowPointFaceCount;
    }

    return 0;
}

VirtualShadowProjection MakeVirtualShadowLocalProjection(const RenderLightDesc& light,
                                                         uint32 map) noexcept {
    VirtualShadowProjection projection;
    projection.origin = light.position;
    if (light.kind != RenderLightKind::Spot) {
        FillProjectionAxes(PointShadowFaceBasis(map), projection);
        projection.nearZ = ShadowPointNear;
        return projection;
    }

    FillProjectionAxes(LightShadowBasis(light), projection);
    projection.scale = SpotShadowCotHalfFov(light);
    projection.nearZ = ShadowSpotMinNear;
    return projection;
}

} // namespace rocks::render
