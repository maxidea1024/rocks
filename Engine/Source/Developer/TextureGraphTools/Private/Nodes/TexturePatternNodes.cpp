#include "TextureCellHash.h"
#include "TextureNodeKernels.h"
#include "TexturePixels.h"

#include <Base/NumericLimits.h>

// 칸마다 다른 값을 쓰는 생성 노드다(Docs/Design/TextureGraph.ko.md 5.2절).
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;

// 난수마다 다른 순서를 쓰게 하는 seed의 차다.
constexpr uint32 ScaleSalt = 0x1F123BB5u;
constexpr uint32 RotationSalt = 0x2C9277B5u;
constexpr uint32 OffsetXSalt = 0x3D4D51CBu;
constexpr uint32 OffsetYSalt = 0x4B7A70E9u;
constexpr uint32 ValueSalt = 0x5BD1E995u;
// 이보다 작은 타일은 그리지 않는다.
constexpr float MinTileScale = 1.0e-4f;

struct TileSettings {
    uint32 columns;
    uint32 rows;
    float scale;
    float scaleRandom;
    float rotation;
    float rotationRandom;
    float offsetRandom;
    float valueRandom;
    float rowOffset;
    uint32 seed;
    // 화소가 속한 칸에서 타일을 찾는 거리(칸 수)다.
    int32 reach;
    // 칸 하나의 높이/폭이다. 회전이 타일의 모양을 비틀지 않게 한다.
    float cellAspect;
};

// 화소 하나의 결과다. 겹친 타일은 밝은 쪽이 이긴다.
struct TileSample {
    LinearColor color{0.0f, 0.0f, 0.0f, 1.0f};
    float brightness = 0.0f;
    float random = 0.0f;
};

uint32 WrapCell(int64 cell, uint32 count) noexcept {
    const int64 wrapped = cell % static_cast<int64>(count);
    return static_cast<uint32>(wrapped < 0 ? wrapped + count : wrapped);
}

void AddTile(const TextureImage& pattern, const TileSettings& settings, float cellX, float cellY,
             int64 column, int64 row, TileSample& out) noexcept {
    const uint32 x = WrapCell(column, settings.columns);
    const uint32 y = WrapCell(row, settings.rows);
    const auto random = [&](uint32 salt) noexcept {
        return HashToUnit(HashTextureCell(x, y, settings.seed ^ salt));
    };
    const float scale = settings.scale * (1.0f - settings.scaleRandom * random(ScaleSalt));
    if (scale < MinTileScale) {
        return;
    }

    const float centerX =
        static_cast<float>(column) + 0.5f + (random(OffsetXSalt) - 0.5f) * settings.offsetRandom;
    const float centerY =
        static_cast<float>(row) + 0.5f + (random(OffsetYSalt) - 0.5f) * settings.offsetRandom;
    const float angle =
        settings.rotation + random(RotationSalt) * settings.rotationRandom * math::TwoPi<float>;
    const float dx = cellX - centerX;
    const float dy = (cellY - centerY) * settings.cellAspect;
    const float cosine = PlatformMath::Cos(angle);
    const float sine = PlatformMath::Sin(angle);
    const float u = (dx * cosine + dy * sine) / scale + 0.5f;
    const float v = (dy * cosine - dx * sine) / (scale * settings.cellAspect) + 0.5f;
    if (!(u >= 0.0f && u < 1.0f && v >= 0.0f && v < 1.0f)) {
        return;
    }

    const float value = 1.0f - settings.valueRandom * random(ValueSalt);
    const LinearColor color = SampleTextureWrapped(pattern, u, v);
    const float brightness = color.Luminance() * value;
    if (brightness > out.brightness) {
        out.brightness = brightness;
        out.color = LinearColor(color.r * value, color.g * value, color.b * value, 1.0f);
        out.random = random(0);
    }
}

TileSample SampleTiles(const TextureImage& pattern, const TileSettings& settings, float u,
                       float v) noexcept {
    TileSample sample;
    const float cellY = v * static_cast<float>(settings.rows);
    const auto baseRow = static_cast<int64>(PlatformMath::Floor(cellY));
    for (int64 row = baseRow - settings.reach; row <= baseRow + settings.reach; ++row) {
        // 줄마다 밀린 거리다. 반복해도 같게 감은 줄 번호로 정한다.
        const float shift = (WrapCell(row, settings.rows) & 1u) != 0 ? settings.rowOffset : 0.0f;
        const float cellX = u * static_cast<float>(settings.columns) + shift;
        const auto baseColumn = static_cast<int64>(PlatformMath::Floor(cellX));
        for (int64 column = baseColumn - settings.reach; column <= baseColumn + settings.reach;
             ++column) {
            AddTile(pattern, settings, cellX, cellY, column, row, sample);
        }
    }

    return sample;
}

struct CellSample {
    float distance = 0.0f;
    // 이웃 칸과의 경계까지의 거리다.
    float edge = 0.0f;
    uint32 id = 0;
};

struct CellSettings {
    uint32 columns;
    uint32 rows;
    float jitter;
    uint32 seed;
};

Vec2 CellPoint(const CellSettings& settings, int64 column, int64 row) noexcept {
    const uint32 x = WrapCell(column, settings.columns);
    const uint32 y = WrapCell(row, settings.rows);
    const float offsetX = HashToUnit(HashTextureCell(x, y, settings.seed ^ OffsetXSalt)) - 0.5f;
    const float offsetY = HashToUnit(HashTextureCell(x, y, settings.seed ^ OffsetYSalt)) - 0.5f;
    return Vec2(static_cast<float>(column) + 0.5f + offsetX * settings.jitter,
                static_cast<float>(row) + 0.5f + offsetY * settings.jitter);
}

