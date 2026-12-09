#include <UiRender/GlassShading.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::ui {

namespace {

// 턱 단면 지수다(볼록 squircle (1 - (1 - t)^4)^(1/4) — 43.3절).
constexpr float BezelProfilePower = 4.0f;
constexpr float BezelProfileRoot = 0.25f;
constexpr float BezelSlopeRoot = -0.75f;

// 모서리 사분면의 반경이다(x = 왼쪽 위, y = 오른쪽 위, z = 오른쪽 아래, w = 왼쪽 아래).
float CornerRadiusAt(Vec2 centered, Vec4 radii, Vec2 half) noexcept {
    const float top = centered.x < 0.0f ? radii.x : radii.y;
    const float bottom = centered.x < 0.0f ? radii.w : radii.z;
    return math::Min(centered.y < 0.0f ? top : bottom, math::Min(half.x, half.y));
}

float Pow(float value, float exponent) noexcept {
    return platform::PlatformMath::Pow(value, exponent);
}

} // namespace

float GlassCornerExponent(float smoothing) noexcept {
    return GlassCornerExponentMin +
           (GlassCornerExponentMax - GlassCornerExponentMin) * math::Clamp(smoothing, 0.0f, 1.0f);
}

float GlassEffectiveSmoothing(float smoothing, float radius, float halfShort) noexcept {
    if (radius <= 0.0f) {
        return 0.0f;
    }

    return math::Clamp(math::Min(smoothing, halfShort / radius - 1.0f), 0.0f, 1.0f);
}

GlassShapeSample SampleGlassShape(Vec2 local, Vec2 size, Vec4 cornerRadius,
                                  float smoothing) noexcept {
    const Vec2 half{size.x * 0.5f, size.y * 0.5f};
    const Vec2 centered{local.x - half.x, local.y - half.y};
    const Vec2 side{centered.x < 0.0f ? -1.0f : 1.0f, centered.y < 0.0f ? -1.0f : 1.0f};
    const float radius = CornerRadiusAt(centered, cornerRadius, half);
    const float exponent =
        GlassCornerExponent(GlassEffectiveSmoothing(smoothing, radius, math::Min(half.x, half.y)));
    const Vec2 q{math::Abs(centered.x) - (half.x - radius),
                 math::Abs(centered.y) - (half.y - radius)};
    GlassShapeSample sample;
    if (q.x > 0.0f && q.y > 0.0f) {
        // 모서리 구간은 superellipse ‖q‖ₑ - r이다. 큰 성분으로 나눠 거듭제곱 범위를 줄인다.
        const float scale = math::Max(q.x, q.y);
        const Vec2 unit{q.x / scale, q.y / scale};
        const float sum = Pow(unit.x, exponent) + Pow(unit.y, exponent);
        const Vec2 gradient{Pow(unit.x, exponent - 1.0f), Pow(unit.y, exponent - 1.0f)};
        const float length = gradient.Length();
        sample.normal = {side.x * gradient.x / length, side.y * gradient.y / length};
        sample.distance = scale * Pow(sum, 1.0f / exponent) - radius;
        return sample;
    }

    sample.normal = q.x > q.y ? Vec2{side.x, 0.0f} : Vec2{0.0f, side.y};
    sample.distance = math::Max(q.x, q.y) - radius;
    return sample;
}

float GlassBezelHeight(float t, float thickness) noexcept {
    const float rest = 1.0f - math::Clamp(t, 0.0f, 1.0f);
    const float inner = math::Max(1.0f - Pow(rest, BezelProfilePower), GlassMinProfile);
    return thickness * Pow(inner, BezelProfileRoot);
}

float GlassRefractionOffset(float distance, float bezelWidth, float thickness,
                            float refractiveIndex) noexcept {
    if (bezelWidth <= 0.0f || thickness <= 0.0f || distance >= 0.0f || refractiveIndex <= 1.0f) {
        return 0.0f;
    }

    const float t = math::Clamp(-distance / bezelWidth, 0.0f, 1.0f);
    const float rest = 1.0f - t;
    const float inner = math::Max(1.0f - Pow(rest, BezelProfilePower), GlassMinProfile);
    const float height = thickness * Pow(inner, BezelProfileRoot);
    // dh/dt = H (1 - t)^3 inner^(-3/4), 기울기는 지역 거리당 높이다.
    const float slope = math::Min(
        thickness * rest * rest * rest * Pow(inner, BezelSlopeRoot) / bezelWidth, GlassMaxSlope);
    const float cosIn = 1.0f / math::Sqrt(1.0f + slope * slope);
    const float sinIn = slope * cosIn;
    const float sinOut = sinIn / refractiveIndex;
    const float cosOut = math::Sqrt(1.0f - sinOut * sinOut);
    // tan(θ1 - θ2) = (sin1 cos2 - cos1 sin2) / (cos1 cos2 + sin1 sin2)다.
    return height * (sinIn * cosOut - cosIn * sinOut) / (cosIn * cosOut + sinIn * sinOut);
}

