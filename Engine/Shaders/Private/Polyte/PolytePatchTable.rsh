// 변위 patch의 나누기 표를 읽는다(Docs/Design/Polyte 9.3.2절과 13.5절, UE FTessellationTable). C++의
// Renderer/PolytePatchTable, Renderer/PolyteTessellationReference와 정수까지 같다.
//
// 사용 예:
//   const PolytePatchPattern pattern = FindPolytePatchPattern(polytePatchTable, factors); // factor는 1–14
//   for (uint index = 0u; index < pattern.triangleCount; ++index) {
//       const uint corner = PolyteMicroCorner(polytePatchTable, pattern, patch, index, cornerIndex);
//   }
#pragma once

#include "/Engine/Private/Polyte/PolyteTessellation.rsh"
#include "/Engine/Shared/PolytePatchTableLayout.h"

// 표의 한 조합을 patch의 꼭짓점 차례에 맞춰 찾은 것이다.
struct PolytePatchPattern {
    // 꼭짓점이 시작하는 자리다. 삼각형이 그 뒤에 온다.
    uint start;
    uint vertexCount;
    uint triangleCount;
    // 표의 꼭짓점 0, 1, 2에 해당하는 patch의 꼭짓점이다.
    uint3 corners;
    // 표의 삼각형이 patch와 반대로 돈다.
    bool flipsWinding;
};

// 삼각형이 없는 조합이다.
PolytePatchPattern EmptyPolytePatchPattern() {
    PolytePatchPattern pattern;
    pattern.start = 0u;
    pattern.vertexCount = 0u;
    pattern.triangleCount = 0u;
    pattern.corners = uint3(0u, 1u, 2u);
    pattern.flipsWinding = false;
    return pattern;
}

// 가장 큰 factor의 변이 표의 첫 변이 되게 꼭짓점을 돌리고, 나머지 둘의 차례가 거꾸로면 첫 변의 두 끝을 바꾼다. firstPattern은
// 표 둘 가운데 하나의 첫 조합이다.
PolytePatchPattern FindPolytePatternFrom(Buffer<uint> table, uint firstPattern, uint3 factors) {
    const uint largest = PolyteLargestFactor(factors);
    uint3 ordered = factors;
    uint3 corners = uint3(0u, 1u, 2u);
    if (factors.x != largest) {
        const bool isSecond = factors.y == largest;
        ordered = isSecond ? factors.yzx : factors.zxy;
        corners = isSecond ? uint3(1u, 2u, 0u) : uint3(2u, 0u, 1u);
    }

    const bool flips = ordered.y < ordered.z;
    ordered = flips ? ordered.xzy : ordered;
    const uint number = (ordered.x - 1u) | ((ordered.y - 1u) << PolytePatternFactorBits) |
                        ((ordered.z - 1u) << (PolytePatternFactorBits * 2u));
    const uint word = table[firstPattern + number];
    PolytePatchPattern pattern;
    pattern.start = word & PolytePatternStartMask;
    pattern.vertexCount = (word >> PolytePatternVertexShift) & PolytePatternVertexMask;
    pattern.triangleCount = word >> PolytePatternTriangleShift;
    pattern.corners = flips ? corners.yxz : corners;
    pattern.flipsWinding = flips;
    return pattern;
}

// factor는 1 이상 PolytePatchTableFactor 이하다.
PolytePatchPattern FindPolytePatchPattern(Buffer<uint> table, uint3 factors) {
    return FindPolytePatternFrom(table, 0u, factors);
}

// 바로 그리는 표의 조합이다. factor는 1 이상 PolyteImmediatePatchFactor 이하다. 꼭짓점의 수가 삼각형의 수와 같고, 삼각형 i의 첫
// 꼭짓점이 꼭짓점 i다.
PolytePatchPattern FindPolyteImmediatePattern(Buffer<uint> table, uint3 factors) {
    return FindPolytePatternFrom(table, PolyteImmediatePatternStart, factors);
}

// 표의 꼭짓점 하나가 놓이는 patch 안의 자리다. 이웃한 두 patch는 나눠 갖는 변에서 같은 정수를 얻는다.
uint PolytePatternPlace(Buffer<uint> table, PolytePatchPattern pattern, uint3 patchCorners, uint vertexIndex) {
    const uint3 weights = UnpackPolytePatchPlace(table[pattern.start + vertexIndex]);
    const uint2 sum = UnpackPolytePatchPlace(patchCorners[pattern.corners.x]).xy * weights.x +
                      UnpackPolytePatchPlace(patchCorners[pattern.corners.y]).xy * weights.y +
                      UnpackPolytePatchPlace(patchCorners[pattern.corners.z]).xy * weights.z;
    return PackPolytePatchPlace(PolyteRoundedPlace(sum.x), PolyteRoundedPlace(sum.y));
}

// index번째 작은 삼각형의 꼭짓점 번호 셋이다. patch와 같은 방향으로 돈다.
uint3 PolytePatternCorners(Buffer<uint> table, PolytePatchPattern pattern, uint index) {
    const uint word = table[pattern.start + pattern.vertexCount + index];
    const uint3 corners =
        uint3(word, word >> PolytePatternIndexBits, word >> (PolytePatternIndexBits * 2u)) & PolytePatternIndexMask;
    return pattern.flipsWinding ? corners.xzy : corners;
}

// 바로 그리는 삼각형 index의 나머지 두 꼭짓점이다. index이거나 그보다 많아야 PolyteImmediatePatchWindow만큼 앞이다. patch와 같은
// 방향으로 돈다.
uint2 PolyteImmediateCorners(Buffer<uint> table, PolytePatchPattern pattern, uint index) {
    return PolytePatternCorners(table, pattern, index).yz;
}

// index번째 작은 삼각형의 꼭짓점 하나가 놓이는 자리다.
uint PolyteMicroCorner(Buffer<uint> table, PolytePatchPattern pattern, uint3 patchCorners, uint index,
                       uint cornerIndex) {
    return PolytePatternPlace(table, pattern, patchCorners, PolytePatternCorners(table, pattern, index)[cornerIndex]);
}