CellSample SampleCells(const CellSettings& settings, float u, float v) noexcept {
    // 경계까지의 거리는 가장 가까운 점의 둘레 두 칸까지 봐야 정확하다.
    constexpr int64 Reach = 2;
    const Vec2 point(u * static_cast<float>(settings.columns),
                     v * static_cast<float>(settings.rows));
    const auto baseColumn = static_cast<int64>(PlatformMath::Floor(point.x));
    const auto baseRow = static_cast<int64>(PlatformMath::Floor(point.y));
    float nearest = NumericLimits<float>::Max();
    int64 nearestColumn = 0;
    int64 nearestRow = 0;
    Vec2 toNearest;
    for (int64 row = baseRow - 1; row <= baseRow + 1; ++row) {
        for (int64 column = baseColumn - 1; column <= baseColumn + 1; ++column) {
            const Vec2 offset = CellPoint(settings, column, row) - point;
            if (offset.LengthSquared() < nearest) {
                nearest = offset.LengthSquared();
                nearestColumn = column;
                nearestRow = row;
                toNearest = offset;
            }
        }
    }

    float edge = NumericLimits<float>::Max();
    for (int64 row = nearestRow - Reach; row <= nearestRow + Reach; ++row) {
        for (int64 column = nearestColumn - Reach; column <= nearestColumn + Reach; ++column) {
            if (row == nearestRow && column == nearestColumn) {
                continue;
            }

            // 두 점의 수직이등분선까지의 거리다.
            const Vec2 toOther = CellPoint(settings, column, row) - point;
            const Vec2 across = toOther - toNearest;
            const float length = PlatformMath::Sqrt(across.LengthSquared());
            if (length > math::SmallNumber<float>) {
                edge = math::Min(edge, Dot((toNearest + toOther) * 0.5f, across) / length);
            }
        }
    }

    CellSample sample;
    sample.distance = PlatformMath::Sqrt(nearest);
    sample.edge = edge;
    sample.id = HashTextureCell(WrapCell(nearestColumn, settings.columns),
                                WrapCell(nearestRow, settings.rows), settings.seed);
    return sample;
}

} // namespace

Result<void> RunTextureTileSamplerNode(const TextureNodeCall& call,
                                       TextureNodeResults results) noexcept {
    constexpr float HalfDiagonal = 0.70710678f;
    const TextureImage& pattern = *call.images[0];
    TileSettings settings{.columns = call.Count(1),
                          .rows = call.Count(2),
                          .scale = math::Clamp(call.Float(3), 0.0f, 2.0f),
                          .scaleRandom = Saturate(call.Float(4)),
                          .rotation = math::DegreesToRadians(call.Float(5)),
                          .rotationRandom = Saturate(call.Float(6)),
                          .offsetRandom = Saturate(call.Float(7)),
                          .valueRandom = Saturate(call.Float(8)),
                          .rowOffset = call.Float(9),
                          .seed = static_cast<uint32>(call.values[10].integer),
                          .reach = 0,
                          .cellAspect = 1.0f};
    settings.cellAspect = static_cast<float>(call.height) * static_cast<float>(settings.columns) /
                          (static_cast<float>(call.width) * static_cast<float>(settings.rows));
    // 돌린 타일의 모서리가 닿는 칸까지 본다. 납작한 칸은 긴 변이 이웃 칸을 더 많이 덮는다.
    constexpr float MaxReach = 4.0f;
    const float stretch = math::Max(settings.cellAspect, 1.0f / settings.cellAspect);
    const float extent =
        settings.scale * HalfDiagonal *
            (settings.rotation == 0.0f && settings.rotationRandom == 0.0f ? 1.0f : stretch) +
        settings.offsetRandom * 0.5f - 0.5f;
    settings.reach = static_cast<int32>(PlatformMath::Ceil(math::Clamp(extent, 0.0f, MaxReach)));
    auto colors = ShadeTextureUv(call, results[0], [&](float u, float v) noexcept {
        return SampleTiles(pattern, settings, u, v).color;
    });
    if (!colors) {
        return colors;
    }

    return ShadeTextureUv(call, results[1], [&](float u, float v) noexcept {
        return GrayColor(SampleTiles(pattern, settings, u, v).random);
    });
}

Result<void> RunTextureCellsNode(const TextureNodeCall& call, TextureNodeResults results) noexcept {
    const uint32 scale = call.Count(0);
    const float rows = static_cast<float>(scale) * static_cast<float>(call.height) /
                       static_cast<float>(call.width);
    const CellSettings settings{.columns = scale,
                                .rows =
                                    static_cast<uint32>(math::Max(PlatformMath::Round(rows), 1.0f)),
                                .jitter = Saturate(call.Float(1)),
                                .seed = static_cast<uint32>(call.values[2].integer)};
    auto distances = ShadeTextureUv(call, results[0], [&](float u, float v) noexcept {
        return GrayColor(Saturate(SampleCells(settings, u, v).distance));
    });
    if (!distances) {
        return distances;
    }

    // 칸 가운데의 거리가 약 0.5라 두 배로 늘린다.
    auto edges = ShadeTextureUv(call, results[1], [&](float u, float v) noexcept {
        return GrayColor(Saturate(SampleCells(settings, u, v).edge * 2.0f));
    });
    if (!edges) {
        return edges;
    }

    return ShadeTextureUv(call, results[2], [&](float u, float v) noexcept {
        return GrayColor(HashToUnit(SampleCells(settings, u, v).id));
    });
}

} // namespace rocks::texturegraph
