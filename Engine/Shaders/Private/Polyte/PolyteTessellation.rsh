// 변위 섹션의 바탕 삼각형을 나누는 정수 격자다(Docs/Design/Polyte 9.3절). UE NaniteTessellation.ush는 factor의 조합마다 만들어
// 둔 표(TessellationTable.cpp)를 읽지만 여기서는 식으로 만든다. C++의 Renderer/PolyteTessellationReference와 정수까지 같다.
//
// patch는 바탕 삼각형 안의 삼각형이고, 꼭짓점을 바탕 삼각형의 무게중심 좌표(합이 PolytePatchUnit인 정수 셋)로 갖는다. factor
// 셋은 꼭짓점 0–1, 1–2, 2–0 변의 토막 수다.
//
// 사용 예:
//   const uint count = PolytePatchCount(factors);                     // 작은 삼각형은 count × count개
//   const uint corner = PolyteMicroCorner(patch, factors, count, triangleIndex, cornerIndex);
//   const float3 weights = PolytePatchWeights(corner);
#pragma once

#include "/Engine/Shared/PolyteTessellationLayout.h"

uint PackPolytePatchPlace(uint x, uint y) {
    return x | (y << PolytePatchPlaceShift);
}

uint3 UnpackPolytePatchPlace(uint place) {
    const uint x = place & ((1u << PolytePatchPlaceShift) - 1u);
    const uint y = place >> PolytePatchPlaceShift;
    return uint3(x, y, PolytePatchUnit - x - y);
}

// 완성 patch의 마지막 word에 든 factor 셋이다. 아래 PolytePatchRowBits bit는 줄 번호다.
uint3 UnpackPolytePatchFactors(uint code) {
    return uint3(code >> PolytePatchRowBits, code >> (PolytePatchRowBits + PolytePatchFactorBits),
                 code >> (PolytePatchRowBits + PolytePatchFactorBits * 2u)) &
           PolytePatchFactorMask;
}

// 바탕 삼각형 전체인 patch다.
uint3 PolyteWholePatch() {
    return uint3(PackPolytePatchPlace(PolytePatchUnit, 0u), PackPolytePatchPlace(0u, PolytePatchUnit),
                 PackPolytePatchPlace(0u, 0u));
}

float3 PolytePatchWeights(uint place) {
    return float3(UnpackPolytePatchPlace(place)) * (1.0 / float(PolytePatchUnit));
}

// 꼭짓점 값 셋을 섞는다. 바탕 삼각형의 변 위에서는 무게 하나가 0이라, 변을 나눠 갖는 두 삼각형이 꼭짓점의 차례와 상관없이
// 같은 값을 얻는다.
float3 PolytePatchMix(float3 value0, float3 value1, float3 value2, float3 weights) {
    precise const float3 mixed = value0 * weights.x + value1 * weights.y + value2 * weights.z;
    return mixed;
}

uint PolytePatchCount(uint3 factors) {
    return max(factors.x, max(factors.y, factors.z));
}

// 가까운 정수로, 딱 절반이면 짝수로 반올림한 몫이다.
uint PolyteRoundedQuotient(uint numerator, uint denominator) {
    const uint quotient = numerator / denominator;
    const uint twice = (numerator - quotient * denominator) * 2u;
    const bool roundsUp = twice > denominator || (twice == denominator && (quotient & 1u) != 0u);
    return quotient + (roundsUp ? 1u : 0u);
}

// count토막 격자의 변에서 place번째 점이 갈 factor토막의 점이다. 딱 절반이면 가까운 끝으로 간다. 그래야 두 변이 함께 성길 때
// 꼭짓점 옆에서 안쪽 점이 두 변의 점과 한 줄에 놓이지 않는다. 어느 쪽으로 가도 factor토막의 점을 모두 지나므로 이웃과의
// 틈과는 상관이 없다.
uint PolyteEdgeStep(uint place, uint factor, uint count) {
    const uint bias = place * 2u > count ? count : count - 1u;
    return (place * factor * 2u + bias) / (count * 2u);
}