Vec2 GlassLightDirection(float degrees) noexcept {
    const float radians = math::DegreesToRadians(degrees);
    return {math::Cos(radians), math::Sin(radians)};
}

float GlassRimLight(float distance, Vec2 screenNormal, Vec2 lightDirection, float rimWidth,
                    float intensity, float backIntensity) noexcept {
    if (rimWidth <= 0.0f) {
        return 0.0f;
    }

    const float band = 1.0f - math::SmoothStep(0.0f, rimWidth, math::Max(-distance, 0.0f));
    const float facing = Dot(screenNormal, lightDirection);
    const float lit = math::Max(facing, 0.0f);
    const float back = math::Max(-facing, 0.0f);
    return band * (intensity * lit * lit + backIntensity * back * back);
}

GlassGroupSample SampleGlassGroup(Vec2 local, Span<const GlassShape> shapes, float smoothing,
                                  float mergeDistance) noexcept {
    GlassGroupSample merged;
    if (shapes.IsEmpty()) {
        merged.distance = NumericLimits<float>::Max();
        return merged;
    }

    for (usize i = 0; i < shapes.Size(); ++i) {
        const GlassShape& shape = shapes[i];
        const GlassShapeSample sample = SampleGlassShape(local - shape.rect.min, shape.rect.Size(),
                                                         shape.cornerRadius, smoothing);
        if (i == 0) {
            merged = {sample.distance, sample.normal, shape.opacity};
            continue;
        }

        // h는 앞(접은) 모양 쪽 무게다: h = clamp(0.5 + 0.5 (b - a) / k, 0, 1).
        const float a = merged.distance;
        const float b = sample.distance;
        const float h = mergeDistance > 0.0f
                            ? math::Clamp(0.5f + 0.5f * (b - a) / mergeDistance, 0.0f, 1.0f)
                        : a <= b ? 1.0f
                                 : 0.0f;
        const Vec2 blended = sample.normal + (merged.normal - sample.normal) * h;
        const float length = blended.Length();
        merged.distance = b + (a - b) * h - mergeDistance * h * (1.0f - h);
        merged.normal = length >= GlassMinNormalLength ? blended / length : merged.normal;
        merged.opacity = shape.opacity + (merged.opacity - shape.opacity) * h;
    }

    return merged;
}

GlassShaderConstants MakeGlassShaderConstants(Vec4 screen, Vec4 resultRect, float downsample,
                                              const GlassDraw& draw) noexcept {
    const GlassStyle& style = draw.style;
    const Vec2 light = GlassLightDirection(style.lightAngle);
    GlassShaderConstants constants;
    constants.screen = screen;
    constants.resultRect = resultRect;
    constants.light = {downsample, light.x, light.y, style.rimWidth};
    const uint32 count = math::Min(draw.shapeCount, MaxGlassGroupShapes);
    constants.shape = {style.cornerSmoothing, static_cast<float>(count), style.mergeDistance, 0.0f};
    constants.optics = {style.bezelWidth, style.thickness, style.refractiveIndex, style.dispersion};
    constants.tint = style.tint;
    constants.color = {style.saturation, style.brightness, style.rimIntensity,
                       style.rimBackIntensity};
    return constants;
}

GlassShapeConstants MakeGlassShapeConstants(const GlassDraw& draw) noexcept {
    GlassShapeConstants constants;
    const uint32 count = math::Min(draw.shapeCount, MaxGlassGroupShapes);
    for (uint32 i = 0; i < count; ++i) {
        const GlassShape& shape = draw.shapes[i];
        constants.rects[i] = {shape.rect.min.x, shape.rect.min.y, shape.rect.max.x,
                              shape.rect.max.y};
        constants.radii[i] = shape.cornerRadius;
        constants.opacity[i] = {shape.opacity, 0.0f, 0.0f, 0.0f};
    }

    return constants;
}

} // namespace rocks::ui
