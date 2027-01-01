// 가상 그림자 맵 안에서 광선을 따라가 광원의 면이 얼마나 가려졌는지 구한다(Docs/Design/VirtualShadows 6.2절, 10.2절).
// 광선 하나와 방향광의 묶음이 여기 있고, 지역 광원의 묶음은 VirtualShadowLocalRays.rsh에 있다.
// 광원이 크면 그림자의 가장자리가 멀수록 번진다. 한 번 읽는 함수는 VirtualShadowSampling.rsh의 SampleVirtualShadow다.
//
// include하기 전에 VIRTUAL_SHADOW_MAPS와 VIRTUAL_SHADOW_POOL을 정한다(VirtualShadowSampling.rsh와 같다). compute
// 셰이더에서만 쓴다.
//
// 사용 예(방향광):
//   VirtualShadowTraceQuery query;
//   query.position = start.position;
//   ...
//   const VirtualShadowTraceResult shadow = TraceDirectionalVirtualShadow(map - 1u, light.direction, radius, query);
//
// 식의 CPU 쪽은 Renderer/VirtualShadowRays.h다. 한쪽만 바꾸면 시험이 뜻을 잃는다.
#pragma once

#include "/Engine/Private/Math/LowDiscrepancy.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowSampling.rsh"
#include "/Engine/Public/ShaderFeatures.rsh"

// 저장된 표면과 광선의 깊이를 견줄 때, 한 걸음 동안 광선이 움직인 깊이에 곱하는 값이다. 조금 크게 잡아 숫자의 오차로
// 표면을 놓치지 않는다.
static const float VirtualShadowRayTolerance = 1.05;
// 방향광의 광선이 가는 거리를 카메라까지의 거리로 나눈 것이다. CPU 쪽은 VirtualShadowDirectionalRayLength다.
static const float VirtualShadowDirectionalRayScale = 1.5;
// 가려진 뒤를 앞의 기울기로 이어 볼 때, 광선 전체에서 바뀔 수 있는 깊이(cm)의 한도다.
static const float VirtualShadowMaxExtrapolation = 5.0;
// 흩뜨린 자리의 깊이를 고칠 때 쓰는 표면의 기울기의 한도다. 맵 전체의 폭을 1로 한 자리마다의 깊이다.
static const float VirtualShadowMaxDitherSlope = 0.05;
// 받는 곳 mask를 쓰는 맵에서 투과하는 표면의 광선이 기울 수 있는 sin이다. 이보다 기울면 옆으로 128 texel을 넘어, 화소가
// 켜지 않은 페이지를 읽는다(6.4절).
static const float VirtualShadowMaskedSinRadius = 0.02;

// 광선마다 표본의 자리를 옮기는 황금비의 소수부다.
static const float VirtualShadowGoldenStep = 0.61803398875;

// 그림자 맵 하나를 지나는 광선이다. 자리는 (mip 0의 texel, 맵의 깊이)다.
struct VirtualShadowRay {
    uint map;
    uint mip;
    bool clipmap;
    float3 start;
    float3 step;
    float slopeLimit;
    // 맵의 깊이를 cm로 바꾸는 배율이다. 방향광에서만 뜻이 있다.
    float depthScale;
    // 같은 점의 위치와 맵에서의 자리다. 성긴 단계의 맵으로 옮길 때 기준이 된다.
    float3 anchorPosition;
    float3 anchor;
};

struct VirtualShadowRayHit {
    bool hit;
    // 막은 표면의 깊이와, 같은 맵에서 광선이 시작한 깊이다.
    float depth;
    float startDepth;
};

