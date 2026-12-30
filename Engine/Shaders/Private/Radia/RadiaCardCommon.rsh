// Radia 카드 표를 읽는 함수다(Docs/Design/Renderer 37.5f절 4.2 — UE LumenCardCommon.ush). 배치는
// Shared/RadiaSceneLayout.h다.
//
// include하기 전에 파라미터 묶음이 Buffer<uint4> radiaCards(카드마다 RadiaCardUint4Count칸)를 선언해야 한다.
//
// 원점은 두 float다. 상위끼리 먼저 빼는 순서를 컴파일러가 바꾸면 먼 곳에서 정밀도를 잃으므로 그 식을
// precise로 선언한다.
//
// 공간 이름: "카드 평면 공간"은 카드의 가운데가 원점이고 x가 카드의 오른쪽, y가 위, z가 카드가 보는 쪽인 cm
// 공간이다. "메시 카드 공간"은 인스턴스의 원점과 회전만 되돌린 cm 공간이다.
//
// 사용 예:
//   const RadiaCardData card = LoadRadiaCard(index);
//   precise const float3 relative = (worldHigh - card.originHigh) + (worldLow - card.originLow);
//   const float2 uv = RadiaCardUv(card, RadiaWorldToCard(card, relative).xy);
#pragma once

#include "/Engine/Shared/RadiaSceneLayout.h"

struct RadiaCardData {
    // world 가운데(두 float)와, 카드 축의 world 방향이다.
    float3 originHigh;
    float3 originLow;
    float3 axisX;
    float3 axisY;
    float3 axisZ;
    // 카드 축마다의 반 크기(cm)와, 가장 거친 단계의 texel 하나가 덮는 반 크기의 평균이다.
    float3 halfExtent;
    float texelSize;
    // 메시 카드 공간의 가운데와, 카드 축마다의 메시 카드 공간 축(축 × 2 + 부호, 3 bit씩)이다.
    float3 localCenter;
    uint localAxes;
    // 가로세로 비 때문에 축마다 낮추는 단계 수다.
    uint2 levelBias;
    uint direction;
    uint lightingChannels;
    // 자리를 가졌는가다. 거짓이면 아래 페이지 값은 뜻이 없다.
    bool visible;
    bool heightfield;
    bool farField;
    // 가장 거친 단계와 가장 고운 단계의 페이지 수와 페이지 표 자리다.
    uint2 basePages;
    uint basePageOffset;
    uint2 finestPages;
    uint finestPageOffset;
};

RadiaCardData LoadRadiaCard(uint index) {
    const uint base = index * RadiaCardUint4Count;
    const uint4 origin = radiaCards.Load(base + RadiaCardOriginHigh);
    const uint4 rowX = radiaCards.Load(base + RadiaCardAxes);
    const uint4 rowY = radiaCards.Load(base + RadiaCardAxes + 1u);
    const uint4 rowZ = radiaCards.Load(base + RadiaCardAxes + 2u);
    const uint4 pages = radiaCards.Load(base + RadiaCardPages);
    const uint4 center = radiaCards.Load(base + RadiaCardLocalCenter);
    const uint4 extent = radiaCards.Load(base + RadiaCardExtent);
    const uint flags = origin.w;
    RadiaCardData card;
    card.originHigh = asfloat(origin.xyz);
    card.originLow = asfloat(uint3(rowX.w, rowY.w, rowZ.w));
    card.axisX = asfloat(uint3(rowX.x, rowY.x, rowZ.x));
    card.axisY = asfloat(uint3(rowX.y, rowY.y, rowZ.y));
    card.axisZ = asfloat(uint3(rowX.z, rowY.z, rowZ.z));
    card.halfExtent = asfloat(extent.xyz);
    card.texelSize = asfloat(extent.w);
    card.localCenter = asfloat(center.xyz);
    card.localAxes = center.w;
    card.levelBias = uint2(flags & 255u, (flags >> RadiaCardBiasYShift) & 255u);
    card.direction = (flags >> RadiaCardDirectionShift) & 15u;
    card.lightingChannels = (flags >> RadiaCardLightingChannelsShift) & 15u;
    card.visible = (flags & RadiaCardVisible) != 0u;
    card.heightfield = (flags & RadiaCardHeightfield) != 0u;
    card.farField = (flags & RadiaCardFarField) != 0u;
    card.basePages = uint2(pages.x & 65535u, pages.x >> 16u);
    card.basePageOffset = pages.y;
    card.finestPages = uint2(pages.z & 65535u, pages.z >> 16u);
    card.finestPageOffset = pages.w;
    return card;
}

// 카드 평면 공간의 위치를 카드 가운데에 상대적인 world 벡터로 옮긴다.
float3 RadiaCardToWorld(RadiaCardData card, float3 position) {
    return card.axisX * position.x + card.axisY * position.y + card.axisZ * position.z;
}

float3 RadiaWorldToCard(RadiaCardData card, float3 relative) {
    return float3(dot(card.axisX, relative), dot(card.axisY, relative), dot(card.axisZ, relative));
}

float RadiaSignedComponent(float3 value, uint signedAxis) {
    const uint axis = signedAxis >> 1u;
    const float component = axis == 0u ? value.x : (axis == 1u ? value.y : value.z);
    return (signedAxis & 1u) != 0u ? component : -component;
}

// 메시 카드 공간의 벡터를 카드 축으로 옮긴다.
float3 RadiaRotateToCard(RadiaCardData card, float3 value) {
    return float3(RadiaSignedComponent(value, card.localAxes & 7u),
                  RadiaSignedComponent(value, (card.localAxes >> 3u) & 7u),
                  RadiaSignedComponent(value, (card.localAxes >> 6u) & 7u));
}

// 메시 카드 공간의 위치를 카드 평면 공간으로 옮긴다.
float3 RadiaMeshCardsToCard(RadiaCardData card, float3 position) {
    return RadiaRotateToCard(card, position - card.localCenter);
}

// 카드 UV와 surface cache 깊이(앞면 0, 뒷면 1)가 가리키는 카드 평면 공간의 위치다.
float3 RadiaCardPosition(RadiaCardData card, float2 uv, float depth) {
    return card.halfExtent * float3(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 1.0 - 2.0 * depth);
}

// 카드 평면 공간의 xy → [0, 1) 카드 UV다. v는 아래쪽이 +다.
float2 RadiaCardUv(RadiaCardData card, float2 position) {
    return min(saturate(position / card.halfExtent.xy * float2(0.5, -0.5) + 0.5), 0.999999);
}
