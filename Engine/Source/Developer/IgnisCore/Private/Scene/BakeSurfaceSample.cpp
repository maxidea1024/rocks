#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Scene/BakeSurfaceSample.h>

// 표면 채널 표본(Docs/Design/Ignis 14.9.9절 "표본 함수").
namespace rocks {

namespace {

namespace bake_surface_sample {

constexpr float TexelCenter = 0.5f;

// 한 축의 이웃 texel 둘과 뒤쪽 이웃의 무게다.
struct Axis {
    uint32 first = 0;
    uint32 second = 0;
    float weight = 0.0f;
};

float FiniteOrZero(float value) noexcept {
    return math::IsFinite(value) ? value : 0.0f;
}

Axis WrapAxis(float coordinate, uint32 size) noexcept {
    const float finite = FiniteOrZero(coordinate);
    // 소수부는 반올림으로 1이 될 수 있다. 아래 나머지가 그 경우도 감는다.
    const float fraction = finite - math::Floor(finite);
    const float position = fraction * static_cast<float>(size) - TexelCenter;
    const float base = math::Floor(position);
    const int32 signedSize = static_cast<int32>(size);
    // base는 [−1, size − 1]이다.
    const int32 first = (static_cast<int32>(base) + signedSize) % signedSize;

    Axis axis;
    axis.first = static_cast<uint32>(first);
    axis.second = static_cast<uint32>((first + 1) % signedSize);
    axis.weight = position - base;
    return axis;
}

Axis ClampAxis(float coordinate, uint32 size) noexcept {
    const float extent = static_cast<float>(size);
    // 격자를 벗어난 좌표는 두 이웃이 같은 가장자리 texel이 되므로 먼저 잘라도 값이 같다(정수
    // 변환이 넘치지 않는다).
    const float position =
        math::Clamp(FiniteOrZero(coordinate) * extent - TexelCenter, -1.0f, extent);
    const float base = math::Floor(position);
    const int32 last = static_cast<int32>(size) - 1;
    const int32 first = static_cast<int32>(base);

    Axis axis;
    axis.first = static_cast<uint32>(math::Clamp(first, 0, last));
    axis.second = static_cast<uint32>(math::Clamp(first + 1, 0, last));
    axis.weight = position - base;
    return axis;
}

// index번째 원소(texel 또는 정점)의 값이다.
Vec3 Element(const BakeSurfaceImage& image, usize index) noexcept {
    const uint16* bits = image.values.Data() + index * image.components;
    const float x = Float16::FromBits(bits[0]).ToFloat();
    if (image.components == 1) {
        return Vec3(x, 0.0f, 0.0f);
    }

    return Vec3(x, Float16::FromBits(bits[1]).ToFloat(), Float16::FromBits(bits[2]).ToFloat());
}

Vec3 Mix(const Vec3& a, const Vec3& b, float weight) noexcept {
    return a + (b - a) * weight;
}

Vec3 Bilinear(const BakeSurfaceImage& image, const Axis& x, const Axis& y) noexcept {
    const usize firstRow = static_cast<usize>(y.first) * image.size;
    const usize secondRow = static_cast<usize>(y.second) * image.size;
    const Vec3 first =
        Mix(Element(image, firstRow + x.first), Element(image, firstRow + x.second), x.weight);
    const Vec3 second =
        Mix(Element(image, secondRow + x.first), Element(image, secondRow + x.second), x.weight);
    return Mix(first, second, y.weight);
}

} // namespace bake_surface_sample

} // namespace

Vec3 SampleBakeSurfaceWrap(const BakeSurfaceImage& image, Vec2 uv) noexcept {
    if (!image.IsPresent() || image.size == 0) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    return bake_surface_sample::Bilinear(image, bake_surface_sample::WrapAxis(uv.x, image.size),
                                         bake_surface_sample::WrapAxis(uv.y, image.size));
}

Vec3 SampleBakeSurfaceClamp(const BakeSurfaceImage& image, Vec2 uv) noexcept {
    if (!image.IsPresent() || image.size == 0) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    return bake_surface_sample::Bilinear(image, bake_surface_sample::ClampAxis(uv.x, image.size),
                                         bake_surface_sample::ClampAxis(uv.y, image.size));
}

Vec3 SampleBakeSurfaceVertices(const BakeSurfaceImage& image, const uint32 (&vertices)[3], float b1,
                               float b2) noexcept {
    if (!image.IsPresent()) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    const Vec3 v0 = bake_surface_sample::Element(image, vertices[0]);
    const Vec3 v1 = bake_surface_sample::Element(image, vertices[1]);
    const Vec3 v2 = bake_surface_sample::Element(image, vertices[2]);
    return v0 + (v1 - v0) * b1 + (v2 - v0) * b2;
}

} // namespace rocks
