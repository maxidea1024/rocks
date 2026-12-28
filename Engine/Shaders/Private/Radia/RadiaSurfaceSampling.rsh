// 표면의 한 점을 메시 카드의 surface cache에서 읽는다(Docs/Design/Renderer 37.5j절 4 — UE
// LumenSurfaceCacheSampling.ush). 여러 메시 카드를 더할 수 있고, 카드마다의 무게로 평균을 낸다.
//
// include하기 전에 ViewConstants와 RadiaSceneCommon.rsh의 버퍼 다섯, 아래 둘을 선언해야 한다(짝 샘플러는 point clamp):
//   Texture2D<float4> radiaSurfaceDepth;    카드 깊이
//   Texture2D<float4> radiaSurfaceValues;   읽을 atlas — 무엇인지는 부르는 쪽이 정하고 encoding으로 알린다
// 두 atlas를 읽는 셰이더는 둘째의 이름을 매크로 RADIA_SURFACE_SECOND_VALUES로 정하고 encoding RadiaSurfaceSecond로 읽는다. 둘째의
// 짝 샘플러의 이름은 RADIA_SURFACE_SECOND_VALUES_SAMPLER로 정한다(point clamp). 값은 그대로 쓴다.
//
// 위치는 카메라에 상대적인 world(cm)다.
//
// 사용 예:
//   RadiaSurfaceSum sum = MakeRadiaSurfaceSum();
//   AddRadiaMeshCards(sum, meshCards, position, normal, sampling);
//   if (sum.weight > 0.0) {
//       const float3 lighting = RadiaSurfaceValue(sum);
//   }
#pragma once

#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Private/Radia/RadiaSceneCommon.rsh"
#include "/Engine/Private/Radia/RadiaSurfaceCommon.rsh"

// radiaSurfaceValues에 든 것이다: 그대로 쓰는 값(조명, 자체 발광), 색 atlas, 법선 atlas(world로 돌린다), 카드마다의
// 색(진단 — atlas를 읽지 않는다).
static const uint RadiaSurfaceLinear = 0u;
static const uint RadiaSurfaceAlbedo = 1u;
static const uint RadiaSurfaceNormal = 2u;
static const uint RadiaSurfaceCardColor = 3u;
static const uint RadiaSurfaceSecond = 4u;

// 거의 양면인 메시는 표면의 자리가 흔들리므로 치우침(cm)을 늘린다.
static const float RadiaTwoSidedBias = 50.0;

struct RadiaSurfaceSampling {
    // 맞은 자리와 카드에 저장한 표면이 이만큼(cm) 떨어져도 같은 표면으로 본다.
    float bias;
    uint encoding;
    // 고운 페이지가 있으면 그것부터 읽는다.
    bool finest;
    // atlas 한 변의 texel 수다.
    float atlasSize;
};

struct RadiaSurfaceSum {
    float3 value;
    float weight;
    // 메시 카드가 있었는가다. 있는데 weight가 0이면 표면을 읽지 못한 것이다.
    bool hasCards;
    // 무게가 가장 큰 카드의 페이지와 그 무게다.
    uint cardPage;
    float cardPageWeight;
    // 그 카드의 번호와, 카드 평면의 자리([0, 1])다.
    uint card;
    float2 cardUv;
};

RadiaSurfaceSum MakeRadiaSurfaceSum() {
    RadiaSurfaceSum sum;
    sum.value = float3(0.0, 0.0, 0.0);
    sum.weight = 0.0;
    sum.hasCards = false;
    sum.cardPage = 0u;
    sum.cardPageWeight = 0.0;
    sum.card = 0u;
    sum.cardUv = float2(0.0, 0.0);
    return sum;
}

// 무게로 나눈 평균이다. 읽은 것이 없으면 0이다.
float3 RadiaSurfaceValue(RadiaSurfaceSum sum) {
    return sum.weight > 0.0 ? sum.value / max(sum.weight, 1.0e-6) : float3(0.0, 0.0, 0.0);
}

// 카드마다 다른 색과 atlas 타일의 격자다.
float3 RadiaCardColor(uint cardIndex, float2 texel) {
    const uint hashed = HashPcg(cardIndex);
    const float3 color = float3(float(hashed & 0xFFu), float((hashed >> 8u) & 0xFFu),
                                float((hashed >> 16u) & 0xFFu)) *
                         (1.0 / 255.0);
    const uint2 tile = uint2(texel) / RadiaSceneTileSize;
    return color * (((tile.x + tile.y) & 1u) != 0u ? 1.0 : 0.6);
}

float3 DecodeRadiaSurfaceValue(RadiaCardData card, uint encoding, float3 value) {
    float3 decoded = value;
    if (encoding == RadiaSurfaceAlbedo) {
        decoded = DecodeRadiaSurfaceAlbedo(value);
    } else if (encoding == RadiaSurfaceNormal) {
        decoded = RadiaCardToWorld(card, DecodeRadiaSurfaceNormal(value.xy));
    }

    return decoded;
}

