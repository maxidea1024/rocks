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
// Rec.709 휘도의 비율이다(GlassLumaWeights).
constexpr float RedWeight = 0.2126f;
constexpr float GreenWeight = 0.7152f;
constexpr float BlueWeight = 0.0722f;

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

GlassShapeSample SampleGlassFieldShape(Vec2 local, const GlassShape& shape,
                                       const GlassFieldPage& page) noexcept {
    const Vec2 size = shape.rect.Size();
    const GlassShapeSample box = SampleGlassShape(local - shape.rect.min, size, {}, 0.0f);
    if (page.width == 0 || page.height == 0 ||
        page.distances.Size() != static_cast<usize>(page.width) * page.height) {
        return {NumericLimits<float>::Max(), {}};
    }

    // 크기 0인 모양은 상자 거리만 쓴다(셰이더와 같다 — 0으로 나누지 않는다).
    if (size.x <= 0.0f || size.y <= 0.0f) {
        return box;
    }

    const GlassShapeField& field = shape.field;
    const Vec2 texel{1.0f / static_cast<float>(page.width), 1.0f / static_cast<float>(page.height)};
    // 띠까지 넓히고 반 텍셀 들인 사각형으로 자른다(atlas 여백 0을 bilinear가 읽지 않게).
    const Vec2 margin = texel * (field.spreadPixels - GlassFieldTexelInset);
    const Vec2 low = field.uv.min - margin;
    const Vec2 high = field.uv.max + margin;
    const Vec2 relative{(local.x - shape.rect.min.x) / size.x,
                        (local.y - shape.rect.min.y) / size.y};
    const Vec2 uv{field.uv.min.x + (field.uv.max.x - field.uv.min.x) * relative.x,
                  field.uv.min.y + (field.uv.max.y - field.uv.min.y) * relative.y};
    const auto fetch = [&page](int32 x, int32 y) noexcept {
        const int32 column = math::Clamp(x, 0, static_cast<int32>(page.width) - 1);
        const int32 row = math::Clamp(y, 0, static_cast<int32>(page.height) - 1);
        return page.distances[static_cast<usize>(row) * page.width + static_cast<usize>(column)];
    };
    // 텍셀 가운데 기준 bilinear다(GPU 표본과 같은 규칙).
    const auto sample = [&](Vec2 at) noexcept {
        const Vec2 clamped{math::Clamp(at.x, low.x, high.x), math::Clamp(at.y, low.y, high.y)};
        const float x = clamped.x * static_cast<float>(page.width) - GlassFieldTexelInset;
        const float y = clamped.y * static_cast<float>(page.height) - GlassFieldTexelInset;
        const float left = math::Floor(x);
        const float top = math::Floor(y);
        const float fx = x - left;
        const float fy = y - top;
        const auto column = static_cast<int32>(left);
        const auto row = static_cast<int32>(top);
        const float upper = fetch(column, row) + (fetch(column + 1, row) - fetch(column, row)) * fx;
        const float lower =
            fetch(column, row + 1) + (fetch(column + 1, row + 1) - fetch(column, row + 1)) * fx;
        return upper + (lower - upper) * fy;
    };

    // 기울기를 축 배율로 나눈 G로 거리 = f / |G|, 법선 = G / |G|다(43.10절 7).
    const float value = sample(uv);
    const Vec2 gradient{sample({uv.x + texel.x, uv.y}) - sample({uv.x - texel.x, uv.y}),
                        sample({uv.x, uv.y + texel.y}) - sample({uv.x, uv.y - texel.y})};
    const float length = gradient.Length();
    const Vec2 scale = field.distanceScale;
    GlassShapeSample result;
    if (length >= GlassMinNormalLength) {
        const Vec2 scaled{gradient.x / length / scale.x, gradient.y / length / scale.y};
        const float scaledLength = scaled.Length();
        result = {value / scaledLength, scaled / scaledLength};
    } else {
        result = {value * math::Min(scale.x, scale.y), {}};
    }

    return box.distance > result.distance ? box : result;
}

GlassGroupSample SampleGlassGroup(Vec2 local, Span<const GlassShape> shapes, float smoothing,
                                  float mergeDistance, const GlassFieldPage& fieldPage) noexcept {
    GlassGroupSample merged;
    if (shapes.IsEmpty()) {
        merged.distance = NumericLimits<float>::Max();
        return merged;
    }

    // 불투명도는 소속도 최댓값 규칙이다(43.10절 2): max(α m) / max m, 소속도가 없으면 가장 가까운
    // 모양의 α.
    float weighted = 0.0f;
    float membership = 0.0f;
    float nearestDistance = NumericLimits<float>::Max();
    float nearestOpacity = 0.0f;
    for (usize i = 0; i < shapes.Size(); ++i) {
        const GlassShape& shape = shapes[i];
        const GlassShapeSample sample =
            IsGlassFieldShape(shape) ? SampleGlassFieldShape(local, shape, fieldPage)
                                     : SampleGlassShape(local - shape.rect.min, shape.rect.Size(),
                                                        shape.cornerRadius, smoothing);
        const float member = GlassMembership(sample.distance, mergeDistance);
        weighted = math::Max(weighted, shape.opacity * member);
        membership = math::Max(membership, member);
        if (i == 0 || sample.distance < nearestDistance) {
            nearestDistance = sample.distance;
            nearestOpacity = shape.opacity;
        }

        merged.opacity = membership > 0.0f ? weighted / membership : nearestOpacity;
        if (i == 0) {
            merged.distance = sample.distance;
            merged.normal = sample.normal;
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
    }

    return merged;
}

float GlassHighlightScale(LinearColor color, float limit) noexcept {
    const float bound = limit * color.a;
    if (bound <= 0.0f) {
        return 1.0f;
    }

    const float r = math::Max(color.r, 0.0f);
    const float g = math::Max(color.g, 0.0f);
    const float b = math::Max(color.b, 0.0f);
    const float level =
        platform::PlatformMath::Sqrt(r * r * RedWeight + g * g * GreenWeight + b * b * BlueWeight);
    const float ratio = level / bound;
    return Pow(1.0f + ratio * ratio * ratio, -1.0f / 3.0f);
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
    constants.shape = {style.cornerSmoothing, static_cast<float>(count), style.mergeDistance,
                       style.highlightLimit};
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
        const bool field = IsGlassFieldShape(shape);
        // 거리장 모양은 반경이 없어 반경 칸 xy에 축별 배율을 싣는다(43.10절 7).
        if (field) {
            constants.radii[i] = {shape.field.distanceScale.x, shape.field.distanceScale.y, 0.0f,
                                  0.0f};
        }

        constants.opacity[i] = {shape.opacity, field ? 1.0f : 0.0f,
                                field ? shape.field.spreadPixels : 0.0f, 0.0f};
        constants.fields[i] = {shape.field.uv.min.x, shape.field.uv.min.y, shape.field.uv.max.x,
                               shape.field.uv.max.y};
    }

    return constants;
}

} // namespace rocks::ui
