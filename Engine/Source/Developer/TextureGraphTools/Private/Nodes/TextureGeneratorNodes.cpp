#include "TextureCellHash.h"
#include "TextureNodeKernels.h"
#include "TexturePixels.h"

#include <Base/NumericLimits.h>
#include <TextureGraphTools/TextureNodeOptions.h>

// 생성 노드의 계산이다(Docs/Design/TextureGraph.ko.md 5.2절).
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;

// 0으로 나누지 않게 하는 가장 작은 반지름이다.
constexpr float MinHalfSize = 1.0e-6f;
// 옥타브의 칸 수 상한이다. 텍스처 상한보다 훨씬 촘촘한 옥타브는 더해도 보이지 않는다.
constexpr uint64 MaxNoiseCells = 65536;
// 2차원 Perlin 노이즈의 최댓값(반지름 1인 기울기 — sqrt(1/2))을 1로 만드는 배율이다.
constexpr float PerlinToUnit = 1.41421356f;

float FadeCurve(float t) noexcept {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// 칸 하나를 반복하는 격자의 자리다.
struct NoiseCell {
    uint32 x0;
    uint32 y0;
    uint32 x1;
    uint32 y1;
    float fractionX;
    float fractionY;
};

NoiseCell LocateCell(float u, float v, uint32 cellsX, uint32 cellsY) noexcept {
    const float x = WrapUnit(u) * static_cast<float>(cellsX);
    const float y = WrapUnit(v) * static_cast<float>(cellsY);
    const float floorX = PlatformMath::Floor(x);
    const float floorY = PlatformMath::Floor(y);
    const uint32 x0 = static_cast<uint32>(floorX) % cellsX;
    const uint32 y0 = static_cast<uint32>(floorY) % cellsY;
    return {x0, y0, (x0 + 1) % cellsX, (y0 + 1) % cellsY, x - floorX, y - floorY};
}

// 격자점의 기울기와 (dx, dy)의 내적이다.
float GradientDot(uint32 hash, float dx, float dy) noexcept {
    const float angle = HashToUnit(hash) * math::TwoPi<float>;
    return PlatformMath::Cos(angle) * dx + PlatformMath::Sin(angle) * dy;
}

float PerlinNoiseAt(const NoiseCell& cell, uint32 seed) noexcept {
    const float fx = cell.fractionX;
    const float fy = cell.fractionY;
    const float a = GradientDot(HashTextureCell(cell.x0, cell.y0, seed), fx, fy);
    const float b = GradientDot(HashTextureCell(cell.x1, cell.y0, seed), fx - 1.0f, fy);
    const float c = GradientDot(HashTextureCell(cell.x0, cell.y1, seed), fx, fy - 1.0f);
    const float d = GradientDot(HashTextureCell(cell.x1, cell.y1, seed), fx - 1.0f, fy - 1.0f);
    const float fadeX = FadeCurve(fx);
    const float value = math::Lerp(math::Lerp(a, b, fadeX), math::Lerp(c, d, fadeX), FadeCurve(fy));
    return value * PerlinToUnit * 0.5f + 0.5f;
}

float ValueNoiseAt(const NoiseCell& cell, uint32 seed) noexcept {
    const float a = HashToUnit(HashTextureCell(cell.x0, cell.y0, seed));
    const float b = HashToUnit(HashTextureCell(cell.x1, cell.y0, seed));
    const float c = HashToUnit(HashTextureCell(cell.x0, cell.y1, seed));
    const float d = HashToUnit(HashTextureCell(cell.x1, cell.y1, seed));
    const float fadeX = FadeCurve(cell.fractionX);
    return math::Lerp(math::Lerp(a, b, fadeX), math::Lerp(c, d, fadeX), FadeCurve(cell.fractionY));
}

float WorleyNoiseAt(const NoiseCell& cell, uint32 cellsX, uint32 cellsY, uint32 seed) noexcept {
    // 점의 가로와 세로 자리를 다른 난수로 정한다.
    constexpr uint32 VerticalSeed = 0x5BD1E995u;
    float nearest = NumericLimits<float>::Max();
    for (int32 dy = -1; dy <= 1; ++dy) {
        for (int32 dx = -1; dx <= 1; ++dx) {
            const uint32 x = (cell.x0 + cellsX + static_cast<uint32>(dx)) % cellsX;
            const uint32 y = (cell.y0 + cellsY + static_cast<uint32>(dy)) % cellsY;
            const float pointX =
                static_cast<float>(dx) + HashToUnit(HashTextureCell(x, y, seed)) - cell.fractionX;
            const float pointY = static_cast<float>(dy) +
                                 HashToUnit(HashTextureCell(x, y, seed ^ VerticalSeed)) -
                                 cell.fractionY;
            nearest = math::Min(nearest, pointX * pointX + pointY * pointY);
        }
    }

    return PlatformMath::Sqrt(nearest);
}

struct NoiseSettings {
    TextureNoiseKind kind;
    uint32 cellsX;
    uint32 cellsY;
    uint32 octaves;
    uint32 lacunarity;
    float persistence;
    uint32 seed;
};

float FractalNoiseAt(const NoiseSettings& settings, float u, float v) noexcept {
    float sum = 0.0f;
    float total = 0.0f;
    float amplitude = 1.0f;
    uint64 cellsX = settings.cellsX;
    uint64 cellsY = settings.cellsY;
    for (uint32 octave = 0; octave < settings.octaves; ++octave) {
        if (cellsX > MaxNoiseCells || cellsY > MaxNoiseCells) {
            break;
        }

        const auto columns = static_cast<uint32>(cellsX);
        const auto rows = static_cast<uint32>(cellsY);
        const NoiseCell cell = LocateCell(u, v, columns, rows);
        const uint32 seed = settings.seed + octave;
        const float value = settings.kind == TextureNoiseKind::Worley
                                ? WorleyNoiseAt(cell, columns, rows, seed)
                            : settings.kind == TextureNoiseKind::Value ? ValueNoiseAt(cell, seed)
                                                                       : PerlinNoiseAt(cell, seed);
        sum += value * amplitude;
        total += amplitude;
        amplitude *= settings.persistence;
        cellsX *= settings.lacunarity;
        cellsY *= settings.lacunarity;
    }

    return total > 0.0f ? Saturate(sum / total) : 0.0f;
}

// 가운데가 원점이고 반지름이 1인 좌표에서 모양 가장자리까지의 부호 거리다(안쪽이 음수).
float ShapeDistance(TextureShapeKind kind, Vec2 point, Vec2 half, uint32 sides,
                    float thickness) noexcept {
    const float scale = math::Min(half.x, half.y);
    const Vec2 unit(point.x / half.x, point.y / half.y);
    const float radius = PlatformMath::Sqrt(unit.LengthSquared());
    switch (kind) {
    case TextureShapeKind::Rectangle: {
        const float dx = math::Abs(point.x) - half.x;
        const float dy = math::Abs(point.y) - half.y;
        const Vec2 outside(math::Max(dx, 0.0f), math::Max(dy, 0.0f));
        return PlatformMath::Sqrt(outside.LengthSquared()) + math::Min(math::Max(dx, dy), 0.0f);
    }
    case TextureShapeKind::Polygon: {
        // 꼭짓점 하나가 위를 향한다. 가장 가까운 변의 가운데 방향으로 잰다.
        const float sector = math::TwoPi<float> / static_cast<float>(sides);
        const float angle = PlatformMath::Atan2(unit.x, -unit.y);
        const float nearestEdge = (PlatformMath::Floor(angle / sector) + 0.5f) * sector;
        const float apothem = PlatformMath::Cos(sector * 0.5f);
        return (PlatformMath::Cos(angle - nearestEdge) * radius - apothem) * scale;
    }
    case TextureShapeKind::Ring: {
        const float middle = 1.0f - thickness * 0.5f;
        return (math::Abs(radius - middle) - thickness * 0.5f) * scale;
    }
    default:
        return (radius - 1.0f) * scale;
    }
}

} // namespace

