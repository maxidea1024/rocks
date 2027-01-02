// Polyte page에서 정점의 법선, tangent, 색, UV를 읽는다(Docs/Design/Polyte 3.2절, 배치는 Shared/PolyteLayout.h).
// C++의 PolyteData/PolyteVertexCodec.h·PolytePageView.h와 같은 값을 낸다.
//
// 사용 예:
//   const PolyteAttributeLayout attributes = LoadPolyteAttributeLayout(polytePages, place);
//   const PolyteVertexFrame frame = LoadPolyteVertexFrame(polytePages, attributes, vertexIndex);
//   const float2 uv = LoadPolyteUv(polytePages, attributes, vertexIndex, 0u);
#pragma once

#include "/Engine/Private/Polyte/PolytePage.rsh"

// cluster 하나의 정점 속성이 놓인 모양이다.
struct PolyteAttributeLayout {
    // page의 첫 byte, page 처음부터 센 속성 word 자리, 정점마다의 bit 수다.
    uint page;
    uint place;
    uint stride;
    uint normalBits;
    // 0이면 tangent를 저장하지 않았다.
    uint tangentBits;
    uint uvChannels;
    // 채널마다의 UV 범위가 있는 word 자리다.
    uint uvRanges;
    // 색 최솟값과 차이의 bit 수다(채널마다).
    uint colorMin;
    uint colorBits;
};

struct PolyteVertexFrame {
    float3 normal;
    // 저장하지 않은 cluster는 0이다.
    float3 tangent;
    // 쌍법선의 부호다(±1).
    float binormalSign;
    float4 color;
};

PolyteAttributeLayout LoadPolyteAttributeLayout(ByteAddressBuffer pages, uint place) {
    const uint page = (place >> PolytePlaceUnitShift) * PolyteRootPageWords * 4u;
    const uint header = page + (PolytePageHeaderWords + (place & PolytePlaceClusterBits) * PolyteClusterWords) * 4u;
    const uint3 places = pages.Load3(header + PolyteClusterVertexWord * 4u);
    const uint3 formats = pages.Load3(header + PolyteClusterPrecisionWord * 4u);
    PolyteAttributeLayout attributes;
    attributes.page = page;
    attributes.place = places.z & PolyteOffsetMask;
    attributes.stride = (places.z >> PolyteAttributeBitsShift) & PolyteAttributeBitsMask;
    attributes.normalBits = (formats.x >> PolyteNormalBitsShift) & PolyteDirectionBitsMask;
    attributes.tangentBits =
        (places.x & PolyteHasTangents) != 0u ? (formats.x >> PolyteTangentBitsShift) & PolyteDirectionBitsMask : 0u;
    attributes.uvChannels = (places.x >> PolyteUvChannelsShift) & PolyteUvChannelsMask;
    attributes.uvRanges = formats.z >> PolyteUvInfoShift;
    attributes.colorMin = formats.y;
    attributes.colorBits = formats.z;
    return attributes;
}

// 속성 자료의 bit번째부터 count bit(1–31)를 읽고 bit를 그만큼 옮긴다. count가 0이면 0이다.
uint TakePolyteAttributeBits(ByteAddressBuffer pages, PolyteAttributeLayout attributes, inout uint bit, uint count) {
    const uint2 words = pages.Load2(attributes.page + (attributes.place + bit / 32u) * 4u);
    const uint value = AlignPolyteBits(uint3(words, 0u), bit % 32u).x & PolyteBitMask(count);
    bit += count;
    return value;
}

float3 DecodePolyteNormal(uint packed, uint bits) {
    const uint last = PolyteBitMask(bits);
    const float scale = 2.0 / float(last);
    const float2 place = float2(uint2(packed, packed >> bits) & last) * scale - 1.0;
    const float height = 1.0 - abs(place.x) - abs(place.y);
    const float wrap = max(-height, 0.0);
    const float x = place.x - (place.x >= 0.0 ? wrap : -wrap);
    const float y = place.y - (place.y >= 0.0 ? wrap : -wrap);
    return normalize(float3(x, y, height));
}

// 법선과 수직인 단위 벡터다.
float3 PolytePerpendicular(float3 normal) {
    return abs(normal.z) > abs(normal.x) ? normalize(float3(0.0, normal.z, -normal.y))
                                         : normalize(float3(-normal.y, normal.x, 0.0));
}

// 법선만으로 만든 tangent다(UE NaniteAttributeDecode.ush GetNaniteFallbackTangent). 쌍법선의 부호는 1이다.
float3 PolyteFallbackTangent(float3 normal) {
    const float side = normal.z >= 0.0 ? 1.0 : -1.0;
    const float scale = -1.0 / (side + normal.z);
    return float3(1.0 + side * scale * normal.x * normal.x, side * normal.x * normal.y * scale, -side * normal.x);
}

// 저장한 법선이 |z| > |x|인가다. tangent 각을 재는 축을 정한다. 팔면체 격자에는 둘이 꼭 같은 법선이 많아 float로 견주면
// 인코더와 다른 축을 고를 수 있으므로, 푼 좌표에 격자의 가장 큰 번호를 곱한 정수로 견준다(C++ PolyteTangentFrameOf와 같은 식).
bool PolyteSwapsTangentAxes(uint packed, uint bits) {
    const uint last = PolyteBitMask(bits);
    const int2 place = abs(int2(uint2(packed, packed >> bits) & last) * 2 - int(last));
    const int height = int(last) - place.x - place.y;
    return abs(height) > abs(place.x - max(-height, 0));
}

