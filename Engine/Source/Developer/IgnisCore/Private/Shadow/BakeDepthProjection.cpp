#include "BakeDepthProjection.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <IgnisCore/Backend/BakeDepthMapSize.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>

namespace rocks::ignis {

namespace BakeDepthProjection_cpp {

// 칸 하나가 덮는 길이(cm)다(UE StaticShadowDepthMapTransitionSampleDistance).
constexpr double SampleDistance = 10.0;
// 광원 공간에서 이보다 얇은 범위는 늘린다(cm). 0이면 배율이 무한대가 된다.
constexpr double MinimumThickness = 1.0;

bool SeesEveryDirection(BakeLightType type) noexcept {
    return type == BakeLightType::Point || type == BakeLightType::Rect;
}

double RadiusOf(const BakeLight& light) noexcept {
    return math::Max<double>(light.attenuationRadius, MinimumThickness);
}

double FractionOf(uint32 index, uint32 count) noexcept {
    return static_cast<double>(index) / static_cast<double>(count - 1);
}

double Blend(double from, double to, double fraction) noexcept {
    return from + (to - from) * fraction;
}

// 행 벡터 행렬의 한 열(출력 성분 하나)을 채운다. 출력은 Dot(p, factors) + offset이다.
void SetColumn(Mat4d& matrix, int column, const Vec3d& factors, double offset) noexcept {
    matrix.At(0, column) = factors.x;
    matrix.At(1, column) = factors.y;
    matrix.At(2, column) = factors.z;
    matrix.At(3, column) = offset;
}

} // namespace BakeDepthProjection_cpp

BakeDepthProjection::BakeDepthProjection(const BakeLight& light, const BakeBox& importance) noexcept
    : type_(light.type), axisZ_(MakeBakeLightEmitter(light).normal), position_(light.position) {
    using namespace BakeDepthProjection_cpp;
    math::FindBestAxisVectors(axisZ_, axisX_, axisY_);
    switch (type_) {
    case BakeLightType::Directional:
        FitDirectional(importance);
        return;
    case BakeLightType::Spot:
        FitSpot(light);
        return;
    case BakeLightType::Point:
    case BakeLightType::Rect:
        break;
    }

    // 반지름의 원둘레를 어림한 값이다(UE AttenuationRadius × 4).
    constexpr double Circumference = 4.0;
    high_.z = RadiusOf(light);
    const double side = high_.z * Circumference / SampleDistance;
    SetSize(side, side);
}

void BakeDepthProjection::FitDirectional(const BakeBox& importance) noexcept {
    using namespace BakeDepthProjection_cpp;
    BakeBox bounds;
    for (uint32 corner = 0; corner < BakeBox::CornerCount; ++corner) {
        const Vec3d point = importance.CornerAt(corner);
        bounds.Add(Vec3d(Dot(point, axisX_), Dot(point, axisY_), Dot(point, axisZ_)));
    }

    const auto widen = [](double& low, double& high) noexcept {
        if (high - low < MinimumThickness) {
            const double middle = 0.5 * (low + high);
            low = middle - 0.5 * MinimumThickness;
            high = middle + 0.5 * MinimumThickness;
        }
    };
    widen(bounds.low.x, bounds.high.x);
    widen(bounds.low.y, bounds.high.y);
    widen(bounds.low.z, bounds.high.z);
    low_ = bounds.low;
    high_ = bounds.high;
    SetSize((high_.x - low_.x) / SampleDistance, (high_.y - low_.y) / SampleDistance);
}

void BakeDepthProjection::FitSpot(const BakeLight& light) noexcept {
    using namespace BakeDepthProjection_cpp;
    constexpr double HalfTurnDegrees = 180.0;
    const double angle = light.outerConeAngle / HalfTurnDegrees;
    const double radius = RadiusOf(light);
    const double half = math::Max(
        radius * deterministic::SinPi(angle) / deterministic::CosPi(angle), 0.5 * MinimumThickness);
    low_ = Vec3d(-half, -half, 0.0);
    high_ = Vec3d(half, half, radius);
    // UE는 지름이 아니라 반지름으로 나눈다.
    SetSize(half / SampleDistance, half / SampleDistance);
}

void BakeDepthProjection::SetSize(double width, double height) noexcept {
    constexpr double Smallest = BakeMinDepthMapSide;
    constexpr double Largest = BakeMaxDepthMapSide;
    constexpr double MostTexels = BakeMaxDepthMapTexels;
    // 정수로 바꾸기 전에 자르는 값이다. 전체 상한이 이보다 훨씬 작다.
    constexpr double Unreasonable = 1.0e9;
    double sizeX = math::Floor(math::Clamp(width, Smallest, Unreasonable));
    double sizeY = math::Floor(math::Clamp(height, Smallest, Unreasonable));
    if (sizeX * sizeY > MostTexels) {
        const double aspect = sizeX / sizeY;
        sizeY = math::Max(math::Floor(math::Sqrt(MostTexels / aspect)), 1.0);
        sizeX = math::Floor(MostTexels / sizeY);
    }

    // 길쭉한 맵은 한 변이 범위를 벗어날 수 있다. 짧은 변을 늘리면 긴 변을 다시 줄인다.
    sizeX = math::Clamp(sizeX, Smallest, Largest);
    sizeY = math::Clamp(sizeY, Smallest, Largest);
    width_ = static_cast<uint32>(sizeX);
    height_ = static_cast<uint32>(sizeY);
}

BakeRay BakeDepthProjection::RayAt(uint32 x, uint32 y) const noexcept {
    using namespace BakeDepthProjection_cpp;
    const double u = FractionOf(x, width_);
    const double v = FractionOf(y, height_);
    Vec3d origin = position_;
    Vec3d direction = axisZ_;
    double distance = high_.z;
    if (type_ == BakeLightType::Directional) {
        origin = axisX_ * Blend(low_.x, high_.x, u) + axisY_ * Blend(low_.y, high_.y, v) +
                 axisZ_ * low_.z;
        distance = high_.z - low_.z;
    } else if (SeesEveryDirection(type_)) {
        const double sine = deterministic::SinPi(v);
        direction = Vec3d(deterministic::CosPi(2.0 * u) * sine,
                          deterministic::SinPi(2.0 * u) * sine, deterministic::CosPi(v));
    } else {
        const Vec3d end = axisX_ * Blend(low_.x, high_.x, u) + axisY_ * Blend(low_.y, high_.y, v) +
                          axisZ_ * high_.z;
        distance = end.Length();
        direction = end;
    }

    BakeRay ray;
    ray.origin = Vec3(origin);
    ray.direction = Vec3(direction.NormalizedOr(axisZ_));
    ray.maxDistance = static_cast<float>(distance);
    ray.isFromLight = true;
    return ray;
}

Mat4d BakeDepthProjection::WorldToLight(const Vec3d& origin) const noexcept {
    using namespace BakeDepthProjection_cpp;
    Mat4d out;
    if (SeesEveryDirection(type_)) {
        return out;
    }

    if (type_ == BakeLightType::Directional) {
        const Vec3d size = high_ - low_;
        SetColumn(out, 0, axisX_ * (1.0 / size.x), -(Dot(axisX_, origin) + low_.x) / size.x);
        SetColumn(out, 1, axisY_ * (1.0 / size.y), -(Dot(axisY_, origin) + low_.y) / size.y);
        SetColumn(out, 2, axisZ_ * (1.0 / size.z), -(Dot(axisZ_, origin) + low_.z) / size.z);
        return out;
    }

    // 원근 투영 뒤 [−1, 1]을 [0, 1]로 옮긴 것이다. w가 광원에서의 깊이이고 z는 나누지 않는다.
    const Vec3d apex = origin + position_;
    const double scale = 0.5 * high_.z / high_.x;
    const Vec3d x = axisX_ * scale + axisZ_ * 0.5;
    const Vec3d y = axisY_ * scale + axisZ_ * 0.5;
    const Vec3d z = axisZ_ * (1.0 / high_.z);
    SetColumn(out, 0, x, -Dot(x, apex));
    SetColumn(out, 1, y, -Dot(y, apex));
    SetColumn(out, 2, z, -Dot(z, apex));
    SetColumn(out, 3, axisZ_, -Dot(axisZ_, apex));
    return out;
}

} // namespace rocks::ignis
