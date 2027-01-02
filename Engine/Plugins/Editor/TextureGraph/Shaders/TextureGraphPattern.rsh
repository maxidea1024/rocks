// 칸마다 다른 값을 쓰는 생성 노드다(Docs/Design/TextureGraph.ko.md 5.2절).
#pragma once

#include "/Engine/Private/TextureGraph/TextureGraphInputs.rsh"

// 계산 번호다. C++ TextureShaderKernel의 Pattern 묶음과 같은 순서다.
#define PATTERN_TILES 0u
#define PATTERN_CELLS 1u

static const uint ScaleSalt = 0x1F123BB5u;
static const uint RotationSalt = 0x2C9277B5u;
static const uint OffsetXSalt = 0x3D4D51CBu;
static const uint OffsetYSalt = 0x4B7A70E9u;
static const uint ValueSalt = 0x5BD1E995u;
static const float MinTileScale = 1.0e-4;
// 타일의 가장자리에 꼭 놓인 화소가 반올림 오차로 갈리지 않게 하는 여유다.
static const float TileEdge = 1.0e-5;
static const float PatternFullTurn = 6.28318530718;

uint WrapCell(int cell, uint count) {
    const int wrapped = cell - int(floor(float(cell) / float(count))) * int(count);
    return uint(wrapped);
}

struct TileSettings {
    uint2 counts;
    uint seed;
    int reach;
    float scale;
    float scaleRandom;
    float rotation;
    float rotationRandom;
    float offsetRandom;
    float valueRandom;
    float rowOffset;
    // 칸 하나의 높이/폭이다.
    float cellAspect;
};

// 겹친 타일은 밝은 쪽이 이긴다.
struct TileSample {
    float4 color;
    float brightness;
    float random;
};

void AddTile(TileSettings settings, float2 at, int2 cell, inout TileSample result) {
    const uint x = WrapCell(cell.x, settings.counts.x);
    const uint y = WrapCell(cell.y, settings.counts.y);
    const float scale =
        settings.scale * (1.0 - settings.scaleRandom * HashToUnit(HashCell(x, y, settings.seed ^ ScaleSalt)));
    if (scale >= MinTileScale) {
        const float2 shift = float2(HashToUnit(HashCell(x, y, settings.seed ^ OffsetXSalt)),
                                    HashToUnit(HashCell(x, y, settings.seed ^ OffsetYSalt))) -
                             0.5;
        const float2 center = float2(cell) + 0.5 + shift * settings.offsetRandom;
        const float angle = settings.rotation + HashToUnit(HashCell(x, y, settings.seed ^ RotationSalt)) *
                                                    settings.rotationRandom * PatternFullTurn;
        const float2 offset = (at - center) * float2(1.0, settings.cellAspect);
        const float cosine = cos(angle);
        const float sine = sin(angle);
        const float2 uv = float2((offset.x * cosine + offset.y * sine) / scale,
                                 (offset.y * cosine - offset.x * sine) / (scale * settings.cellAspect)) +
                          0.5;
        if (all(uv >= -TileEdge) && all(uv < 1.0 - TileEdge)) {
            const float value = 1.0 - settings.valueRandom * HashToUnit(HashCell(x, y, settings.seed ^ ValueSalt));
            const float4 color = SampleInput0(uv);
            const float brightness = Luminance(color) * value;
            if (brightness > result.brightness) {
                result.brightness = brightness;
                result.color = float4(color.rgb * value, 1.0);
                result.random = HashToUnit(HashCell(x, y, settings.seed));
            }
        }
    }
}

// words0은 (가로 수, 세로 수, seed, 찾는 거리 | 결과 번호 << 16)이고, 나머지는 TileSettings 순서다.
float4 ShadeTiles(float2 uv) {
    TileSettings settings;
    settings.counts = Node.words0.xy;
    settings.seed = Node.words0.z;
    settings.reach = int(Node.words0.w & 0xFFFFu);
    settings.scale = asfloat(Node.words1.x);
    settings.scaleRandom = asfloat(Node.words1.y);
    settings.rotation = asfloat(Node.words1.z);
    settings.rotationRandom = asfloat(Node.words1.w);
    settings.offsetRandom = asfloat(Node.words2.x);
    settings.valueRandom = asfloat(Node.words2.y);
    settings.rowOffset = asfloat(Node.words2.z);
    settings.cellAspect = asfloat(Node.words2.w);
    TileSample result;
    result.color = float4(0.0, 0.0, 0.0, 1.0);
    result.brightness = 0.0;
    result.random = 0.0;
    const float cellY = uv.y * float(settings.counts.y);
    const int baseRow = int(floor(cellY));
    [loop] for (int row = baseRow - settings.reach; row <= baseRow + settings.reach; ++row) {
        const float shift = (WrapCell(row, settings.counts.y) & 1u) != 0u ? settings.rowOffset : 0.0;
        const float cellX = uv.x * float(settings.counts.x) + shift;
        const int baseColumn = int(floor(cellX));
        [loop] for (int column = baseColumn - settings.reach; column <= baseColumn + settings.reach; ++column) {
            AddTile(settings, float2(cellX, cellY), int2(column, row), result);
        }
    }

    return (Node.words0.w >> 16u) != 0u ? GrayColor(result.random) : result.color;
}

float2 CellPoint(int2 cell) {
    const uint x = WrapCell(cell.x, Node.words0.x);
    const uint y = WrapCell(cell.y, Node.words0.y);
    const float2 offset = float2(HashToUnit(HashCell(x, y, Node.words0.z ^ OffsetXSalt)),
                                 HashToUnit(HashCell(x, y, Node.words0.z ^ OffsetYSalt))) -
                          0.5;
    return float2(cell) + 0.5 + offset * asfloat(Node.words1.x);
}

// words0은 (가로 수, 세로 수, seed, 결과 번호), words1.x는 점이 흩어지는 정도다.
float4 ShadeCells(float2 uv) {
    const float2 at = uv * float2(Node.words0.xy);
    const int2 base = int2(floor(at));
    float nearest = 1.0e30;
    int2 nearestCell = base;
    float2 toNearest = float2(0.0, 0.0);
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const int2 cell = base + int2(x, y);
            const float2 offset = CellPoint(cell) - at;
            const float squared = dot(offset, offset);
            if (squared < nearest) {
                nearest = squared;
                nearestCell = cell;
                toNearest = offset;
            }
        }
    }

    if (Node.words0.w == 0u) {
        return GrayColor(saturate(sqrt(nearest)));
    }

    if (Node.words0.w == 2u) {
        return GrayColor(HashToUnit(HashCell(WrapCell(nearestCell.x, Node.words0.x),
                                             WrapCell(nearestCell.y, Node.words0.y), Node.words0.z)));
    }

    // 가장 가까운 점의 둘레 두 칸까지 봐야 경계까지의 거리가 정확하다.
    float edge = 1.0e30;
    [loop] for (int row = -2; row <= 2; ++row) {
        [loop] for (int column = -2; column <= 2; ++column) {
            const float2 toOther = CellPoint(nearestCell + int2(column, row)) - at;
            const float2 across = toOther - toNearest;
            const float distance = length(across);
            if ((row != 0 || column != 0) && distance > 1.0e-8) {
                edge = min(edge, dot((toNearest + toOther) * 0.5, across) / distance);
            }
        }
    }

    return GrayColor(saturate(edge * 2.0));
}

float4 ShadePattern(uint kernel, uint2 at) {
    const float2 uv = (float2(at) + 0.5) / float2(Node.pass.xy);
    return kernel == PATTERN_TILES ? ShadeTiles(uv) : ShadeCells(uv);
}