struct VirtualShadowTraceQuery {
    // 광선이 떠나는 점(셰이더의 원점에서 잰 cm)과 그 면의 법선이다.
    float3 position;
    float3 normal;
    // 카메라에서 화면의 표면까지의 거리(cm)다. 방향광의 단계는 이것으로 고른다. position은 법선 쪽으로 민 점이라, 그
    // 거리로 고르면 화소가 요청한 단계와 어긋날 수 있다.
    float surfaceDistance;
    // 광선의 앞부분에서 건너뛰는 거리(cm)다.
    float push;
    // 투과하는 표면이 얼룩지지 않게 넓히는 광원의 크기(sin)다. 0이면 넓히지 않는다.
    float widenedSinRadius;
    // 화소마다의 난수다: 광원의 면 위의 점, texel 흩뜨리기, 표본의 자리.
    float2 lightNoise;
    float2 texelNoise;
    float stepNoise;
    // 광선의 수와 광선마다의 표본 수다. 둘 다 1 이상이다.
    uint rays;
    uint samples;
};

struct VirtualShadowTraceResult {
    // 막히지 않은 광선의 비율이다.
    float visibility;
    // 막은 물체까지의 거리(cm)의 평균이다. 막히지 않았으면 0이다.
    float distance;
};

// 광선 위 한 자리에서 저장된 깊이를 읽는다. 맵 밖이거나 페이지가 없으면 거짓이다. 아무것도 없는 texel은 아주 먼 깊이다.
bool LoadVirtualShadowRayDepth(VirtualShadowRay ray, VirtualShadowPageMap data, float2 texel, out float depth) {
    depth = 0.0;
    if (any(texel < 0.0) || any(texel >= float(VirtualShadowMapTexels))) {
        return false;
    }

    const uint2 page = uint2(texel) >> (VirtualShadowPageShift + ray.mip);
    const VirtualShadowTableEntry entry = FindVirtualShadowTableEntry(data, ray.mip, page);
    if (!entry.found) {
        return false;
    }

    if (ray.clipmap && entry.coarser > 0u) {
        // 단계마다 깊이의 범위가 다르다. 그 단계에서 읽고, 광선이 시작한 단계의 깊이로 되돌린다.
        const VirtualShadowClipRows coarse = LoadVirtualShadowClipRows(ray.map + entry.coarser);
        const VirtualShadowPoint moved = ProjectToVirtualShadow(coarse, true, ray.anchorPosition);
        const float2 coarseTexel = moved.texel + (texel - ray.anchor.xy) / float(1u << entry.coarser);
        const uint2 coarsePage = VirtualShadowCoarserPage(page, entry.coarser, texel, coarseTexel);
        const float stored =
            LoadVirtualShadowPoolDepth(entry.poolPage, VirtualShadowTexelInPage(coarseTexel, coarsePage));
        const float coarseScale = length(float3(coarse.rows[0].z, coarse.rows[1].z, coarse.rows[2].z));
        depth = ray.anchor.z + (stored - moved.depth) * (ray.depthScale / coarseScale);
    } else {
        const uint mip = ray.mip + entry.coarser;
        const uint2 texelInPage = VirtualShadowTexelInPage(texel / float(1u << mip), page >> entry.coarser);
        depth = LoadVirtualShadowPoolDepth(entry.poolPage, texelInPage);
    }

    return true;
}

