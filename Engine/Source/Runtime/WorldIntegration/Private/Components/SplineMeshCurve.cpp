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
// 휜 상자를 재는 단면의 간격 수와, 이웃한 두 단면 사이에서 roll이 도는 각의 한도(라디안)다.
constexpr usize SplineBoundsSlices = 32;
constexpr usize SplineBoundsMaxSlices = 1024;
constexpr double SplineBoundsRollStep = math::Pi<double> / 16.0;
// 구간 가운데에서 잰 굽은 정도가 다른 자리에서 더 클 수 있는 몫이다.
constexpr double SplineBoundsMargin = 1.25;
// 가운데 단면이 양 끝을 이은 선분에서 이보다 벗어난 구간은 반으로 나눈다: 중심은 양 끝 거리의 몫과
// 단면 반지름의 몫 가운데 큰 쪽(또는 최소 cm), 뻗는 방향은 단면 반지름의 몫이다. 반지름의 1/32은
// 단면이 약 0.5라디안 도는 구간이다.
constexpr double SplineBoundsChordShare = 1.0 / 16.0;
constexpr double SplineBoundsRadiusShare = 1.0 / 32.0;
constexpr double SplineBoundsMinDeviation = 0.01;
// 구간 하나를 나누는 횟수의 한도다.
constexpr uint32 SplineBoundsMaxSplits = 10;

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

// 단면 상자(진행 축을 뺀 메시 상자)를 단면에 놓은 것이다: 가운데와, 메시 세 축으로 뻗는 반 크기다.
struct SplineBoundsSection {
    SplineBoundsSection(const SplineMeshSlice& slice, const Vec3d& boxCenter,
                        const Vec3d& boxExtent) noexcept
        : center(slice.TransformPoint(boxCenter)),
          sides{slice.TransformVector(Vec3d(boxExtent.x, 0.0, 0.0)),
                slice.TransformVector(Vec3d(0.0, boxExtent.y, 0.0)),
                slice.TransformVector(Vec3d(0.0, 0.0, boxExtent.z))} {
    }

    // 단면이 어느 방향으로 돌아도 넘지 않는 반지름이다.
    double Radius() const noexcept {
        return math::Sqrt(Dot(sides[0], sides[0]) + Dot(sides[1], sides[1]) +
                          Dot(sides[2], sides[2]));
    }

    Vec3d center;
    Vec3d sides[3];
};

// 놓은 단면들을 감싸는 상자다. padding은 축마다 더 넓히는 양이다.
struct SplineBoundsBox {
    void Add(const SplineBoundsSection& section, const Vec3d& padding) noexcept {
        AddBox(section.center, section.sides[0].GetAbs() + section.sides[1].GetAbs() +
                                   section.sides[2].GetAbs() + padding);
    }

    void AddBox(const Vec3d& center, const Vec3d& reach) noexcept {
        low = isEmpty ? center - reach : ComponentMin(low, center - reach);
        high = isEmpty ? center + reach : ComponentMax(high, center + reach);
        isEmpty = false;
    }

    Vec3d low;
    Vec3d high;
    bool isEmpty = true;
};