Result<void> RunTextureNoiseNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    constexpr uint32 MaxOctaves = 10;
    const uint32 scale = call.Count(1);
    // 정사각형이 아닌 그림에서도 칸이 정사각형에 가깝고 양쪽 끝이 이어진다.
    const float rows = static_cast<float>(scale) * static_cast<float>(call.height) /
                       static_cast<float>(call.width);
    const NoiseSettings settings{
        .kind = call.Choice<TextureNoiseKind>(0),
        .cellsX = scale,
        .cellsY = static_cast<uint32>(math::Max(PlatformMath::Round(rows), 1.0f)),
        .octaves = math::Min(call.Count(2), MaxOctaves),
        .lacunarity = call.Count(3),
        .persistence = call.Float(4),
        .seed = static_cast<uint32>(call.values[5].integer)};
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        return GrayColor(FractalNoiseAt(settings, u, v));
    });
}

Result<void> RunTextureShapeNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const auto kind = call.Choice<TextureShapeKind>(0);
    const Vec2 center = call.Vector(1);
    const Vec2 size = call.Vector(2);
    const Vec2 half(math::Max(size.x * 0.5f, MinHalfSize), math::Max(size.y * 0.5f, MinHalfSize));
    const float angle = math::DegreesToRadians(call.Float(3));
    const float cosine = PlatformMath::Cos(angle);
    const float sine = PlatformMath::Sin(angle);
    // 가장자리는 적어도 한 화소에 걸쳐 바뀐다.
    const float softness = math::Max(call.Float(4), 1.0f / static_cast<float>(call.width));
    const uint32 sides = math::Max(call.Count(5), 3u);
    const float thickness = Saturate(call.Float(6));
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        const Vec2 offset(u - center.x, v - center.y);
        const Vec2 point(offset.x * cosine + offset.y * sine, offset.y * cosine - offset.x * sine);
        const float distance = ShapeDistance(kind, point, half, sides, thickness);
        return GrayColor(Saturate(0.5f - distance / softness));
    });
}

