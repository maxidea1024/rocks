// 가상 그림자 맵을 한 번 읽는다(Docs/Design/VirtualShadows 8.7절). 조명, 안개, 대기처럼 그림자를 읽는 셰이더가 함께 쓴다.
//
// include하기 전에 다음 이름을 정한다:
//   #define VIRTUAL_SHADOW_MAPS ...   // 페이지 표 뒤에 맵 자료가 이어진 ByteAddressBuffer
//   #define VIRTUAL_SHADOW_POOL ...   // 깊이 풀(Texture2DArray<uint>)
//
// 사용 예(광원 자료의 첫 맵 번호 + 1이 map이다):
//   VirtualShadowQuery query = MakeVirtualShadowQuery(P, N, viewDepth);
//   query.pushes = true;
//   const VirtualShadowSample shadow = SampleVirtualShadow(map - 1u, light.kind, query);
//   const float visibility = shadow.occluded ? 0.0 : 1.0;
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowCommon.rsh"

// 기울기에서 나오는 치우침의 한도(cm)다. UE ComputeVirtualShadowMapOptimalSlopeBias와 같다.
static const float VirtualShadowMaxSlopeBias = 100.0;
// 텍셀의 가운데까지의 깊이 변화에 곱하는 값이다(같은 함수).
static const float VirtualShadowSlopeBiasScale = 2.0;
// 읽는 점을 법선 쪽으로 미는 가장 짧은 거리(cm)다.
static const float VirtualShadowMinNormalBias = 0.02;
// 면이 빛과 나란하면 기울기가 끝없이 커진다. 나누는 값의 크기를 이보다 작게 하지 않는다.
static const float VirtualShadowMinSlopeDivisor = 1.0e-6;

struct VirtualShadowQuery {
    // 읽는 점이다(셰이더의 원점에서 잰 cm).
    float3 position;
    // 면의 법선이다. 0이면 면이 아니다. 기울기 치우침을 쓰지 않는다.
    float3 normal;
    // 화면의 깊이(cm)다. 화소의 크기를 구한다.
    float viewDepth;
    // 읽는 점을 법선 쪽으로 조금 민다. 면이 자기 그림자를 받지 않게 한다.
    bool pushes;
    // 거친 페이지만 읽는다. 화소가 요청하지 않은 자리(안개, 대기)를 읽을 때다.
    bool coarse;
    // 단계를 고르는 점과 투영하는 점의 차이다(8.4절). 이번 화면의 표를 읽으면 0이다.
    float3 levelOffset;
    float3 mapOffset;
};

struct VirtualShadowSample {
    // 읽을 페이지가 있었는가다. 거짓이면 막히지 않은 것이다.
    bool found;
    bool occluded;
    // 막은 물체까지의 거리(cm)다. 막히지 않았으면 0이다.
    float distance;
};

VirtualShadowQuery MakeVirtualShadowQuery(float3 position, float3 normal, float viewDepth) {
    VirtualShadowQuery query;
    query.position = position;
    query.normal = normal;
    query.viewDepth = viewDepth;
    query.pushes = false;
    query.coarse = false;
    query.levelOffset = float3(0.0, 0.0, 0.0);
    query.mapOffset = float3(0.0, 0.0, 0.0);
    return query;
}

// 맵 번호가 버퍼 안에 있는가다. 가상 그림자를 그리지 못한 프레임에는 광원 자료의 번호는 남아 있고 버퍼는 비어 있다(8.6절).
// 광원의 맵들은 이어져 있으므로 첫 맵만 본다.
bool HasVirtualShadowMap(uint firstMap) {
    uint bytes = 0u;
    VIRTUAL_SHADOW_MAPS.GetDimensions(bytes);
    return firstMap < bytes / (VirtualShadowMapWords * 4u);
}

float VirtualShadowSlopeDivisor(float value) {
    return abs(value) >= VirtualShadowMinSlopeDivisor
               ? value
               : (value < 0.0 ? -VirtualShadowMinSlopeDivisor : VirtualShadowMinSlopeDivisor);
}

// 면 위에서 mip의 texel 하나를 옮길 때마다 맵의 깊이가 바뀌는 양이다. local은 맵의 원점(지역 광원은 광원)에서 잰 점이다.
float2 VirtualShadowDepthSlope(VirtualShadowClipRows projection, bool clipmap, uint mip, float3 local, float3 normal) {
    const float3 axisX = float3(projection.rows[0].x, projection.rows[1].x, projection.rows[2].x);
    const float3 axisY = float3(projection.rows[0].y, projection.rows[1].y, projection.rows[2].y);
    const float lengthX = length(axisX);
    const float lengthY = length(axisY);
    // 축의 방향과 법선의 내적을 축의 길이로 한 번 더 나눈 것이다. ndc 1만큼 옮길 때의 값이 된다.
    const float2 along = float2(dot(normal, axisX) / (lengthX * lengthX), dot(normal, axisY) / (lengthY * lengthY));
    float2 slope;
    if (clipmap) {
        const float3 axisZ = float3(projection.rows[0].z, projection.rows[1].z, projection.rows[2].z);
        const float depthScale = length(axisZ);
        slope = -along * depthScale / VirtualShadowSlopeDivisor(dot(normal, axisZ) / depthScale);
    } else {
        // 깊이는 near / w다. 면 위에서 1 / w는 ndc의 일차식이다.
        slope = along * projection.rows[3].z / VirtualShadowSlopeDivisor(dot(normal, local));
    }

    // ndc의 y는 위가 크고 texel의 y는 아래가 크다.
    return slope * float2(2.0, -2.0) / float(VirtualShadowMapTexels >> mip);
}