// 광선 하나가 막혔는가다. 먼 곳에서 표면 쪽으로 오면서 견준다. 표본은 표면 근처가 촘촘하다. samples가 0이면 시작점만
// 본다.
//
// 광선이 두 맵에 걸치면 crosses가 참이고 ray는 끝의 맵, home은 시작점의 맵에 옮긴 같은 광선이다. ray의 맵을 벗어나면
// home으로 옮기고 되돌아가지 않는다.
VirtualShadowRayHit TraceVirtualShadowRay(VirtualShadowRay ray, VirtualShadowRay home, bool crosses, uint samples,
                                          float stepNoise) {
    VirtualShadowPageMap data = LoadVirtualShadowMap(ray.map);
    VirtualShadowRayHit result;
    result.hit = false;
    result.depth = 0.0;
    result.startDepth = 0.0;
    // 지금까지 본 마지막 표면과 그 기울기다.
    bool hasSurface = false;
    float surfaceDepth = 0.0;
    float surfaceTime = 0.0;
    float slope = 0.0;
    float previousDepth = 0.0;
    [loop] for (uint index = 0u; index <= samples && !result.hit; ++index) {
        const float remaining = 1.0 - (float(index + 1u) - stepNoise) / float(max(samples, 1u));
        const float time = index == samples ? 0.0 : remaining * remaining;
        float3 place = ray.start + ray.step * time;
        float stored = 0.0;
        bool found = LoadVirtualShadowRayDepth(ray, data, place.xy, stored);
        if (!found && crosses) {
            crosses = false;
            ray = home;
            data = LoadVirtualShadowMap(ray.map);
            // 깊이를 재는 축이 바뀌어 앞의 기울기는 뜻이 없다.
            slope = ray.slopeLimit;
            place = ray.start + ray.step * time;
            found = LoadVirtualShadowRayDepth(ray, data, place.xy, stored);
        }

        if (!found) {
            continue;
        }

        if (!hasSurface) {
            hasSurface = true;
            surfaceDepth = stored;
            surfaceTime = time;
            result.hit = stored > place.z;
            result.depth = stored;
        } else {
            const float tolerance = abs(place.z - previousDepth) * VirtualShadowRayTolerance;
            float compared = stored;
            if (stored - place.z > tolerance) {
                // 광선보다 훨씬 앞에 있는 다른 물체다. 그 뒤가 비었는지 알 수 없으므로 앞서 본 표면을 이어서 견준다.
                compared = surfaceDepth + slope * (time - surfaceTime);
            } else if (stored != surfaceDepth) {
                slope = clamp((stored - surfaceDepth) / (time - surfaceTime), -ray.slopeLimit, ray.slopeLimit);
                surfaceDepth = stored;
                surfaceTime = time;
            }

            const float behind = compared - place.z;
            result.hit = behind > 0.0 && behind < tolerance;
            result.depth = compared;
        }

        previousDepth = place.z;
    }

    result.startDepth = ray.start.z;
    return result;
}

// 광선을 더 쏘지 않아도 되는가다. 이웃한 화소들이 첫 광선에서 모두 막히지 않았거나, 둘째 광선부터 모두 막혀 있을 때다.
// wave 연산이 없는 형식은 늘 거짓이고 끝까지 쏜다.
bool VirtualShadowRaysSettled(uint ray, uint misses) {
#if ROCKS_FEATURE_WAVE_OPERATIONS
    return (ray == 0u && WaveActiveAllTrue(misses == 1u)) || (ray >= 1u && WaveActiveAllTrue(misses == 0u));
#else
    return false;
#endif
}