// 이웃 texel 넷의 색을 Gather의 순서로 낸다.
void GatherRadiaSurfaceValues(float2 atlasUv, uint encoding, out float4 red, out float4 green, out float4 blue) {
#if defined(RADIA_SURFACE_SECOND_VALUES)
    [branch]
    if (encoding == RadiaSurfaceSecond) {
        red = RADIA_SURFACE_SECOND_VALUES.GatherRed(RADIA_SURFACE_SECOND_VALUES_SAMPLER, atlasUv);
        green = RADIA_SURFACE_SECOND_VALUES.GatherGreen(RADIA_SURFACE_SECOND_VALUES_SAMPLER, atlasUv);
        blue = RADIA_SURFACE_SECOND_VALUES.GatherBlue(RADIA_SURFACE_SECOND_VALUES_SAMPLER, atlasUv);
    } else
#endif
    {
        red = radiaSurfaceValues.GatherRed(radiaSurfaceValuesSampler, atlasUv);
        green = radiaSurfaceValues.GatherGreen(radiaSurfaceValuesSampler, atlasUv);
        blue = radiaSurfaceValues.GatherBlue(radiaSurfaceValuesSampler, atlasUv);
    }
}

// 카드 하나를 더한다. position은 카드 평면 공간의 맞은 자리, facing은 카드가 보는 쪽의 법선 성분(양수)이다.
void AddRadiaCard(inout RadiaSurfaceSum sum, RadiaCardData card, uint cardIndex, float3 position, float facing,
                  float bias, RadiaSurfaceSampling sampling) {
    const RadiaPageLocation location =
        LocateRadiaCardPage(card, position.xy, sampling.finest, (1.0 / sampling.atlasSize).xx);
    if (location.found) {
        // Gather의 순서는 (0, 1), (1, 1), (1, 0), (0, 0)이다. 1/512는 Gather가 고르는 texel과 어긋나지 않게 한다.
        const float2 fraction = frac(location.atlasUv * sampling.atlasSize + 0.5 + 1.0 / 512.0);
        const float2 opposite = 1.0 - fraction;
        float4 weights = float4(opposite.x * fraction.y, fraction.x * fraction.y, fraction.x * opposite.y,
                                opposite.x * opposite.y);
        const float4 depths = radiaSurfaceDepth.GatherRed(radiaSurfaceDepthSampler, location.atlasUv);
        weights *= float4(depths < 1.0);
        if (!card.heightfield) {
            const float halfDepth = max(card.halfExtent.z, 1.0e-3);
            const float hitDepth = 0.5 - 0.5 * position.z / halfDepth;
            const float threshold = bias / halfDepth;
            weights *= 1.0 - saturate((abs(depths - hitDepth) - threshold) / (0.25 * threshold));
        }

        const float found = dot(weights, float4(1.0, 1.0, 1.0, 1.0)) * facing * facing;
        if (found > 0.0) {
            float3 value = float3(0.0, 0.0, 0.0);
            if (sampling.encoding == RadiaSurfaceCardColor) {
                value = RadiaCardColor(cardIndex, location.atlasUv * sampling.atlasSize) *
                        dot(weights, float4(1.0, 1.0, 1.0, 1.0));
            } else {
                float4 red;
                float4 green;
                float4 blue;
                GatherRadiaSurfaceValues(location.atlasUv, sampling.encoding, red, green, blue);
                [unroll]
                for (uint index = 0u; index < 4u; ++index) {
                    value += DecodeRadiaSurfaceValue(card, sampling.encoding,
                                                     float3(red[index], green[index], blue[index])) *
                             weights[index];
                }
            }

            sum.value += value * facing * facing;
            sum.weight += found;
            if (found > sum.cardPageWeight) {
                sum.cardPageWeight = found;
                sum.cardPage = location.cardPage;
                sum.card = cardIndex;
                sum.cardUv = RadiaCardUv(card, position.xy);
            }
        }
    }
}

// 메시 카드 하나의 카드들 가운데 법선 쪽을 보고 위치를 담는 것을 더한다.
void AddRadiaMeshCards(inout RadiaSurfaceSum sum, uint meshCards, float3 position, float3 normal,
                       RadiaSurfaceSampling sampling) {
    const RadiaMeshCardsData placed = LoadRadiaMeshCards(meshCards);
    precise const float3 relative =
        (cameraPositionHigh - placed.originHigh) + ((cameraPositionLow - placed.originLow) + position);
    const float3 localPosition = RadiaWorldToMeshCards(placed, relative);
    const float3 localNormal = RadiaWorldToMeshCards(placed, normal);
    const float bias = sampling.bias + (placed.mostlyTwoSided ? RadiaTwoSidedBias : 0.0);
    // 축마다 법선이 향하는 쪽을 보는 카드다.
    uint mask = RadiaDirectionMask(placed, localNormal.x > 0.0 ? 1u : 0u) |
                RadiaDirectionMask(placed, localNormal.y > 0.0 ? 3u : 2u) |
                RadiaDirectionMask(placed, localNormal.z > 0.0 ? 5u : 4u);
    if (placed.heightfield) {
        // 지형의 카드는 하나이고 지형의 모든 표면을 담는다. 위치로 거르지도 않는다: 맞은 자리는 전역 거리장의
        // voxel만큼 어긋날 수 있고, 카드 밖의 자리는 가장자리의 texel을 읽는다.
        mask = 1u;
    }

    sum.hasCards = true;
    [loop]
    for (uint count = 0u; count < 32u && mask != 0u; ++count) {
        const uint cardIndex = placed.firstCard + firstbitlow(mask);
        mask &= mask - 1u;
        const RadiaCardData card = LoadRadiaCard(cardIndex);
        const float3 cardPosition = RadiaMeshCardsToCard(card, localPosition);
        const float facing = card.heightfield ? 1.0 : RadiaRotateToCard(card, localNormal).z;
        const bool inside = card.heightfield || all(abs(cardPosition) <= card.halfExtent + 0.5 * bias);
        if (card.visible && facing > 0.0 && inside) {
            AddRadiaCard(sum, card, cardIndex, cardPosition, facing, bias, sampling);
        }
    }
}
