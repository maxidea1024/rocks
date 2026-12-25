#include <ContentHashing/ContentHasher.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/VectorUtility.h>
#include <Platform/Memory.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>

// 휘는 메시의 변형 계산이다(Docs/Design/EngineRuntime 46.3·46.5절 — UE
// SplineMeshSceneProxyDesc.cpp).
namespace rocks {

namespace {

// 경계 값 둘과 메시 두께를 같다고 보는 차이다(UE IsNearlyEqual·UE_SMALL_NUMBER, cm).
constexpr double SplineMeshNearlyEqual = 1.0e-8;
// 길이 제곱이 이보다 작은 벡터는 방향이 없다고 본다(UE GetSafeNormal·UE_SMALL_NUMBER). 0만 거르면
// up과 거의 나란한 방향의 단면이 계산 잔차의 방향으로 펼쳐진다.
constexpr double SplineMeshMinSquaredLength = 1.0e-8;

Vec3d SplineSafeNormal(const Vec3d& value) noexcept {
    const double squared = Dot(value, value);
    return squared < SplineMeshMinSquaredLength ? Vec3d::Zero()
                                                : value * (1.0 / math::Sqrt(squared));
}

void HashSplineValue(ContentHasher& hasher, double value) noexcept {
    // −0은 결과를 바꾸지 않는다.
    const uint64 bits = platform::BitCast<uint64>(value == 0.0 ? 0.0 : value);
    uint8 bytes[sizeof(bits)];
    for (usize index = 0; index < sizeof(bits); ++index) {
        bytes[index] = static_cast<uint8>(bits >> (index * 8));
    }

    hasher.Update(Span<const uint8>(bytes, sizeof(bytes)));
}

void HashSplineValue(ContentHasher& hasher, const Vec2d& value) noexcept {
    HashSplineValue(hasher, value.x);
    HashSplineValue(hasher, value.y);
}

void HashSplineValue(ContentHasher& hasher, const Vec3d& value) noexcept {
    HashSplineValue(hasher, value.x);
    HashSplineValue(hasher, value.y);
    HashSplineValue(hasher, value.z);
}

double SplineAxisValue(const Vec3d& value, SplineMeshAxis axis) noexcept {
    return axis == SplineMeshAxis::X ? value.x : (axis == SplineMeshAxis::Y ? value.y : value.z);
}

// 축을 뒤집는 배율인지에 따른 부호다. 0은 뒤집지 않는다(UE SplineMeshCalcSliceRot).
double SplineAxisSign(double scale) noexcept {
    return scale < 0.0 ? -1.0 : 1.0;
}

Vec3d WithoutSplineAxis(Vec3d value, SplineMeshAxis axis) noexcept {
    if (axis == SplineMeshAxis::X) {
        value.x = 0.0;
    } else if (axis == SplineMeshAxis::Y) {
        value.y = 0.0;
    } else {
        value.z = 0.0;
    }

    return value;
}

// 곡선의 미분 a·A² + b·A + c의 계수다(UE SplineEvalTangent).
struct SplineTangentTerms {
    explicit SplineTangentTerms(const SplineMeshParams& params) noexcept
        : a((params.startPos - params.endPos) * 6.0 +
            (params.startTangent + params.endTangent) * 3.0),
          b((params.endPos - params.startPos) * 6.0 - params.startTangent * 4.0 -
            params.endTangent * 2.0),
          c(params.startTangent) {
    }

    Vec3d At(double ratio) const noexcept {
        return (a * ratio + b) * ratio + c;
    }

    Vec3d a;
    Vec3d b;
    Vec3d c;
};

Vec3d SplinePositionAt(const SplineMeshParams& params, double ratio) noexcept {
    const double square = ratio * ratio;
    const double cube = square * ratio;
    return params.startPos * (2.0 * cube - 3.0 * square + 1.0) +
           params.startTangent * (cube - 2.0 * square + ratio) +
           params.endTangent * (cube - square) + params.endPos * (3.0 * square - 2.0 * cube);
}

// 단면 상자(진행 축을 뺀 메시 상자)를 단면에 놓고 감싼 상자를 합친다.
struct SplineBoundsBox {
    void Add(const SplineMeshSlice& slice, const Vec3d& center, const Vec3d& extent) noexcept {
        const Vec3d placed = slice.TransformPoint(center);
        const Vec3d reach = slice.TransformVector(Vec3d(extent.x, 0.0, 0.0)).GetAbs() +
                            slice.TransformVector(Vec3d(0.0, extent.y, 0.0)).GetAbs() +
                            slice.TransformVector(Vec3d(0.0, 0.0, extent.z)).GetAbs();
        low = isEmpty ? placed - reach : ComponentMin(low, placed - reach);
        high = isEmpty ? placed + reach : ComponentMax(high, placed + reach);
        isEmpty = false;
    }

