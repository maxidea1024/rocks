#include "ClothPaintEye.h"

#include <RenderData/ViewDesc.h>

namespace rocks::editor {

namespace {

constexpr double ClothPaintPullRatio = 1.0 / 2000.0;
// 가까운 평면에서 이만큼 물러난 깊이에 놓는다. 앞 그룹의 가림 여유(장치 깊이 0.00005 — 렌더러
// 39.5f절)보다 크다.
constexpr double ClothPaintFrontRatio = 1.01;
constexpr double ClothPaintOrthoFrontRatio = 0.001;

} // namespace

ClothPaintEye::ClothPaintEye(const render::ViewDesc& view) noexcept
    : position_(view.cameraLocation), forward_(view.cameraRotation.Vector()),
      perspective_(view.projection == render::ViewProjection::Perspective) {
    if (perspective_) {
        frontDepth_ = view.nearPlane * ClothPaintFrontRatio;
        return;
    }

    frontDepth_ = view.orthoNearPlane +
                  (view.orthoFarPlane - view.orthoNearPlane) * ClothPaintOrthoFrontRatio;
    pull_ = view.orthoWidth * ClothPaintPullRatio;
}

Vec3d ClothPaintEye::ToEye(const Vec3d& point) const noexcept {
    return perspective_ ? position_ - point : -forward_;
}

Vec3d ClothPaintEye::Pull(const Vec3d& point) const noexcept {
    return perspective_ ? point + (position_ - point) * ClothPaintPullRatio
                        : point - forward_ * pull_;
}

Vec3d ClothPaintEye::InFront(const Vec3d& point) const noexcept {
    const Vec3d offset = point - position_;
    const double depth = Dot(offset, forward_);
    if (depth <= frontDepth_) {
        return point;
    }

    return perspective_ ? position_ + offset * (frontDepth_ / depth)
                        : point - forward_ * (depth - frontDepth_);
}

} // namespace rocks::editor
