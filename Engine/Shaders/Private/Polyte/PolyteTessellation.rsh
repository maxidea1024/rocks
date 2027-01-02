// 변위 섹션의 바탕 삼각형을 나누는 정수 좌표와 factor다(Docs/Design/Polyte 9.3절). patch 하나를 작은 삼각형으로 나누는 것은
// PolytePatchTable.rsh다. C++의 Renderer/PolyteTessellationReference와 정수까지 같다.
//
// patch는 바탕 삼각형 안의 삼각형이고, 꼭짓점을 바탕 삼각형의 무게중심 좌표(합이 PolytePatchUnit인 정수 셋)로 갖는다. factor
// 셋은 꼭짓점 0–1, 1–2, 2–0 변의 토막 수다.
//
// 사용 예:
//   const uint3 patch = PolyteWholePatch();
//   const float3 weights = PolytePatchWeights(patch.x);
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

uint PolyteLargestFactor(uint3 factors) {
    return max(factors.x, max(factors.y, factors.z));
}

// 합이 PolytePatchUnit인 무게로 섞은 좌표를 가까운 정수로, 딱 절반이면 짝수로 반올림한다.
uint PolyteRoundedPlace(uint sum) {
    const uint quotient = sum / PolytePatchUnit;
    const uint twice = (sum - quotient * PolytePatchUnit) * 2u;
    const bool roundsUp = twice > PolytePatchUnit || (twice == PolytePatchUnit && (quotient & 1u) != 0u);
    return quotient + (roundsUp ? 1u : 0u);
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
// 배율로는 수가 줄지 않을 수 있다. 0.45부터 시작하면 모든 조합이 들 만큼 준다(0.5면 6, 3, 3이 들지 않을 때가 있다).
float PolyteRefitScale(float use) {
    return clamp(0.45 / use, 0.125, 0.45);
}

// 한 단계에서 이 변을 나누는 수다. 한 patch로 그릴 수 있는 변은 나누지 않는다.
uint PolyteSplitCount(uint factor) {
    const uint pieces = (factor + PolytePatchMaxFactor - 1u) / PolytePatchMaxFactor;
    return factor > PolytePatchMaxFactor ? min(pieces, PolytePatchMaxFactor) : 1u;
}