    Vec3d low;
    Vec3d high;
    bool isEmpty = true;
};

} // namespace

Transform SplineMeshSlice::ToTransform() const noexcept {
    // 축은 단위 벡터이거나 0 벡터다.
    const Vec3d units[3] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    usize present = 0;
    // 셋 다 0이면(길이 0 접선) 돌리지 않는다. 하나만 남으면(진행 축) 그 축만 맞춘다.
    Quatd rotation = Quatd::Identity();
    for (usize index = 0; index < 3; ++index) {
        if (axes[index] != Vec3d::Zero()) {
            ++present;
            rotation = math::FindBetweenNormals(units[index], axes[index]);
        }
    }

    if (present == 3) {
        const Mat4d matrix =
            Mat4d::FromRows(Vec4d(axes[0].x, axes[0].y, axes[0].z, 0.0),
                            Vec4d(axes[1].x, axes[1].y, axes[1].z, 0.0),
                            Vec4d(axes[2].x, axes[2].y, axes[2].z, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0));
        const Result<Quatd> found = Quatd::TryFromRotationMatrix(matrix);
        rotation = found ? found.Value() : Quatd::Identity();
    }

    return Transform(rotation, origin, scale);
}

SplineMeshCurve::SplineMeshCurve(const SplineMeshParams& params, const Vec3d& upDir,
                                 SplineMeshAxis axis, bool smooth, double boundaryMin,
                                 double boundaryMax, const ComponentBounds& meshBounds,
                                 const ComponentBounds& sourceBounds) noexcept
    : params_(params), upDir_(upDir), meshBounds_(meshBounds), axis_(axis), smooth_(smooth) {
    const double center = SplineAxisValue(sourceBounds.origin, axis);
    const double extent = SplineAxisValue(sourceBounds.boxExtent, axis);
    low_ = center - extent;
    range_ = 2.0 * extent;
    if (math::Abs(boundaryMax - boundaryMin) <= SplineMeshNearlyEqual) {
        return;
    }

    // 경계 값이 있으면 상자의 양 끝이 0과 1 밖이나 안쪽에 놓인다. max가 min보다 작으면 순서가
    // 뒤집히므로 작은 쪽을 앞에 둔다.
    low_ = boundaryMin;
    range_ = boundaryMax - boundaryMin;
    const double first = RatioAlong(center - extent);
    const double second = RatioAlong(center + extent);
    minRatio_ = math::Clamp(math::Min(first, second), -MaxExtrapolation, MaxExtrapolation);
    maxRatio_ = math::Clamp(math::Max(first, second), -MaxExtrapolation, MaxExtrapolation);
}

double SplineMeshCurve::MeshRange() const noexcept {
    return math::Abs(range_) <= SplineMeshNearlyEqual ? 0.0 : range_;
}

double SplineMeshCurve::RatioAlong(double distance) const noexcept {
    const double range = MeshRange();
    return range == 0.0 ? 0.0 : (distance - low_) / range;
}

double SplineMeshCurve::BlendAt(double ratio) const noexcept {
    const double unit = math::Clamp(ratio, 0.0, 1.0);
    return smooth_ ? unit * unit * (3.0 - 2.0 * unit) : ratio;
}

Vec2d SplineMeshCurve::ScaleAt(double ratio) const noexcept {
    return params_.startScale + (params_.endScale - params_.startScale) * BlendAt(ratio);
}

Vec3d SplineMeshCurve::PositionAtRatio(double ratio) const noexcept {
    const double inside = math::Clamp(ratio, minRatio_, maxRatio_);
    return SplinePositionAt(params_, inside) +
           SplineTangentTerms(params_).At(inside) * (ratio - inside);
}

SplineMeshSlice SplineMeshCurve::SliceAtRatio(double ratio) const noexcept {
    const SplineTangentTerms terms(params_);
    const double inside = math::Clamp(ratio, minRatio_, maxRatio_);
    const Vec3d tangent = terms.At(inside);
    const Vec3d position = SplinePositionAt(params_, inside) + tangent * (ratio - inside);
    const Vec3d forward = SplineSafeNormal(tangent);
    const Vec3d baseRight = SplineSafeNormal(Cross(upDir_, forward));
    const Vec3d baseUp = SplineSafeNormal(Cross(forward, baseRight));
    const double blend = BlendAt(ratio);
    const Vec2d offset = params_.startOffset + (params_.endOffset - params_.startOffset) * blend;
    const Vec2d scale = ScaleAt(ratio);
    const double roll = params_.startRoll + (params_.endRoll - params_.startRoll) * blend;
    const double sine = math::Sin(roll);
    const double cosine = math::Cos(roll);
    const Vec3d right = baseRight * cosine - baseUp * sine;
    const Vec3d up = baseUp * cosine + baseRight * sine;

    // 진행 축이 메시의 어느 축인가에 따라 순환 배치한다: X는 (앞, 오른쪽, 위), Y는 (위, 앞,
    // 오른쪽), Z는 (오른쪽, 위, 앞).
    SplineMeshSlice slice;
    slice.origin = position + baseRight * offset.x + baseUp * offset.y;
    if (axis_ == SplineMeshAxis::X) {
        slice.axes[0] = forward;
        slice.axes[1] = right;
        slice.axes[2] = up;
        slice.scale = Vec3d(1.0, scale.x, scale.y);
    } else if (axis_ == SplineMeshAxis::Y) {
        slice.axes[0] = up;
        slice.axes[1] = forward;
        slice.axes[2] = right;
        slice.scale = Vec3d(scale.y, 1.0, scale.x);
    } else {
        slice.axes[0] = right;
        slice.axes[1] = up;
        slice.axes[2] = forward;
        slice.scale = Vec3d(scale.x, scale.y, 1.0);
    }

    return slice;
}

Vec3d SplineMeshCurve::DeformPoint(const Vec3d& point) const noexcept {
    return SliceAt(SplineAxisValue(point, axis_)).TransformPoint(WithoutSplineAxis(point, axis_));
}

Vec3d SplineMeshCurve::DeformDirection(double distance, const Vec3d& direction) const noexcept {
    const SplineMeshSlice slice = SliceAt(distance);
    Vec3d signs(SplineAxisSign(slice.scale.x), SplineAxisSign(slice.scale.y),
                SplineAxisSign(slice.scale.z));
    // 진행 축의 배율은 1이다. 뒤집힌 경계는 메시의 앞을 곡선의 뒤로 보낸다.
    const double forward = SplineAxisSign(range_);
    if (axis_ == SplineMeshAxis::X) {
        signs.x = forward;
    } else if (axis_ == SplineMeshAxis::Y) {
        signs.y = forward;
    } else {
        signs.z = forward;
    }

    return slice.axes[0] * (direction.x * signs.x) + slice.axes[1] * (direction.y * signs.y) +
           slice.axes[2] * (direction.z * signs.z);
}

ComponentBounds SplineMeshCurve::DeformBounds() const noexcept {
    const Vec3d center = WithoutSplineAxis(meshBounds_.origin, axis_);
    const Vec3d extent = WithoutSplineAxis(meshBounds_.boxExtent, axis_);
    SplineBoundsBox box;
    box.Add(SliceAtRatio(minRatio_), center, extent);
    box.Add(SliceAtRatio(maxRatio_), center, extent);
    const auto addInside = [&](double ratio) noexcept {
        if (ratio > minRatio_ && ratio < maxRatio_) {
            box.Add(SliceAtRatio(ratio), center, extent);
        }
    };
    const SplineTangentTerms terms(params_);
    for (usize index = 0; index < 3; ++index) {
        const double a = terms.a[index];
        const double b = terms.b[index];
        const double c = terms.c[index];
        const double discriminant = b * b - 4.0 * a * c;
        if (discriminant < 0.0) {
            continue;
        }

        // 두 근을 q / a와 c / q로 구한다. a가 0에 가까워도 c / q가 1차식의 근으로 이어진다(ERD238 —
        // UE는 a가 0이면 건너뛰어 접선이 대칭인 활의 꼭대기를 놓친다).
        const double root = math::Sqrt(discriminant);
        const double q = -0.5 * (b + (b < 0.0 ? -root : root));
        if (a != 0.0) {
            addInside(q / a);
        }

        if (q != 0.0) {
            addInside(c / q);
        }
    }

    ComponentBounds bounds;
    bounds.origin = (box.low + box.high) * 0.5;
    bounds.boxExtent = (box.high - box.low) * 0.5;
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

bool SplineMeshCurve::IsMirroredAt(double distance) const noexcept {
    const Vec2d scale = ScaleAt(RatioAlong(distance));
    return SplineAxisSign(scale.x) * SplineAxisSign(scale.y) * SplineAxisSign(range_) < 0.0;
}

void SplineMeshCurve::HashDeform(ContentHasher& hasher) const noexcept {
    HashSplineValue(hasher, params_.startPos);
    HashSplineValue(hasher, params_.startTangent);
    HashSplineValue(hasher, params_.startScale);
    HashSplineValue(hasher, params_.startRoll);
    HashSplineValue(hasher, params_.startOffset);
    HashSplineValue(hasher, params_.endPos);
    HashSplineValue(hasher, params_.endTangent);
    HashSplineValue(hasher, params_.endScale);
    HashSplineValue(hasher, params_.endRoll);
    HashSplineValue(hasher, params_.endOffset);
    HashSplineValue(hasher, upDir_);
    HashSplineValue(hasher, low_);
    HashSplineValue(hasher, range_);
    HashSplineValue(hasher, minRatio_);
    HashSplineValue(hasher, maxRatio_);
    const uint8 modes[] = {static_cast<uint8>(axis_), static_cast<uint8>(smooth_ ? 1 : 0)};
    hasher.Update(Span<const uint8>(modes, sizeof(modes)));
}

} // namespace rocks
