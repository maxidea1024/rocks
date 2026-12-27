// 하늘의 밝기에 비례하는 확률로 방향을 고르는 테이블이다(Docs/Design/RayScene 11.1절). Clarberg의 넓이를 지키는 팔면체로 구를
// 정사각형에 펴고, 칸의 밝기를 잎으로 하는 4진 나무를 raw 버퍼에 float 하나씩 담는다. 뿌리가 0번이고 n번의 자식 넷은
// 4n + 1부터 이어진다. 잎은 levels단계 아래에 Morton 순서로 놓인다. 만드는 쪽은 PathTracingSkyTable.rsf다.
//
// 사용 예:
//   const PathSkyDirection picked = SamplePathSky(table, levels, random);
//   const float pdf = PathSkyPdf(table, levels, direction);
#pragma once

#include "/Engine/Private/Math/MathConstants.rsh"
#include "/Engine/Private/Math/MortonOrder.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"

// 1보다 작은 가장 큰 float다.
static const float PathSkyLastRandom = 0.99999994;

struct PathSkyDirection {
    float3 direction;
    // 입체각에 대한 확률이다.
    float pdf;
};

// 이 단계의 마디 수다.
uint PathSkyLevelNodes(uint level) {
    return 1u << (2u * level);
}

// 이 단계의 첫 마디의 번호다.
uint PathSkyFirstNode(uint level) {
    return (PathSkyLevelNodes(level) - 1u) / 3u;
}

float PathSkyNode(ByteAddressBuffer table, uint node) {
    return asfloat(table.Load(node * 4u));
}

// 모든 방향으로 더한 밝기다. 0이면 고를 방향이 없다.
float PathSkyPower(ByteAddressBuffer table, uint levels) {
    return PathSkyNode(table, 0u) * (4.0 * Pi) / (float)PathSkyLevelNodes(levels);
}

// 잎의 값을 입체각에 대한 확률로 바꾼다. 뿌리가 0보다 커야 한다.
float PathSkyLeafPdf(float leaf, float root, uint levels) {
    return leaf / root * (float)PathSkyLevelNodes(levels) * (0.25 * InversePi);
}

float PathSkyPdf(ByteAddressBuffer table, uint levels, float3 direction) {
    const uint side = 1u << levels;
    const uint2 cell = min(uint2(EncodeEqualAreaOctahedral(direction) * (float)side), side - 1u);
    const uint node = PathSkyFirstNode(levels) + MortonEncode2D(cell);
    return PathSkyLeafPdf(PathSkyNode(table, node), PathSkyNode(table, 0u), levels);
}

// 두 값에 비례해 하나를 고른다(참이면 둘째). 난수는 남은 구간으로 늘린다.
bool ChoosePathSkyHalf(float first, float second, inout float random) {
    const float share = first / (first + second);
    const bool chosen = random >= share;
    random = min(chosen ? (random - share) / (1.0 - share) : random / share, PathSkyLastRandom);
    return chosen;
}

// 뿌리가 0보다 커야 한다. 난수 둘은 [0, 1)이다.
PathSkyDirection SamplePathSky(ByteAddressBuffer table, uint levels, float2 random) {
    const float root = PathSkyNode(table, 0u);
    uint node = 0u;
    uint2 cell = uint2(0u, 0u);
    float leaf = root;
    [loop]
    for (uint level = 0u; level < levels; ++level) {
        const uint first = 4u * node + 1u;
        // Morton 순서다: (0, 0), (1, 0), (0, 1), (1, 1).
        const float4 children = asfloat(table.Load4(first * 4u));
        const bool right = ChoosePathSkyHalf(children.x + children.z, children.y + children.w, random.x);
        const float2 column = right ? children.yw : children.xz;
        const bool low = ChoosePathSkyHalf(column.x, column.y, random.y);
        const uint2 chosen = uint2(right ? 1u : 0u, low ? 1u : 0u);
        cell = 2u * cell + chosen;
        node = first + chosen.x + 2u * chosen.y;
        leaf = low ? column.y : column.x;
    }

    PathSkyDirection result;
    result.direction = DecodeEqualAreaOctahedral((float2(cell) + random) / (float)(1u << levels));
    result.pdf = PathSkyLeafPdf(leaf, root, levels);
    return result;
}