// 방향광의 그림자다. firstMap은 광원의 첫 맵 번호, toLight는 빛이 오는 쪽(단위 벡터), sinRadius는 광원의 각반지름의
// sin이다. 맵이 점을 담지 않으면 막히지 않은 것이다.
VirtualShadowTraceResult TraceDirectionalVirtualShadow(uint firstMap, float3 toLight, float sinRadius,
                                                       VirtualShadowTraceQuery query) {
    VirtualShadowTraceResult result;
    result.visibility = 1.0;
    result.distance = 0.0;
    if (!HasVirtualShadowMap(firstMap)) {
        return result;
    }

    // 화면의 표면에서 단계를 고르고, 시작점에 페이지가 없으면 성긴 단계로 옮긴다. 광선 전체를 그 단계에서 따라간다.
    const VirtualShadowPageMap first = LoadVirtualShadowMap(firstMap);
    const bool orthographicView = (first.flags & VirtualShadowMapOrthographicView) != 0u;
    uint map = firstMap + VirtualShadowClipmapStep(firstMap, first.stepsLeft, query.surfaceDistance, orthographicView,
                                                   VirtualShadowAnyLevel);
    VirtualShadowClipRows projection = LoadVirtualShadowClipRows(map);
    VirtualShadowPoint anchor = ProjectToVirtualShadow(projection, true, query.position);
    if (!anchor.inside) {
        return result;
    }

    VirtualShadowPageMap data = LoadVirtualShadowMap(map);
    const VirtualShadowTableEntry entry =
        FindVirtualShadowTableEntry(data, 0u, uint2(anchor.texel) >> VirtualShadowPageShift);
    if (entry.found && entry.coarser > 0u) {
        map += entry.coarser;
        data = LoadVirtualShadowMap(map);
        projection = LoadVirtualShadowClipRows(map);
        anchor = ProjectToVirtualShadow(projection, true, query.position);
    }

    VirtualShadowRay ray;
    ray.map = map;
    ray.mip = 0u;
    ray.clipmap = true;
    ray.depthScale = length(float3(projection.rows[0].z, projection.rows[1].z, projection.rows[2].z));
    ray.slopeLimit = VirtualShadowMaxExtrapolation * ray.depthScale;
    ray.anchorPosition = query.position;
    ray.anchor = float3(anchor.texel, anchor.depth);

    // 흩뜨리는 폭이 거리에 따라 매끄럽게 바뀌어 단계의 경계가 보이지 않는다. 직교 화면의 치우침은 화소 크기에 맞는 단계다.
    const float bias = LoadVirtualShadowMapFloat(firstMap, VirtualShadowMapBias);
    const float ditherWidth = (orthographicView ? 1.0 : query.surfaceDistance) * exp2(bias - float(data.level));
    const float slopeLimit = VirtualShadowMaxDitherSlope / float(VirtualShadowMapTexels);
    const float2 slope = clamp(
        VirtualShadowDepthSlope(projection, true, 0u, query.position - projection.origin, query.normal), -slopeLimit,
        slopeLimit);

    const float widened = data.mask != VirtualShadowNone ? min(query.widenedSinRadius, VirtualShadowMaskedSinRadius)
                                                         : query.widenedSinRadius;
    const float radius = max(sinRadius, widened);
    const float reach = VirtualShadowDirectionalRayScale * query.surfaceDistance;
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(toLight, tangent, bitangent);

    uint misses = 0u;
    uint count = 0u;
    float distanceSum = 0.0;
    [loop] while (count < query.rays) {
        const float2 turn = R2Sequence(count);
        const float2 disk = ConcentricSquareToDisk(frac(query.lightNoise + turn)) * radius;
        const float3 direction = normalize(toLight + tangent * disk.x + bitangent * disk.y);
        const VirtualShadowPoint from = ProjectToVirtualShadow(projection, true, query.position + direction * query.push);
        const VirtualShadowPoint to =
            ProjectToVirtualShadow(projection, true, query.position + direction * (query.push + reach));
        // 시작점을 texel 하나 안팎으로 흩뜨린다. 옮긴 자리의 표면이 더 높을 수 있으므로 그만큼 광원 쪽으로 올린다. 건너뛴
        // 거리가 이미 올린 만큼은 뺀다.
        const float2 offset = (frac(query.texelNoise + turn) - 0.5) * ditherWidth;
        const float lift = max(VirtualShadowSlopeBiasScale * max(dot(slope, offset), 0.0) - query.push * ray.depthScale,
                               0.0);
        ray.start = float3(from.texel + offset, from.depth + lift);
        ray.step = float3(to.texel - from.texel, to.depth - from.depth);
        const VirtualShadowRayHit found = TraceVirtualShadowRay(
            ray, ray, false, query.samples, frac(query.stepNoise + float(count) * VirtualShadowGoldenStep));
        if (found.hit) {
            distanceSum += max(found.depth - found.startDepth, 0.0) / ray.depthScale;
        } else {
            ++misses;
        }

        ++count;
        if (count < query.rays && VirtualShadowRaysSettled(count - 1u, misses)) {
            break;
        }
    }

    result.visibility = float(misses) / float(count);
    result.distance = distanceSum / float(max(count - misses, 1u));
    return result;
}
