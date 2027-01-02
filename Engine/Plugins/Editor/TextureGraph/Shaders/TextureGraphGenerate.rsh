// 그림을 만드는 노드다(Docs/Design/TextureGraph.ko.md 5.2절).
#pragma once

#include "/Engine/Private/TextureGraph/TextureGraphInputs.rsh"

// 계산 번호다. C++ TextureShaderKernel의 Generate 묶음과 같은 순서다.
#define GENERATE_NOISE 0u
#define GENERATE_SHAPE 1u
#define GENERATE_GRADIENT 2u
#define GENERATE_CHECKER 3u
#define GENERATE_BRICKS 4u

#define NOISE_VALUE 1u
#define NOISE_WORLEY 2u

#define SHAPE_RECTANGLE 1u
#define SHAPE_POLYGON 2u
#define SHAPE_RING 3u
#define SHAPE_SEGMENT 4u

static const float FullTurnRadians = 6.28318530718;
static const uint MaxNoiseCells = 65536u;
// 2차원 Perlin 노이즈의 최댓값을 1로 만드는 배율이다.
static const float PerlinToUnit = 1.41421356;
static const uint WorleyVerticalSeed = 0x5BD1E995u;

float FadeCurve(float t) {
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

float GradientDot(uint hash, float2 offset) {
    const float angle = HashToUnit(hash) * FullTurnRadians;
    return cos(angle) * offset.x + sin(angle) * offset.y;
}

// 칸 네 모서리의 난수다(왼쪽 위, 오른쪽 위, 왼쪽 아래, 오른쪽 아래).
uint4 HashCorners(uint2 first, uint2 cells, uint seed) {
    const uint2 second = (first + 1u) % cells;
    return uint4(HashCell(first.x, first.y, seed), HashCell(second.x, first.y, seed),
                 HashCell(first.x, second.y, seed), HashCell(second.x, second.y, seed));
}

float LatticeNoise(bool perlin, uint2 first, float2 inside, uint2 cells, uint seed) {
    const uint4 hashes = HashCorners(first, cells, seed);
    float4 values = float4(HashToUnit(hashes.x), HashToUnit(hashes.y), HashToUnit(hashes.z), HashToUnit(hashes.w));
    if (perlin) {
        values = float4(GradientDot(hashes.x, inside), GradientDot(hashes.y, inside - float2(1.0, 0.0)),
                        GradientDot(hashes.z, inside - float2(0.0, 1.0)), GradientDot(hashes.w, inside - 1.0));
    }

    const float across = FadeCurve(inside.x);
    const float value = lerp(lerp(values.x, values.y, across), lerp(values.z, values.w, across), FadeCurve(inside.y));
    return perlin ? value * PerlinToUnit * 0.5 + 0.5 : value;
}

float WorleyNoise(uint2 first, float2 inside, uint2 cells, uint seed) {
    float nearest = 1.0e30;
    [unroll] for (int dy = -1; dy <= 1; ++dy) {
        [unroll] for (int dx = -1; dx <= 1; ++dx) {
            const uint2 cell = (first + cells + uint2(int2(dx, dy))) % cells;
            const float2 offset = float2(dx, dy) +
                                  float2(HashToUnit(HashCell(cell.x, cell.y, seed)),
                                         HashToUnit(HashCell(cell.x, cell.y, seed ^ WorleyVerticalSeed))) -
                                  inside;
            nearest = min(nearest, dot(offset, offset));
        }
    }

    return sqrt(nearest);
}

// words0은 (종류, 가로 칸 수, 세로 칸 수, 옥타브 수), words1은 (칸 수의 배율, 세기의 배율, seed)다.
float4 ShadeNoise(float2 uv) {
    const uint kind = Node.words0.x;
    const float2 wrapped = float2(WrapUnit(uv.x), WrapUnit(uv.y));
    uint2 cells = Node.words0.yz;
    float sum = 0.0;
    float total = 0.0;
    float amplitude = 1.0;
    [loop] for (uint octave = 0u; octave < Node.words0.w; ++octave) {
        if (cells.x > MaxNoiseCells || cells.y > MaxNoiseCells) {
            break;
        }

        const float2 at = wrapped * float2(cells);
        const float2 base = floor(at);
        const uint2 first = uint2(base) % cells;
        const uint seed = Node.words1.z + octave;
        const float value = kind == NOISE_WORLEY ? WorleyNoise(first, at - base, cells, seed)
                                                 : LatticeNoise(kind != NOISE_VALUE, first, at - base, cells, seed);
        sum += value * amplitude;
        total += amplitude;
        amplitude *= asfloat(Node.words1.y);
        cells *= Node.words1.x;
    }

    return GrayColor(total > 0.0 ? saturate(sum / total) : 0.0);
}

// 모양 가장자리까지의 부호 거리다(안쪽이 음수).
float ShapeDistance(uint kind, float2 position, float2 halfSize, float sides, float thickness) {
    const float scale = min(halfSize.x, halfSize.y);
    const float2 unit = position / halfSize;
    const float radius = length(unit);
    if (kind == SHAPE_RECTANGLE) {
        const float2 beyond = abs(position) - halfSize;
        return length(max(beyond, 0.0)) + min(max(beyond.x, beyond.y), 0.0);
    }

    if (kind == SHAPE_POLYGON) {
        const float sector = FullTurnRadians / sides;
        const float angle = radius > 0.0 ? atan2(unit.x, -unit.y) : 0.0;
        const float nearestEdge = (floor(angle / sector) + 0.5) * sector;
        return (cos(angle - nearestEdge) * radius - cos(sector * 0.5)) * scale;
    }

    if (kind == SHAPE_RING) {
        return (abs(radius - (1.0 - thickness * 0.5)) - thickness * 0.5) * scale;
    }

    if (kind == SHAPE_SEGMENT) {
        const float halfThickness = min(thickness * scale, halfSize.x);
        const float beyond = max(abs(position.x) - (halfSize.x - halfThickness), 0.0);
        return length(float2(beyond, position.y)) - halfThickness;
    }

    return (radius - 1.0) * scale;
}

// words0은 (종류, 변의 수, 부드러움, 굵기), words1은 (가운데, 반 크기), words2는 (cos, sin)이다.
float4 ShadeShape(float2 uv) {
    const float2 offset = uv - asfloat(Node.words1.xy);
    const float2 turn = asfloat(Node.words2.xy);
    const float2 position = float2(offset.x * turn.x + offset.y * turn.y, offset.y * turn.x - offset.x * turn.y);
    const float distance = ShapeDistance(Node.words0.x, position, asfloat(Node.words1.zw), float(Node.words0.y),
                                         asfloat(Node.words0.w));
    return GrayColor(saturate(0.5 - distance / asfloat(Node.words0.z)));
}

// words0은 (종류, 반복 수, 가운데)다.
float4 ShadeGradient(float2 uv) {
    const float repeat = float(Node.words0.y);
    const float2 offset = uv - asfloat(Node.words0.zw);
    switch (Node.words0.x) {
    case 1u:
        return GrayColor(WrapUnit(uv.y * repeat));
    case 2u: {
        const float distance = length(offset) * 2.0;
        return GrayColor(distance < 1.0 ? 1.0 - WrapUnit(distance * repeat) : 0.0);
    }
    case 3u: {
        const float turn = any(offset != 0.0) ? atan2(offset.y, offset.x) / FullTurnRadians : 0.0;
        return GrayColor(WrapUnit(turn * repeat));
    }
    default:
        return GrayColor(WrapUnit(uv.x * repeat));
    }
}

// words0은 (가로 수, 세로 수, seed, 결과 번호), words1은 (줄마다 밀림, 줄눈 반 폭, 경사 폭, 높이/폭)이다.
float4 ShadeBricks(float2 uv) {
    const float2 counts = float2(Node.words0.xy);
    const float y = uv.y * counts.y;
    const uint row = uint(y);
    const float x = uv.x * counts.x + ((row & 1u) != 0u ? asfloat(Node.words1.x) : 0.0);
    const float column = floor(x);
    if (Node.words0.w != 0u) {
        return GrayColor(HashToUnit(HashCell(uint(column) % Node.words0.x, row, Node.words0.z)));
    }

    const float2 inside = float2(x - column, y - float(row));
    const float2 edge = min(inside, 1.0 - inside) / counts * float2(1.0, asfloat(Node.words1.w));
    return GrayColor(saturate((min(edge.x, edge.y) - asfloat(Node.words1.y)) / asfloat(Node.words1.z)));
}

float4 ShadeGenerate(uint kernel, uint2 at) {
    const float2 uv = (float2(at) + 0.5) / float2(Node.pass.xy);
    switch (kernel) {
    case GENERATE_NOISE:
        return ShadeNoise(uv);
    case GENERATE_SHAPE:
        return ShadeShape(uv);
    case GENERATE_GRADIENT:
        return ShadeGradient(uv);
    case GENERATE_CHECKER: {
        const uint2 cell = uint2(uv * float2(Node.words0.xy));
        return ((cell.x + cell.y) & 1u) != 0u ? Node.color1 : Node.color0;
    }
    default:
        return ShadeBricks(uv);
    }
}