// swapsAxes는 PolyteSwapsTangentAxes의 답이다.
float3 DecodePolyteTangent(uint angle, float3 normal, bool swapsAxes, uint bits) {
    const float3 first =
        swapsAxes ? normalize(float3(0.0, normal.z, -normal.y)) : normalize(float3(-normal.y, normal.x, 0.0));
    // C++는 z가 큰 법선의 축을 뒤집어 구한다. 외적의 부호도 따라 뒤집힌다.
    const float3 second = swapsAxes ? cross(first, normal) : cross(normal, first);
    const float radians = float(angle) * (6.283185307179586 / float(1u << bits));
    return first * cos(radians) + second * sin(radians);
}

PolyteVertexFrame LoadPolyteVertexFrame(ByteAddressBuffer pages, PolyteAttributeLayout attributes, uint vertexIndex) {
    uint bit = vertexIndex * attributes.stride;
    PolyteVertexFrame frame;
    const uint normalCode = TakePolyteAttributeBits(pages, attributes, bit, attributes.normalBits * 2u);
    frame.normal = DecodePolyteNormal(normalCode, attributes.normalBits);
    frame.tangent = 0.0.xxx;
    frame.binormalSign = 1.0;
    if (attributes.tangentBits != 0u) {
        const uint angle = TakePolyteAttributeBits(pages, attributes, bit, attributes.tangentBits);
        frame.tangent =
            DecodePolyteTangent(angle, frame.normal, PolyteSwapsTangentAxes(normalCode, attributes.normalBits),
                                attributes.tangentBits);
        frame.binormalSign = TakePolyteAttributeBits(pages, attributes, bit, 1u) != 0u ? -1.0 : 1.0;
    }

    uint4 color = uint4(attributes.colorMin, attributes.colorMin >> 8u, attributes.colorMin >> 16u,
                        attributes.colorMin >> 24u) &
                  255u;
    [unroll]
    for (uint channel = 0u; channel < 4u; ++channel) {
        const uint count = (attributes.colorBits >> (channel * PolyteColorBitsShift)) & PolyteColorBitsMask;
        color[channel] += TakePolyteAttributeBits(pages, attributes, bit, count);
    }

    frame.color = float4(color) * (1.0 / 255.0);
    return frame;
}

float DecodePolyteUv(uint packed) {
    const uint magnitudeMask = PolyteBitMask(PolyteUvSignShift);
    const bool negative = (packed >> PolyteUvSignShift) == 0u;
    const uint magnitude = (negative ? ~packed : packed) & magnitudeMask;
    // 1보다 작으면 고른 간격이고, 그 위는 지수와 가수가 그대로 float의 bit다.
    const float value = magnitude < (1u << PolyteUvMantissaBits)
                            ? float(magnitude) / float(1u << PolyteUvMantissaBits)
                            : asfloat((magnitude << (23u - PolyteUvMantissaBits)) + 0x3F000000u);
    return negative ? -value : value;
}

// 메시에 없는 채널은 마지막 채널이다(StaticMeshVertexFetch.rsh와 같은 규칙). UV가 없으면 0이다.
float2 LoadPolyteUv(ByteAddressBuffer pages, PolyteAttributeLayout attributes, uint vertexIndex, uint channel) {
    float2 uv = 0.0.xx;
    if (attributes.uvChannels != 0u) {
        const uint range = min(channel, attributes.uvChannels - 1u);
        const uint2 words = pages.Load2(attributes.page + (attributes.uvRanges + range * PolyteUvInfoWords) * 4u);
        const uint2 places = words >> PolyteUvPlaceShift;
        uint bit = vertexIndex * attributes.stride + (places.x | (places.y << PolyteUvPlaceLowBits));
        const uint2 bits = (words >> PolyteUvBitsShift) & PolyteUvBitsMask;
        const uint first = TakePolyteAttributeBits(pages, attributes, bit, bits.x);
        const uint second = TakePolyteAttributeBits(pages, attributes, bit, bits.y);
        const uint2 packed = (words & PolyteUvValueMask) + uint2(first, second);
        uv = float2(DecodePolyteUv(packed.x), DecodePolyteUv(packed.y));
    }

    return uv;
}

// tangent를 저장하지 않은 삼각형의 세 정점에 tangent를 만든다(UE NaniteAttributeDecode.ush DecodeImplicitTangents).
// UV가 자라는 방향이고, UV로 정할 수 없으면 법선과 수직인 아무 방향이다.
void MakePolyteTangents(float3 positions[3], float2 uvs[3], inout PolyteVertexFrame frames[3]) {
    const float2 uvFirst = uvs[1] - uvs[0];
    const float2 uvSecond = uvs[2] - uvs[0];
    const float3 edgeFirst = positions[1] - positions[0];
    const float3 edgeSecond = positions[2] - positions[0];
    const float3 face = cross(edgeFirst, edgeSecond);
    const float uvArea = uvFirst.x * uvSecond.y - uvSecond.x * uvFirst.y;
    const bool valid = abs(uvFirst.x) + abs(uvSecond.x) > 1.0e-6;
    [unroll]
    for (uint corner = 0u; corner < 3u; ++corner) {
        const float3 normal = frames[corner].normal;
        const float3 direction = cross(normal, edgeSecond) * uvFirst.x + cross(edgeFirst, normal) * uvSecond.x;
        const bool usable = valid && dot(direction, direction) > 0.0;
        frames[corner].tangent = usable ? normalize(direction) : PolytePerpendicular(normal);
        frames[corner].binormalSign = usable && uvArea * dot(normal, face) < 0.0 ? -1.0 : 1.0;
    }
}