// 격자의 점 (꼭짓점 0에서 센 줄, 줄 안의 자리)에서 patch의 세 꼭짓점을 섞는 정수 무게(xyz)와 그 합(w)이다.
uint4 PolyteGridWeights(uint row, uint place, uint3 factors, uint count) {
    uint4 weights = uint4(count - row, row - place, place, count);
    if (place == 0u) {
        const uint step01 = PolyteEdgeStep(row, factors.x, count);
        weights = uint4(factors.x - step01, step01, 0u, factors.x);
    } else if (row == count) {
        const uint step12 = PolyteEdgeStep(place, factors.y, count);
        weights = uint4(0u, factors.y - step12, step12, factors.y);
    } else if (place == row) {
        const uint step20 = PolyteEdgeStep(count - row, factors.z, count);
        weights = uint4(step20, 0u, factors.z - step20, factors.z);
    }

    return weights;
}

// 격자의 작은 삼각형 하나(0 이상 count² 미만)의 꼭짓점이다. 돌아가는 방향은 patch와 같다. factor가 count보다 작은 변에서는
// 넓이가 0인 삼각형이 있다.
uint PolyteMicroCorner(uint3 patchCorners, uint3 factors, uint count, uint triangleIndex, uint cornerIndex) {
    const uint row = (uint)sqrt(float(triangleIndex) + 0.5);
    const uint along = triangleIndex - row * row;
    const uint isDown = along & 1u;
    const uint atRow = row + ((cornerIndex == 1u || cornerIndex + isDown == 2u) ? 1u : 0u);
    const uint atPlace = along / 2u + ((cornerIndex == 2u || cornerIndex * isDown == 1u) ? 1u : 0u);
    const uint4 weights = PolyteGridWeights(atRow, atPlace, factors, count);
    const uint3 corner0 = UnpackPolytePatchPlace(patchCorners.x);
    const uint3 corner1 = UnpackPolytePatchPlace(patchCorners.y);
    const uint3 corner2 = UnpackPolytePatchPlace(patchCorners.z);
    const uint2 sum = corner0.xy * weights.x + corner1.xy * weights.y + corner2.xy * weights.z;
    return PackPolytePatchPlace(PolyteRoundedQuotient(sum.x, weights.w), PolyteRoundedQuotient(sum.y, weights.w));
}

// patch의 넓이의 두 배다(바탕 삼각형이 PolytePatchUnit²). 0이면 그릴 것이 없다.
int PolytePatchArea(uint3 patchCorners) {
    const int2 corner0 = int2(UnpackPolytePatchPlace(patchCorners.x).xy);
    const int2 edge1 = int2(UnpackPolytePatchPlace(patchCorners.y).xy) - corner0;
    const int2 edge2 = int2(UnpackPolytePatchPlace(patchCorners.z).xy) - corner0;
    return edge1.x * edge2.y - edge1.y * edge2.x;
}

// 변 하나를 몇 토막 내는가다(1 이상 PolyteMaxEdgeFactor 이하). 두 끝을 바꿔도 같다. 위치는 cm, depth는 view 깊이(직교면 1),
// scale은 거리 1 cm에 있는 1 cm의 토막 수, fadeEnd는 변위가 사라지는 깊이다.
uint PolyteEdgeFactor(float3 position0, float3 position1, float depth0, float depth1, float nearDepth, float scale,
                      float fadeEnd) {
    const float nearest = min(depth0, depth1);
    precise const float pieces = distance(position0, position1) / max(nearest, nearDepth) * scale;
    const uint factor = (uint)clamp(ceil(pieces), 1.0, float(PolyteMaxEdgeFactor));
    return nearest > fadeEnd ? 1u : factor;
}

// 목록이 넘쳤을 때 다시 나눌 factor의 배율이다. use는 필요한 수 ÷ 용량(1보다 크다)이다. factor를 정수로 올리므로 1에 가까운
// 배율로는 수가 줄지 않을 수 있어 절반부터 시작한다.
float PolyteRefitScale(float use) {
    return clamp(0.5 / use, 0.125, 0.5);
}

// 한 단계에서 이 변을 나누는 수다. 한 patch로 그릴 수 있는 변은 나누지 않는다.
uint PolyteSplitCount(uint factor) {
    const uint pieces = (factor + PolytePatchMaxFactor - 1u) / PolytePatchMaxFactor;
    return factor > PolytePatchMaxFactor ? min(pieces, PolytePatchMaxFactor) : 1u;
}