// 광원의 첫 맵 번호 firstMap에서 그림자를 한 번 읽는다. lightKind는 ForwardLightKind*다.
VirtualShadowSample SampleVirtualShadow(uint firstMap, uint lightKind, VirtualShadowQuery query) {
    VirtualShadowSample result;
    result.found = false;
    result.occluded = false;
    result.distance = 0.0;
    if (!HasVirtualShadowMap(firstMap)) {
        return result;
    }

    const VirtualShadowPageMap first = LoadVirtualShadowMap(firstMap);
    const bool clipmap = (first.flags & VirtualShadowMapClipmap) != 0u;
    float3 position = query.position;
    if (query.pushes) {
        // 원근 화면은 카메라에서 멀수록 화소가 커지므로 거리에 비례해 민다.
        const bool orthographicView = (first.flags & VirtualShadowMapOrthographicView) != 0u;
        const float bias = LoadVirtualShadowMapFloat(firstMap, VirtualShadowMapNormalBias) *
                           (orthographicView ? 1.0 : length(query.position + query.levelOffset));
        position += query.normal * max(bias, VirtualShadowMinNormalBias);
    }

    const float3 mapPosition = position + query.mapOffset;
    uint map = SelectVirtualShadowMap(firstMap, first, lightKind, position + query.levelOffset, mapPosition,
                                      query.coarse ? (int)VirtualShadowFirstCoarseStep : VirtualShadowAnyLevel);
    VirtualShadowClipRows projection = LoadVirtualShadowClipRows(map);
    VirtualShadowPoint place = ProjectToVirtualShadow(projection, clipmap, mapPosition);
    if (!place.inside) {
        return result;
    }

    uint mip = 0u;
    if (!clipmap) {
        mip = query.coarse ? VirtualShadowMipCount - 1u
                           : VirtualShadowLocalMip(firstMap, first.firstMip, place.w,
                                                   VirtualShadowPixelSizeAt(firstMap, first, query.viewDepth));
    }

    const VirtualShadowPageMap data = LoadVirtualShadowMap(map);
    const uint2 page = uint2(place.texel) >> (VirtualShadowPageShift + mip);
    const uint entry = VIRTUAL_SHADOW_MAPS.Load((data.table + VirtualShadowCellOf(data.firstMip, mip, page)) * 4u);
    if ((entry & VirtualShadowTableAny) == 0u) {
        return result;
    }

    // 이 단계에 페이지가 없으면 표가 성긴 단계의 페이지를 가리킨다.
    const uint coarser = (entry >> VirtualShadowTableStepShift) & VirtualShadowTableStepMask;
    if ((entry & VirtualShadowTableHere) == 0u) {
        if (clipmap) {
            // 단계마다 깊이의 범위가 달라 그 단계의 맵으로 다시 옮긴다.
            map += coarser;
            projection = LoadVirtualShadowClipRows(map);
            place = ProjectToVirtualShadow(projection, clipmap, mapPosition);
        } else {
            mip += coarser;
        }
    }

    const float2 texel = place.texel / float(1u << mip);
    const uint2 poolPage = uint2((entry >> VirtualShadowTablePageXShift) & VirtualShadowTablePageMask,
                                 (entry >> VirtualShadowTablePageYShift) & VirtualShadowTablePageMask);
    const uint2 poolTexel =
        poolPage * VirtualShadowPageTexels + (uint2(texel) & (VirtualShadowPageTexels - 1u));
    const float stored =
        asfloat(VIRTUAL_SHADOW_POOL.Load(int4(int2(poolTexel), int(VirtualShadowPoolDynamicLayer), 0)));
    result.found = true;
    // 0은 아무것도 그려지지 않은 texel이다.
    if (!(stored > 0.0)) {
        return result;
    }

    const float depthScale = length(float3(projection.rows[0].z, projection.rows[1].z, projection.rows[2].z));
    const float nearPlane = projection.rows[3].z;
    const float2 slope =
        VirtualShadowDepthSlope(projection, clipmap, mip, mapPosition - projection.origin, query.normal);
    const float maxBias =
        VirtualShadowMaxSlopeBias * (clipmap ? depthScale : nearPlane / (place.w * place.w));
    const float bias =
        min(VirtualShadowSlopeBiasScale * max(dot(slope, floor(texel) + 0.5 - texel), 0.0), maxBias);
    result.occluded = stored > place.depth + bias;
    if (result.occluded) {
        const float behind = clipmap ? (stored - place.depth) / depthScale : place.w - nearPlane / stored;
        result.distance = max(behind, 0.0);
    }

    return result;
}
