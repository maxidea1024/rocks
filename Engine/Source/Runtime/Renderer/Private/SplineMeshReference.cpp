#include <Renderer/SplineMeshReference.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/SplineMeshLayout.h>
#include <math.h>

namespace rocks::render {

namespace {

using platform::PlatformMath;

// 셰이더의 SplineMeshMinSquaredLength와 PolyteBoxSlices다.
constexpr double MinSquaredLength = 1.0e-8;
constexpr uint32 BoxSlices = 8;

Vec3d VectorOf(const shader::ShaderFloat4& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

Vec3d SafeNormal(const Vec3d& value) noexcept {
    const double squared = Dot(value, value);
    return squared < MinSquaredLength ? Vec3d(0.0, 0.0, 0.0)
                                      : value * (1.0 / PlatformMath::Sqrt(squared));
}

Vec3d Absolute(const Vec3d& value) noexcept {
    return Vec3d(math::Abs(value.x), math::Abs(value.y), math::Abs(value.z));
}

} // namespace

SplineMeshReference::SplineMeshReference(const shader::ShaderFloat4* rows) noexcept : bends_(true) {
    const uint32 modes = static_cast<uint32>(rows[SplineMeshUpFloat4].w);
    isSmooth_ = modes >= SplineMeshSmoothMode;
    axis_ = modes % SplineMeshSmoothMode;
    up_ = VectorOf(rows[SplineMeshUpFloat4]);
    positions_[0] = VectorOf(rows[SplineMeshStartPositionFloat4]);
    positions_[1] = VectorOf(rows[SplineMeshEndPositionFloat4]);
    tangents_[0] = VectorOf(rows[SplineMeshStartTangentFloat4]);
    tangents_[1] = VectorOf(rows[SplineMeshEndTangentFloat4]);
    rolls_[0] = rows[SplineMeshStartPositionFloat4].w;
    rolls_[1] = rows[SplineMeshEndPositionFloat4].w;
    meshLow_ = rows[SplineMeshStartTangentFloat4].w;
    meshRange_ = rows[SplineMeshEndTangentFloat4].w;
    const shader::ShaderFloat4& scale = rows[SplineMeshScaleFloat4];
    scales_[0] = Vec2d(scale.x, scale.y);
    scales_[1] = Vec2d(scale.z, scale.w);
    const shader::ShaderFloat4& offset = rows[SplineMeshOffsetFloat4];
    offsets_[0] = Vec2d(offset.x, offset.y);
    offsets_[1] = Vec2d(offset.z, offset.w);
    minRatio_ = rows[SplineMeshRatioFloat4].x;
    maxRatio_ = rows[SplineMeshRatioFloat4].y;
    boundsScale_ = rows[SplineMeshRatioFloat4].z;
    maxStretch_ = rows[SplineMeshPolyteFloat4].x;
    errorScale_ = rows[SplineMeshPolyteFloat4].y;
    bulge_ = rows[SplineMeshPolyteFloat4].z;
}

double SplineMeshReference::RatioAt(double distance) const noexcept {
    return meshRange_ == 0.0 ? 0.0 : (distance - meshLow_) / meshRange_;
}

SplineMeshReference::Slice SplineMeshReference::SliceAt(double ratio) const noexcept {
    const double inside = math::Clamp(ratio, minRatio_, maxRatio_);
    const Vec3d a = (positions_[0] - positions_[1]) * 6.0 + (tangents_[0] + tangents_[1]) * 3.0;
    const Vec3d b = (positions_[1] - positions_[0]) * 6.0 - tangents_[0] * 4.0 - tangents_[1] * 2.0;
    const Vec3d tangent = (a * inside + b) * inside + tangents_[0];
    const double square = inside * inside;
    const double cube = square * inside;
    const Vec3d position = positions_[0] * (2.0 * cube - 3.0 * square + 1.0) +
                           tangents_[0] * (cube - 2.0 * square + inside) +
                           tangents_[1] * (cube - square) +
                           positions_[1] * (3.0 * square - 2.0 * cube) + tangent * (ratio - inside);

    const Vec3d forward = SafeNormal(tangent);
    const Vec3d baseRight = SafeNormal(Cross(up_, forward));
    const Vec3d baseUp = SafeNormal(Cross(forward, baseRight));
    const double unit = math::Clamp(ratio, 0.0, 1.0);
    const double blend = isSmooth_ ? unit * unit * (3.0 - 2.0 * unit) : ratio;
    const Vec2d offset = offsets_[0] + (offsets_[1] - offsets_[0]) * blend;
    const Vec2d scale = scales_[0] + (scales_[1] - scales_[0]) * blend;
    const double roll = rolls_[0] + (rolls_[1] - rolls_[0]) * blend;
    const double sine = sin(roll);
    const double cosine = cos(roll);
    const Vec3d right = baseRight * cosine - baseUp * sine;
    const Vec3d up = baseUp * cosine + baseRight * sine;

    Slice slice;
    slice.origin = position + baseRight * offset.x + baseUp * offset.y;
    // 진행 축 다음의 축이 오른쪽, 그다음이 위쪽이다.
    slice.axes[axis_] = forward;
    slice.axes[(axis_ + 1) % 3] = right;
    slice.axes[(axis_ + 2) % 3] = up;
    slice.scale = axis_ == 0   ? Vec3d(1.0, scale.x, scale.y)
                  : axis_ == 1 ? Vec3d(scale.y, 1.0, scale.x)
                               : Vec3d(scale.x, scale.y, 1.0);
    return slice;
}

Vec3d SplineMeshReference::DeformPoint(const Vec3d& point) const noexcept {
    if (!bends_) {
        return point;
    }

    const Slice slice = SliceAt(RatioAt(point[axis_]));
    const Vec3d scaled = point * slice.scale;
    Vec3d result = slice.origin;
    for (uint32 axis = 0; axis < 3; ++axis) {
        // 진행 축 값은 단면의 자리가 이미 정했다.
        if (axis != axis_) {
            result = result + slice.axes[axis] * scaled[axis];
        }
    }

    return result;
}

SplineMeshPlacement SplineMeshReference::PlaceAround(const Vec3d& center,
                                                     const Vec3d& extent) const noexcept {
    SplineMeshPlacement placement;
    placement.center = center;
    placement.origin = center;
    const double reach = extent[axis_];
    if (!bends_ || !(reach > 0.0)) {
        placement.origin = DeformPoint(center);
        return placement;
    }

    const Slice middle = SliceAt(RatioAt(center[axis_]));
    const Vec3d low = SliceAt(RatioAt(center[axis_] - reach)).origin;
    const Vec3d high = SliceAt(RatioAt(center[axis_] + reach)).origin;
    placement.origin = (low + high) * 0.5;
    placement.axes[axis_] = (high - low) / (reach * 2.0);
    for (uint32 step = 1; step < 3; ++step) {
        const uint32 axis = (axis_ + step) % 3;
        placement.axes[axis] = middle.axes[axis] * middle.scale[axis];
        placement.origin = placement.origin + placement.axes[axis] * center[axis];
    }

    return placement;
}

void SplineMeshReference::BendBox(Vec3d& center, Vec3d& extent) const noexcept {
    if (!bends_) {
        return;
    }

    const double spacing = 2.0 * extent[axis_] / (BoxSlices - 1);
    const double begin = center[axis_] - extent[axis_];
    Vec3d lowest = Vec3d::Splat(1.0e30);
    Vec3d highest = Vec3d::Splat(-1.0e30);
    for (uint32 index = 0; index < BoxSlices; ++index) {
        const Slice slice = SliceAt(RatioAt(begin + spacing * index));
        Vec3d placed = slice.origin;
        Vec3d reach(0.0, 0.0, 0.0);
        for (uint32 axis = 0; axis < 3; ++axis) {
            if (axis != axis_) {
                placed = placed + slice.axes[axis] * (center[axis] * slice.scale[axis]);
                reach = reach +
                        Absolute(slice.axes[axis]) * (extent[axis] * math::Abs(slice.scale[axis]));
            }
        }

        lowest = ComponentMin(lowest, placed - reach);
        highest = ComponentMax(highest, placed + reach);
    }

    const double ratioStep = meshRange_ == 0.0 ? 0.0 : spacing / math::Abs(meshRange_);
    const double padding =
        math::Min(bulge_ * ratioStep * ratioStep * 0.125 + maxStretch_ * spacing / 32.0,
                  maxStretch_ * spacing * 0.5);
    center = (lowest + highest) * 0.5;
    extent = ((highest - lowest) * 0.5 + Vec3d::Splat(padding)) * boundsScale_;
}

bool SplineMeshReference::IsMirrored() const noexcept {
    const bool flipsSection = (scales_[0].x < 0.0) != (scales_[0].y < 0.0);
    return bends_ && flipsSection != (meshRange_ < 0.0);
}

} // namespace rocks::render