Result<void> RunTextureGradientNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const auto kind = call.Choice<TextureGradientKind>(0);
    const Vec2 center = call.Vector(1);
    const auto repeat = static_cast<float>(call.Count(2));
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        switch (kind) {
        case TextureGradientKind::Vertical:
            return GrayColor(WrapUnit(v * repeat));
        case TextureGradientKind::Radial: {
            // 그림 가운데에서 가장자리까지가 1이다. 그 밖은 검정이다.
            const Vec2 offset(u - center.x, v - center.y);
            const float distance = PlatformMath::Sqrt(offset.LengthSquared()) * 2.0f;
            return GrayColor(distance < 1.0f ? 1.0f - WrapUnit(distance * repeat) : 0.0f);
        }
        case TextureGradientKind::Angular: {
            const float turn = PlatformMath::Atan2(v - center.y, u - center.x) / math::TwoPi<float>;
            return GrayColor(WrapUnit(turn * repeat));
        }
        default:
            return GrayColor(WrapUnit(u * repeat));
        }
    });
}

Result<void> RunTextureCheckerNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const auto columns = static_cast<float>(call.Count(0));
    const auto rows = static_cast<float>(call.Count(1));
    const LinearColor colors[] = {call.Color(2), call.Color(3)};
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        return colors[(static_cast<uint32>(u * columns) + static_cast<uint32>(v * rows)) & 1u];
    });
}

Result<void> RunTextureBricksNode(const TextureNodeCall& call,
                                  TextureNodeResults results) noexcept {
    const uint32 columnCount = call.Count(0);
    const auto columns = static_cast<float>(columnCount);
    const auto rows = static_cast<float>(call.Count(1));
    const float rowOffset = call.Float(2);
    const float halfMortar = call.Float(3) * 0.5f;
    const float bevel = math::Max(call.Float(4), 1.0f / static_cast<float>(call.width));
    const auto seed = static_cast<uint32>(call.values[5].integer);
    // 길이는 모두 그림 폭에 대한 비율이다.
    const float aspect = static_cast<float>(call.height) / static_cast<float>(call.width);
    const auto brickAt = [&](float u, float v, uint32& id) noexcept {
        const float y = v * rows;
        const auto row = static_cast<uint32>(y);
        const float x = u * columns + ((row & 1u) != 0 ? rowOffset : 0.0f);
        const float column = PlatformMath::Floor(x);
        id = HashTextureCell(static_cast<uint32>(column) % columnCount, row, seed);
        const float insideX = x - column;
        const float insideY = y - static_cast<float>(row);
        const float edgeX = math::Min(insideX, 1.0f - insideX) / columns;
        const float edgeY = math::Min(insideY, 1.0f - insideY) / rows * aspect;
        return Saturate((math::Min(edgeX, edgeY) - halfMortar) / bevel);
    };
    auto mask = ShadeTextureUv(call, results[0], [&](float u, float v) noexcept {
        uint32 id = 0;
        return GrayColor(brickAt(u, v, id));
    });
    if (!mask) {
        return mask;
    }

    return ShadeTextureUv(call, results[1], [&](float u, float v) noexcept {
        uint32 id = 0;
        (void)brickAt(u, v, id);
        return GrayColor(HashToUnit(id));
    });
}

} // namespace rocks::texturegraph
