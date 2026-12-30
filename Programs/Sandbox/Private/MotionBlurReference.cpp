#include "MotionBlurReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace sandbox::motion_blur_test {

namespace {

using namespace rocks;
using platform::PlatformMath;

constexpr int32 TileSide = render::MotionBlurTileSize;
constexpr float MinLength = 0.5f;
constexpr float UniformRatio = 0.4f;
constexpr float SameAngle = math::Pi<float> / 36.0f;
constexpr float MaxDepth = 65504.0f;
constexpr float NotWritten = 65504.0f;
constexpr float SweepShrink = 0.99f;
// 사각형 가장자리에서 이보다 가까운 타일은 장치마다 갈릴 수 있다(타일).
constexpr float SweepEdge = 0.004f;
constexpr float MinScatterDepth = 0.0002f;
constexpr float MaxScatterDepth = 0.999f;

struct Polar {
    float reach = 0.0f;
    float angle = 0.0f;
};

Polar ToPolar(const Vector& vector) noexcept {
    const float reach = vector.Length();
    return Polar{reach, reach > 0.0f ? math::Atan2(vector.y, vector.x) : 0.0f};
}

Vector ToCartesian(const Polar& polar) noexcept {
    return Vector{math::Cos(polar.angle) * polar.reach, math::Sin(polar.angle) * polar.reach};
}

float RelativeAngle(float first, float second) noexcept {
    const float difference = math::Abs(first - second);
    return difference > math::Pi<float> ? 2.0f * math::Pi<float> - difference : difference;
}

float Saturate(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

struct PolarRange {
    Polar smallest;
    Polar largest;
    Polar second;
};

Polar Longer(const Polar& first, const Polar& other) noexcept {
    return first.reach > other.reach ? first : other;
}

Polar Shorter(const Polar& first, const Polar& other) noexcept {
    return first.reach > other.reach ? other : first;
}

PolarRange Reduce(const PolarRange& first, const PolarRange& other, bool two) noexcept {
    PolarRange range;
    range.largest = Longer(first.largest, other.largest);
    range.smallest = Shorter(first.smallest, other.smallest);
    if (two) {
        const Polar second = Longer(first.second, other.second);
        const bool same = RelativeAngle(first.largest.angle, other.largest.angle) < SameAngle;
        range.second = same ? second : Longer(Shorter(first.largest, other.largest), second);
    }

    return range;
}

PolarRange ToPolar(const TileRange& range) noexcept {
    return PolarRange{ToPolar(range.smallest), ToPolar(range.largest), ToPolar(range.second)};
}

TileRange ToCartesian(const PolarRange& range) noexcept {
    return TileRange{ToCartesian(range.smallest), ToCartesian(range.largest),
                     ToCartesian(range.second)};
}

// 타일이 움직이며 덮는 사각형에서 (offsetX, offsetY)만큼 떨어진 타일 가운데까지의 여유(타일)다.
// 양수면 안이다.
struct Sweep {
    Vector direction;
    float along = 0.0f;
    float across = 0.0f;
    float reach = 0.0f;
};

Sweep MakeSweep(const Vector& largest, float scaling) noexcept {
    const Vector velocity{largest.x * scaling, largest.y * scaling};
    const float squared = velocity.x * velocity.x + velocity.y * velocity.y;
    const float inverse = 1.0f / math::Sqrt(squared + 1.0e-8f);
    Sweep sweep;
    sweep.reach = squared * inverse;
    sweep.direction = Vector{velocity.x * inverse, velocity.y * inverse};
    sweep.across = (math::Abs(sweep.direction.x) + math::Abs(sweep.direction.y)) * SweepShrink;
    sweep.along = sweep.reach + sweep.across;
    return sweep;
}

float SweepMargin(const Sweep& sweep, int32 offsetX, int32 offsetY) noexcept {
    const float x = static_cast<float>(offsetX);
    const float y = static_cast<float>(offsetY);
    const float along = math::Abs(sweep.direction.x * x + sweep.direction.y * y);
    const float across = math::Abs(-sweep.direction.y * x + sweep.direction.x * y);
    return math::Min(sweep.along - along, sweep.across - across);
}

float EncodedClamp(float value) noexcept {
    return math::Clamp(value, -2.0f, 2.0f);
}

// 이 픽셀 자리의 멈춘 점이 이전 프레임에 있던 자리까지의 부호화 velocity다.
Vector CameraVelocity(const FlattenSource& source, int32 x, int32 y, float deviceZ) noexcept {
    const IntVec2 size = source.plan->velocitySize;
    const double clip[4] = {(x + 0.5) / size.x * 2.0 - 1.0, 1.0 - (y + 0.5) / size.y * 2.0,
                            static_cast<double>(deviceZ), 1.0};
    double previous[4] = {};
    for (int32 column = 0; column < 4; ++column) {
        for (int32 row = 0; row < 4; ++row) {
            previous[column] += clip[row] * source.clipToPrevClip.At(row, column);
        }
    }

    Vector velocity{EncodedClamp(static_cast<float>((previous[0] / previous[3] - clip[0]) * 0.5)),
                    EncodedClamp(static_cast<float>((clip[1] - previous[1] / previous[3]) * 0.5))};
    if (source.depthTransform.z == 0.0f) {
        velocity.x *= deviceZ;
        velocity.y *= deviceZ;
    }

    return velocity;
}

bool UniformTile(const TileRange& tile) noexcept {
    const float smallest = tile.smallest.x * tile.smallest.x + tile.smallest.y * tile.smallest.y;
    const float largest = tile.largest.x * tile.largest.x + tile.largest.y * tile.largest.y;
    return smallest > UniformRatio * largest;
}

uint32 SuggestClass(const FilterSource& source, const TileRange& tile) noexcept {
    const float reach = tile.largest.x * tile.largest.x + tile.largest.y * tile.largest.y;
    const float second = tile.second.x * tile.second.x + tile.second.y * tile.second.y;
    if (reach < MinLength * MinLength) {
        return 0;
    }

    if (second >= MinLength * MinLength) {
        return 4;
    }

    const float samples = static_cast<float>(source.plan->maxSampleCount);
    const bool halfRes = source.plan->halfResGather && reach > samples * samples;
    return (UniformTile(tile) ? 0u : 2u) + (halfRes ? 0u : 1u);
}

TileRange LoadBoundedTile(const FilterSource& source, int32 x, int32 y) noexcept {
    const IntVec2 count = source.plan->tileCount;
    return LoadTile(source.tiles, math::Clamp(x, 0, count.x - 1), math::Clamp(y, 0, count.y - 1));
}

Vector ClampPlace(const FilterSource& source, float x, float y) noexcept {
    const IntVec2 size = source.plan->colorSize;
    return Vector{math::Clamp(x, 0.5f, static_cast<float>(size.x) - 0.5f),
                  math::Clamp(y, 0.5f, static_cast<float>(size.y) - 0.5f)};
}

IntVec2 VelocityPixel(const FilterSource& source, const Vector& place) noexcept {
    const IntVec2 color = source.plan->colorSize;
    const IntVec2 size = source.plan->velocitySize;
    const float x = place.x / static_cast<float>(color.x) * static_cast<float>(size.x);
    const float y = place.y / static_cast<float>(color.y) * static_cast<float>(size.y);
    return IntVec2(static_cast<int32>(math::Clamp(x, 0.5f, static_cast<float>(size.x) - 0.5f)),
                   static_cast<int32>(math::Clamp(y, 0.5f, static_cast<float>(size.y) - 0.5f)));
}

FlatPixel LoadSurface(const FilterSource& source, const Vector& place) noexcept {
    const IntVec2 pixel = VelocityPixel(source, place);
    return LoadFlat(*source.flat, pixel.x, pixel.y);
}

struct Color {
    float value[4] = {};

    void Add(const Color& other, float weight) noexcept {
        for (uint32 channel = 0; channel < 4; ++channel) {
            value[channel] += other.value[channel] * weight;
        }
    }

    Color Divided(float weight) const noexcept {
        Color result;
        for (uint32 channel = 0; channel < 4; ++channel) {
            result.value[channel] = weight > 0.0f ? math::Max(value[channel] / weight, 0.0f) : 0.0f;
        }

        return result;
    }
};

// 색 사각형 안의 자리에서 bilinear로 읽는다(자리는 이미 가장자리 texel 중심 안이다).
Color SampleColor(const FilterSource& source, const Vector& place) noexcept {
    const float x = place.x - 0.5f;
    const float y = place.y - 0.5f;
    const IntVec2 size = source.plan->colorSize;
    const int32 left = static_cast<int32>(PlatformMath::Floor(x));
    const int32 top = static_cast<int32>(PlatformMath::Floor(y));
    const float mixX = x - static_cast<float>(left);
    const float mixY = y - static_cast<float>(top);
    Color result;
    for (int32 corner = 0; corner < 4; ++corner) {
        const int32 stepX = corner & 1;
        const int32 stepY = corner >> 1;
        const float weight = (stepX != 0 ? mixX : 1.0f - mixX) * (stepY != 0 ? mixY : 1.0f - mixY);
        const int32 texelX = source.rectMin.x + math::Min(left + stepX, size.x - 1);
        const int32 texelY = source.rectMin.y + math::Min(top + stepY, size.y - 1);
        for (uint32 channel = 0; channel < 4; ++channel) {
            result.value[channel] += source.color->At(texelX, texelY, channel) * weight;
        }
    }

    return result;
}

struct Gather {
    Vector place;
    Vector velocity;
    float jitter = 0.0f;
    int32 pairCount = 0;
};

struct Blurred {
    Color color;
    float center = 1.0f;
};

// 거울 표본 둘의 자리다. offsets는 걸음 단위의 거리다.
struct Pair {
    Vector places[2];
};

Pair MakePair(const FilterSource& source, const Gather& gather, float firstOffset,
              float otherOffset) noexcept {
    const float steps = static_cast<float>(gather.pairCount);
    const float first = firstOffset / steps;
    const float other = otherOffset / steps;
    Pair pair;
    pair.places[0] = ClampPlace(source, gather.place.x + first * gather.velocity.x,
                                gather.place.y + first * gather.velocity.y);
    pair.places[1] = ClampPlace(source, gather.place.x - other * gather.velocity.x,
                                gather.place.y - other * gather.velocity.y);
    return pair;
}

Blurred Average(const FilterSource& source, const Gather& gather) noexcept {
    Blurred result;
    result.center = 0.0f;
    const float weight = 0.5f / static_cast<float>(gather.pairCount);
    for (int32 index = 0; index < gather.pairCount; ++index) {
        const float offset = static_cast<float>(index) + 0.5f;
        const Pair pair = MakePair(source, gather, offset + gather.jitter, offset - gather.jitter);
        result.color.Add(SampleColor(source, pair.places[0]), weight);
        result.color.Add(SampleColor(source, pair.places[1]), weight);
    }

    return result;
}

float Spread(float reach, float offset, float pixelToSample) noexcept {
    return Saturate(pixelToSample * reach - math::Max(offset - 1.0f, 0.0f));
}

float Along(float angle, float blurAngle) noexcept {
    return Saturate(1.0f - math::Max(RelativeAngle(angle, blurAngle) - 0.1f, 0.0f) * 4.0f);
}

float FrontWeight(float centerDepth, float centerSpread, float sampleDepth,
                  float sampleSpread) noexcept {
    const float behind = sampleDepth - centerDepth;
    return Saturate(0.5f + behind) * centerSpread + Saturate(0.5f - behind) * sampleSpread;
}

void Mirror(float (&weights)[2], const FlatPixel (&surfaces)[2]) noexcept {
    const bool deeper = surfaces[0].depth > surfaces[1].depth;
    const bool shorter = surfaces[0].reach < surfaces[1].reach;
    if (deeper && shorter) {
        weights[0] = weights[1];
    } else if (!deeper && !shorter) {
        weights[1] = weights[0];
    }
}

float PixelToSample(const Gather& gather) noexcept {
    return static_cast<float>(gather.pairCount) / math::Max(gather.velocity.Length(), 1.0e-6f);
}

Blurred Weighted(const FilterSource& source, const Gather& gather) noexcept {
    const float pixelToSample = PixelToSample(gather);
    const FlatPixel center = LoadSurface(source, gather.place);
    const float perSample = 0.5f / static_cast<float>(gather.pairCount);
    Blurred result;
    float total = 0.0f;
    for (int32 index = 0; index < gather.pairCount; ++index) {
        const float offset = static_cast<float>(index) + 0.5f;
        const Pair pair = MakePair(source, gather, offset + gather.jitter, offset - gather.jitter);
        const FlatPixel surfaces[2] = {LoadSurface(source, pair.places[0]),
                                       LoadSurface(source, pair.places[1])};
        const float centerSpread = Spread(center.reach, offset, pixelToSample);
        float weights[2] = {};
        for (uint32 side = 0; side < 2; ++side) {
            weights[side] = FrontWeight(center.depth, centerSpread, surfaces[side].depth,
                                        Spread(surfaces[side].reach, offset, pixelToSample));
        }

        Mirror(weights, surfaces);
        for (uint32 side = 0; side < 2; ++side) {
            result.color.Add(SampleColor(source, pair.places[side]), weights[side] * perSample);
            total += weights[side];
        }
    }

    result.center = 1.0f - total * perSample;
    return result;
}

struct Direction {
    Color color;
    float colorWeight = 0.0f;
    Color holeColor;
    float holeWeight = 0.0f;
    float depth = 0.0f;
    float depthSquared = 0.0f;
    float depthWeight = 0.0f;
};

Direction GatherDirection(const FilterSource& source, const Gather& gather, const FlatPixel& center,
                          int32 directionIndex, float spacing) noexcept {
    const float pixelToSample = PixelToSample(gather);
    const float blurAngle = ToPolar(gather.velocity).angle;
    const float centerAlong = Along(center.angle, blurAngle);
    Direction direction;
    for (int32 index = directionIndex; index < gather.pairCount; index += 2) {
        const float base = static_cast<float>(index) + 0.5f;
        const float firstOffset = base + gather.jitter * spacing;
        const Pair pair = MakePair(source, gather, firstOffset, base - gather.jitter * spacing);
        const float frontOffset = static_cast<float>(directionIndex + index) + 0.5f;
        const FlatPixel surfaces[2] = {LoadSurface(source, pair.places[0]),
                                       LoadSurface(source, pair.places[1])};
        const float centerSpread = Spread(center.reach, frontOffset, pixelToSample) * centerAlong;
        float spread[2] = {};
        float front[2] = {};
        for (uint32 side = 0; side < 2; ++side) {
            const FlatPixel& surface = surfaces[side];
            const float along = Along(surface.angle, blurAngle);
            spread[side] = Spread(surface.reach, firstOffset, pixelToSample) * along;
            front[side] = FrontWeight(center.depth, centerSpread, surface.depth,
                                      Spread(surface.reach, frontOffset, pixelToSample) * along);
        }

        Mirror(front, surfaces);
        for (uint32 side = 0; side < 2; ++side) {
            const Color color = SampleColor(source, pair.places[side]);
            const float hole = Saturate(front[side] - spread[side]);
            const float depth = surfaces[side].depth - center.depth;
            direction.color.Add(color, spread[side]);
            direction.colorWeight += spread[side];
            direction.holeColor.Add(color, hole);
            direction.holeWeight += hole;
            direction.depth += front[side] * depth;
            direction.depthSquared += front[side] * depth * depth;
            direction.depthWeight += front[side];
        }
    }

    return direction;
}

float Opacity(const Direction& direction, float perSample) noexcept {
    return math::Min(Saturate(direction.colorWeight * perSample * 2.0f),
                     direction.depthWeight * perSample * 2.0f);
}

Blurred TwoDirections(const FilterSource& source, const Gather& gather,
                      const Vector& second) noexcept {
    const bool single = second.Length() < MinLength;
    const float spacing = single ? 1.0f : 2.0f;
    const FlatPixel center = LoadSurface(source, gather.place);
    Direction major = GatherDirection(source, gather, center, 0, spacing);
    Gather minorGather = gather;
    minorGather.velocity = single ? gather.velocity : second;
    Direction minor = GatherDirection(source, minorGather, center, 1, spacing);
    const Color hole = major.holeWeight > 0.0f ? major.holeColor.Divided(major.holeWeight)
                                               : minor.holeColor.Divided(minor.holeWeight);
    float translucency = 0.0f;
    {
        const float majorDepth = major.depthWeight > 0.0f ? major.depth / major.depthWeight : 0.0f;
        const float majorSquared =
            major.depthWeight > 0.0f ? major.depthSquared / major.depthWeight : 0.0f;
        const float minorDepth = minor.depthWeight > 0.0f ? minor.depth / minor.depthWeight : 0.0f;
        const float variance = math::Max(majorSquared - majorDepth * majorDepth, 0.0f);
        const float apart = variance + math::Square(minorDepth - majorDepth);
        translucency = apart > 0.0f ? Saturate(2.0f * variance / apart) : 0.0f;
    }

    float perSample = 1.0f / static_cast<float>(gather.pairCount);
    if (single) {
        major.color.Add(minor.color, 1.0f);
        major.colorWeight += minor.colorWeight;
        major.holeWeight += minor.holeWeight;
        minor.color = Color{};
        minor.colorWeight = 0.0f;
        minor.holeWeight = 0.0f;
        perSample *= 0.5f;
    }

    Color majorColor = major.color;
    majorColor.Add(hole, major.holeWeight);
    const float majorWeight = major.colorWeight + major.holeWeight;
    majorColor = majorColor.Divided(majorWeight);
    const float majorOpacity = Opacity(major, perSample);
    const float mix = majorWeight > 0.0f ? translucency : 1.0f;
    Color minorHole;
    minorHole.Add(majorColor, 1.0f - mix);
    minorHole.Add(hole, mix);
    Color minorColor = minor.color;
    minorColor.Add(minorHole, minor.holeWeight);
    minorColor = minorColor.Divided(minor.colorWeight + minor.holeWeight);
    const float minorOpacity = Opacity(minor, perSample) * (1.0f - translucency);

    Blurred result;
    result.center = Saturate(1.0f - majorOpacity) * Saturate(1.0f - minorOpacity);
    const float opacity = majorOpacity + minorOpacity;
    const float scaling = opacity > 0.0f ? (1.0f - result.center) / opacity : 0.0f;
    result.color.Add(majorColor, majorOpacity * scaling);
    result.color.Add(minorColor, minorOpacity * scaling);
    return result;
}

// 셰이더 Lighting/ScreenRayNoise.rsh다(float 연산 순서가 같다).
float Noise(float x, float y, uint32 frame) noexcept {
    x += static_cast<float>(frame) * (47.0f * 0.695f);
    y += static_cast<float>(frame) * (17.0f * 0.695f);
    const float inner = x * 0.06711056f + y * 0.00583715f;
    const float outer = 52.9829189f * (inner - PlatformMath::Floor(inner));
    return outer - PlatformMath::Floor(outer);
}

// LUT의 clamp bilinear 표본 두 칸이다.
Vector SampleLut(const Image& lut, double u, double v, uint32 first) noexcept {
    const IntVec2 size = lut.Size();
    const double px = math::Clamp(u * size.x - 0.5, 0.0, size.x - 1.0);
    const double py = math::Clamp(v * size.y - 0.5, 0.0, size.y - 1.0);
    const int32 x0 = static_cast<int32>(px);
    const int32 y0 = static_cast<int32>(py);
    const int32 x1 = math::Min(x0 + 1, size.x - 1);
    const int32 y1 = math::Min(y0 + 1, size.y - 1);
    const auto read = [&](uint32 channel) noexcept {
        const double top = math::Lerp(static_cast<double>(lut.At(x0, y0, channel)),
                                      static_cast<double>(lut.At(x1, y0, channel)), px - x0);
        const double bottom = math::Lerp(static_cast<double>(lut.At(x0, y1, channel)),
                                         static_cast<double>(lut.At(x1, y1, channel)), px - x0);
        return static_cast<float>(math::Lerp(top, bottom, py - y0));
    };
    return Vector{read(first), read(first + 1)};
}

// value가 정수에 아주 가까운가다.
bool NearTexelEdge(double value) noexcept {
    constexpr double Edge = 0.01;
    const double fraction = value - math::Floor(value);
    return fraction < Edge || fraction > 1.0 - Edge;
}

} // namespace

float Vector::Length() const noexcept {
    return math::Sqrt(x * x + y * y);
}

FlatPixel FlattenReference(const FlattenSource& source, int32 x, int32 y) noexcept {
    const render::MotionBlurPlan& plan = *source.plan;
    bool edge = false;
    if (source.lut != nullptr) {
        // 이 자리에 보이는 곧은 화면의 픽셀이다.
        const double u = (x + 0.5) / plan.velocitySize.x;
        const double v = (y + 0.5) / plan.velocitySize.y;
        const Vector offset = SampleLut(*source.lut, u, v, 2);
        const double straightX = (u + offset.x) * plan.velocitySize.x;
        const double straightY = (v + offset.y) * plan.velocitySize.y;
        edge = NearTexelEdge(straightX) || NearTexelEdge(straightY);
        x = math::Clamp(static_cast<int32>(math::Floor(straightX)), 0, plan.velocitySize.x - 1);
        y = math::Clamp(static_cast<int32>(math::Floor(straightY)), 0, plan.velocitySize.y - 1);
    }

    const auto texel = [&source, &plan](int32 texelX, int32 texelY) noexcept {
        return IntVec2(source.rectMin.x + math::Clamp(texelX, 0, plan.velocitySize.x - 1),
                       source.rectMin.y + math::Clamp(texelY, 0, plan.velocitySize.y - 1));
    };
    const auto depthAt = [&source, &texel](int32 texelX, int32 texelY) noexcept {
        const IntVec2 at = texel(texelX, texelY);
        return source.depth->At(at.x, at.y, 0);
    };
    // 가까운 쪽이 큰 device Z다. 같으면 뒤(오른쪽 아래)의 것이다.
    const float upper[2] = {depthAt(x - 1, y - 1), depthAt(x + 1, y - 1)};
    const float lower[2] = {depthAt(x - 1, y + 1), depthAt(x + 1, y + 1)};
    const bool isUpper = math::Max(upper[0], upper[1]) > math::Max(lower[0], lower[1]);
    const float* row = isUpper ? upper : lower;
    const int32 nearestX = row[0] > row[1] ? x - 1 : x + 1;
    const int32 nearestY = isUpper ? y - 1 : y + 1;
    const float deviceZ = depthAt(nearestX, nearestY);
    const IntVec2 at = texel(nearestX, nearestY);
    const Vector camera = CameraVelocity(source, x, y, deviceZ);
    Vector velocity{source.velocity->At(at.x, at.y, 0), source.velocity->At(at.x, at.y, 1)};
    if (velocity.x >= NotWritten) {
        velocity = camera;
    }

    if (!plan.cameraMotionBlur) {
        velocity.x -= camera.x;
        velocity.y -= camera.y;
    }

    if (source.lut != nullptr) {
        // 왜곡한 화면에서 두 끝 자리의 차이다.
        const double u = (x + 0.5) / plan.velocitySize.x;
        const double v = (y + 0.5) / plan.velocitySize.y;
        const Vector here = SampleLut(*source.lut, u, v, 0);
        const Vector there = SampleLut(*source.lut, u + velocity.x, v + velocity.y, 0);
        velocity.x += there.x - here.x;
        velocity.y += there.y - here.y;
    }

    const Polar polar =
        ToPolar(Vector{velocity.x * plan.velocityScale.x, velocity.y * plan.velocityScale.y});
    const Vec4& transform = source.depthTransform;
    const float depth =
        deviceZ * transform.x + transform.y + 1.0f / (deviceZ * transform.z - transform.w);
    return FlatPixel{math::Min(polar.reach, plan.velocityMax), polar.angle,
                     math::Min(depth, MaxDepth), edge};
}

FlatPixel LoadFlat(const Image& flat, int32 x, int32 y) noexcept {
    return FlatPixel{flat.At(x, y, 0), (flat.At(x, y, 1) - 0.5f) * (2.0f * math::Pi<float>),
                     flat.At(x, y, 2)};
}

TileRange LoadTile(const TileImages& tiles, int32 x, int32 y) noexcept {
    const float* range0 = tiles.range0->Texel(x, y);
    TileRange range;
    range.smallest = Vector{range0[0], range0[1]};
    range.largest = Vector{range0[2], range0[3]};
    if (tiles.range1 != nullptr) {
        const float* range1 = tiles.range1->Texel(x, y);
        range.second = Vector{range1[0], range1[1]};
    }

    return range;
}

TileRange ReduceReference(const Image& flat, const render::MotionBlurPlan& plan, int32 x,
                          int32 y) noexcept {
    PolarRange range;
    for (int32 index = 0; index < TileSide * TileSide; ++index) {
        const FlatPixel pixel =
            LoadFlat(flat, math::Min(x * TileSide + index % TileSide, plan.velocitySize.x - 1),
                     math::Min(y * TileSide + index / TileSide, plan.velocitySize.y - 1));
        PolarRange single;
        single.smallest = Polar{pixel.reach, pixel.angle};
        single.largest = single.smallest;
        range = index == 0 ? single : Reduce(range, single, plan.directions > 1);
    }

    return ToCartesian(range);
}

SpreadTile SpreadReference(const TileImages& tiles, const render::MotionBlurPlan& plan, int32 x,
                           int32 y) noexcept {
    const bool two = plan.directions > 1;
    SpreadTile result;
    PolarRange range = ToPolar(LoadTile(tiles, x, y));
    if (plan.scatter) {
        // 타일마다 사각형을 그린다: 가장 짧은 움직임이 이기고, 그 깊이 위에서 가장 긴 움직임이
        // 이긴다.
        const float width = static_cast<float>(plan.tileCount.x);
        const auto order = [&plan, width](const Vector& velocity) noexcept {
            return math::Clamp(velocity.Length() * plan.tileVelocityScale / width, MinScatterDepth,
                               MaxScatterDepth);
        };
        TileRange drawn;
        float depth = 1.0f;
        for (int32 pass = 0; pass < 2; ++pass) {
            for (int32 index = 0; index < plan.tileCount.x * plan.tileCount.y; ++index) {
                const int32 fromX = index % plan.tileCount.x;
                const int32 fromY = index / plan.tileCount.x;
                const TileRange from = LoadTile(tiles, fromX, fromY);
                const Sweep sweep = MakeSweep(from.largest, plan.tileVelocityScale);
                const bool still = sweep.reach * 16.0f <= MinLength;
                const bool self = fromX == x && fromY == y;
                const float margin = SweepMargin(sweep, x - fromX, y - fromY);
                result.edge |= !still && math::Abs(margin) < SweepEdge;
                if (still ? !self : margin <= 0.0f) {
                    continue;
                }

                const float place =
                    still ? MinScatterDepth : order(pass == 0 ? from.smallest : from.largest);
                if (pass == 0 && place < depth) {
                    drawn.smallest = from.smallest;
                    drawn.largest = from.largest;
                    depth = place;
                } else if (pass == 1 && place > depth) {
                    drawn.largest = from.largest;
                    depth = place;
                }
            }
        }

        range.smallest = ToPolar(drawn.smallest);
        range.largest = ToPolar(drawn.largest);
    }

    if (!plan.scatter || two) {
        const PolarRange center = range;
        constexpr int32 Reach = render::MotionBlurGatherTiles;
        for (int32 offsetX = -Reach; offsetX <= Reach; ++offsetX) {
            for (int32 offsetY = -Reach; offsetY <= Reach; ++offsetY) {
                const int32 fromX = x + offsetX;
                const int32 fromY = y + offsetY;
                if ((offsetX == 0 && offsetY == 0) || fromX < 0 || fromY < 0 ||
                    fromX >= plan.tileCount.x || fromY >= plan.tileCount.y) {
                    continue;
                }

                const TileRange from = LoadTile(tiles, fromX, fromY);
                const float margin =
                    SweepMargin(MakeSweep(from.largest, plan.tileVelocityScale), offsetX, offsetY);
                result.edge |= math::Abs(margin) < SweepEdge;
                if (margin > 0.0f) {
                    range = Reduce(range, ToPolar(from), two);
                }
            }
        }

        if (plan.scatter) {
            range.smallest = center.smallest;
            range.largest = center.largest;
        }
    }

    result.range = ToCartesian(range);
    return result;
}

uint32 TileClassReference(const FilterSource& source, int32 x, int32 y) noexcept {
    const float scaling = source.plan->colorTileToVelocityTile;
    const int32 middleX = static_cast<int32>((static_cast<float>(x) + 0.5f) * scaling);
    const int32 middleY = static_cast<int32>((static_cast<float>(y) + 0.5f) * scaling);
    uint32 highest = 0;
    for (int32 offsetY = -1; offsetY <= 1; ++offsetY) {
        for (int32 offsetX = -1; offsetX <= 1; ++offsetX) {
            highest =
                math::Max(highest, SuggestClass(source, LoadBoundedTile(source, middleX + offsetX,
                                                                        middleY + offsetY)));
        }
    }

    return highest;
}

void FilterReference(const FilterSource& source, int32 groupX, int32 groupY,
                     FilterGroup& out) noexcept {
    const render::MotionBlurPlan& plan = *source.plan;
    const uint32 tileClass = TileClassReference(source, groupX / 2, groupY / 2);
    const bool halfRes = tileClass == 0 || tileClass == 2;
    const int32 stride = halfRes ? 2 : 1;
    struct Request {
        Gather gather;
        Vector second;
    };
    Request requests[64];
    int32 sampleCount = 0;
    bool uniformGroup = true;
    for (int32 index = 0; index < 64; ++index) {
        const int32 x = groupX * 8 + index % 8;
        const int32 y = groupY * 8 + index / 8;
        if (x % stride != 0 || y % stride != 0) {
            continue;
        }

        const int32 noiseX = x / stride;
        const int32 noiseY = y / stride;
        const float placeX = static_cast<float>(noiseX + source.rectMin.x);
        const float placeY = static_cast<float>(noiseY + source.rectMin.y);
        const float noise[2] = {Noise(placeX, placeY, 0) - 0.5f, Noise(placeX, placeY, 1) - 0.5f};
        Request& request = requests[index];
        const float middle = halfRes ? 1.0f : 0.5f;
        request.gather.place =
            Vector{static_cast<float>(x) + middle, static_cast<float>(y) + middle};
        const IntVec2 pixel = VelocityPixel(source, request.gather.place);
        constexpr float Side = static_cast<float>(TileSide);
        const float tileX = (static_cast<float>(pixel.x) + 0.5f) / Side + noise[0] * 0.5f;
        const float tileY = (static_cast<float>(pixel.y) + 0.5f) / Side + noise[1] * 0.5f;
        const TileRange tile =
            LoadBoundedTile(source, static_cast<int32>(PlatformMath::Floor(tileX)),
                            static_cast<int32>(PlatformMath::Floor(tileY)));
        request.gather.velocity = tile.largest;
        request.gather.jitter = noise[0];
        request.second = tile.second;
        const int32 wanted =
            4 * static_cast<int32>(PlatformMath::Ceil(tile.largest.Length() / 4.0f));
        sampleCount = math::Max(sampleCount, math::Clamp(wanted, 4, plan.maxSampleCount));
        uniformGroup &= UniformTile(tile);
    }

    Blurred blurred[64];
    for (int32 index = 0; index < 64; ++index) {
        if (index % 8 % stride != 0 || index / 8 % stride != 0) {
            continue;
        }

        Request& request = requests[index];
        request.gather.pairCount = sampleCount / 2;
        if (request.gather.velocity.Length() < MinLength) {
            continue;
        }

        if (tileClass <= 1 || uniformGroup) {
            blurred[index] = Average(source, request.gather);
        } else if (tileClass == 4) {
            blurred[index] = TwoDirections(source, request.gather, request.second);
        } else {
            blurred[index] = Weighted(source, request.gather);
        }
    }

    for (int32 index = 0; index < 64; ++index) {
        const int32 x = groupX * 8 + index % 8;
        const int32 y = groupY * 8 + index / 8;
        const bool inside = x < plan.colorSize.x && y < plan.colorSize.y;
        const Blurred& from =
            blurred[index / 8 / stride * stride * 8 + index % 8 / stride * stride];
        for (uint32 channel = 0; channel < 4; ++channel) {
            const float center =
                inside ? source.color->At(x + source.rectMin.x, y + source.rectMin.y, channel)
                       : 0.0f;
            float value = inside ? center * from.center + from.color.value[channel] : 0.0f;
            if (inside && channel == 3 && source.propagateAlpha) {
                value = value > 0.995f ? 1.0f : value < 0.005f ? 0.0f : value;
            }

            out.pixels[index][channel] = value;
        }
    }
}

} // namespace sandbox::motion_blur_test
