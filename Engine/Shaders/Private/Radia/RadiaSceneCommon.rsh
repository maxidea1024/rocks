// Radia 장면 표와 surface cache의 자리를 읽는 함수다(Docs/Design/Renderer 37.5f절 4.2 — UE LumenCardCommon.ush·
// LumenSurfaceCacheSampling.ush).
//
// include하기 전에 파라미터 묶음이 아래 이름의 버퍼를 선언해야 한다:
//   Buffer<uint4> radiaCards;       카드 표(RadiaCardCommon.rsh)
//   Buffer<uint4> radiaMeshCards;   메시 카드 표(RadiaMeshCardsUint4Count칸씩)
//   Buffer<uint2> radiaPages;       페이지 표
//   Buffer<uint4> radiaCardPages;   카드 페이지 표(RadiaCardPageUint4Count칸씩)
//   Buffer<uint> radiaInstances;    GPU Scene 행 → 메시 카드 번호
//
// 사용 예:
//   const uint meshCards = radiaInstances.Load(gpuSceneRow);
//   if (meshCards != RadiaNoMeshCards) {
//       const RadiaMeshCardsData placed = LoadRadiaMeshCards(meshCards);
//       const RadiaCardData card = LoadRadiaCard(placed.firstCard);
//       const RadiaPageLocation location = LocateRadiaCardPage(card, position.xy, false, inverseAtlasSize);
//   }
#pragma once

#include "/Engine/Private/Radia/RadiaCardCommon.rsh"
#include "/Engine/Private/Radia/RadiaCardPageCommon.rsh"
#include "/Engine/Private/Radia/RadiaCardPageLocation.rsh"

struct RadiaMeshCardsData {
    // 인스턴스의 원점(두 float)과, 메시 카드 공간 축의 world 방향이다.
    float3 originHigh;
    float3 originLow;
    float3 axes[3];
    uint firstCard;
    uint cardCount;
    bool heightfield;
    bool mostlyTwoSided;
    // 방향마다 그 방향 카드의 bit다(0–3, 4–5).
    uint4 directionMasks;
    uint2 lastDirectionMasks;
};

RadiaMeshCardsData LoadRadiaMeshCards(uint index) {
    const uint base = index * RadiaMeshCardsUint4Count;
    const uint4 rowX = radiaMeshCards.Load(base + RadiaMeshCardsAxes);
    const uint4 rowY = radiaMeshCards.Load(base + RadiaMeshCardsAxes + 1u);
    const uint4 rowZ = radiaMeshCards.Load(base + RadiaMeshCardsAxes + 2u);
    const uint4 range = radiaMeshCards.Load(base + RadiaMeshCardsRange);
    const uint4 masks = radiaMeshCards.Load(base + RadiaMeshCardsMasks);
    RadiaMeshCardsData placed;
    placed.originHigh = asfloat(radiaMeshCards.Load(base + RadiaMeshCardsOriginHigh).xyz);
    placed.originLow = asfloat(uint3(rowX.w, rowY.w, rowZ.w));
    placed.axes[0] = asfloat(rowX.xyz);
    placed.axes[1] = asfloat(rowY.xyz);
    placed.axes[2] = asfloat(rowZ.xyz);
    placed.firstCard = range.x;
    placed.cardCount = range.y & RadiaMeshCardsCountMask;
    placed.heightfield = (range.y & RadiaMeshCardsHeightfield) != 0u;
    placed.mostlyTwoSided = (range.y & RadiaMeshCardsMostlyTwoSided) != 0u;
    placed.directionMasks = uint4(range.zw, masks.xy);
    placed.lastDirectionMasks = masks.zw;
    return placed;
}

// 그 방향을 보는 카드의 bit다(카드 번호 = firstCard + bit).
uint RadiaDirectionMask(RadiaMeshCardsData placed, uint direction) {
    return direction < 4u ? placed.directionMasks[direction] : placed.lastDirectionMasks[direction - 4u];
}

// 원점에 상대적인 world 벡터를 메시 카드 공간으로 옮긴다.
float3 RadiaWorldToMeshCards(RadiaMeshCardsData placed, float3 relative) {
    return float3(dot(placed.axes[0], relative), dot(placed.axes[1], relative), dot(placed.axes[2], relative));
}