// 매개변수 from–to 구간을 box에 넣는다. head와 tail은 양 끝 단면이다. 단면의 점이 지나는 길은
// 2차 미분이 고르면 가운데에서 선분과 가장 멀다. 그래서 가운데 단면이 벗어난 만큼 넓힌다. 많이
// 벗어난 구간은 고르다고 볼 수 없으므로 나눈다: 진행 방향이 up 옆을 스치면 단면이 아주 짧은
// 구간에서 돈다.
template <class SectionAt>
void AddSplineBoundsSpan(SplineBoundsBox& box, const SectionAt& sectionAt, double from, double to,
                         const SplineBoundsSection& head, const SplineBoundsSection& tail,
                         uint32 splits) noexcept {
    const double at = (from + to) * 0.5;
    const SplineBoundsSection middle = sectionAt(at);
    const Vec3d between = (head.center + tail.center) * 0.5;
    const Vec3d drift = (between - middle.center).GetAbs();
    Vec3d turn = Vec3d::Zero();
    for (usize side = 0; side < 3; ++side) {
        turn = turn + ((head.sides[side] + tail.sides[side]) * 0.5 - middle.sides[side]).GetAbs();
    }

    const double chord = (tail.center - head.center).Length();
    const double radius = math::Max(middle.Radius(), math::Max(head.Radius(), tail.Radius()));
    const double driftLimit =
        math::Max(math::Max(chord * SplineBoundsChordShare, radius * SplineBoundsRadiusShare),
                  SplineBoundsMinDeviation);
    const double turnLimit = math::Max(radius * SplineBoundsRadiusShare, SplineBoundsMinDeviation);
    if (drift.Length() <= driftLimit && turn.Length() <= turnLimit) {
        const Vec3d bulge = (drift + turn) * SplineBoundsMargin;
        box.Add(head, bulge);
        box.Add(middle, bulge);
        box.Add(tail, bulge);
        return;
    }

    if (splits < SplineBoundsMaxSplits) {
        AddSplineBoundsSpan(box, sectionAt, from, at, head, middle, splits + 1);
        AddSplineBoundsSpan(box, sectionAt, at, to, middle, tail, splits + 1);
        return;
    }

    // 거의 한 자리에서 뒤집히는 단면이다. 도는 길을 모르므로 어느 방향이든 들어가는 상자를 넣는다.
    // offset으로 비켜난 중심도 양 끝을 지름으로 하는 공 안에서 돈다.
    box.AddBox(between, Vec3d::Splat(radius + chord * 0.5));
}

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

double SplineMeshCurve::LargestStretch() const noexcept {
    // 배율은 곡선 자리에 따라 한 방향으로만 바뀌므로 절댓값이 가장 큰 곳은 메시의 끝이다.
    const Vec2d low = ScaleAt(minRatio_);
    const Vec2d high = ScaleAt(maxRatio_);
    double largest = math::Max(1.0, math::Max(math::Max(math::Abs(low.x), math::Abs(low.y)),
                                              math::Max(math::Abs(high.x), math::Abs(high.y))));
    const double range = math::Abs(MeshRange());
    if (range <= 0.0) {
        return largest;
    }

    // 접선의 길이가 그 자리에서 늘어난 정도다. 전체 길이의 비로 재면 한쪽만 늘어난 곡선의 늘어난
    // 쪽을 놓친다. 길이의 제곱은 4차식이므로 이 간격이면 가장 큰 값을 거의 놓치지 않는다.
    constexpr uint32 SegmentCount = 32;
    const SplineTangentTerms terms(params_);
    double steepest = 0.0;
    for (uint32 segment = 0; segment <= SegmentCount; ++segment) {
        const double along = static_cast<double>(segment) / static_cast<double>(SegmentCount);
        const Vec3d tangent = terms.At(minRatio_ + (maxRatio_ - minRatio_) * along);
        steepest = math::Max(steepest, tangent.Length());
    }

    largest = math::Max(largest, steepest / range);
    return largest;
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
    const auto sectionAt = [&](double ratio) noexcept {
        return SplineBoundsSection(SliceAtRatio(ratio), center, extent);
    };

    // roll이 여러 바퀴 도는 곡선은 단면을 더 놓는다. smoothstep의 기울기는 1.5까지다.
    const double turn =
        math::Abs(params_.endRoll - params_.startRoll) * (smooth_ ? 1.5 : maxRatio_ - minRatio_);
    const double wanted = math::Min(math::Ceil(turn / SplineBoundsRollStep),
                                    static_cast<double>(SplineBoundsMaxSlices));
    const usize slices = math::Max(SplineBoundsSlices, static_cast<usize>(wanted));
    const double step = (maxRatio_ - minRatio_) / static_cast<double>(slices);
    SplineBoundsBox box;
    SplineBoundsSection head = sectionAt(minRatio_);
    double from = minRatio_;
    for (usize index = 1; index <= slices; ++index) {
        const double to =
            index == slices ? maxRatio_ : minRatio_ + step * static_cast<double>(index);
        const SplineBoundsSection tail = sectionAt(to);
        AddSplineBoundsSpan(box, sectionAt, from, to, head, tail, 0);
        head = tail;
        from = to;
    }

    // 곡선이 되돌아가는 자리는 정확히 놓는다.
    const auto addInside = [&](double ratio) noexcept {
        if (ratio > minRatio_ && ratio < maxRatio_) {
            box.Add(sectionAt(ratio), Vec3d::Zero());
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
