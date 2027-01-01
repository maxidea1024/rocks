// 지역 광원(spot, point, rect)의 가상 그림자 맵 안에서 광선 여러 개를 따라간다(Docs/Design/VirtualShadows 10.4절). 광선
// 하나의 규칙과 include 전에 정할 이름은 VirtualShadowRays.rsh와 같다.
//
// 사용 예:
//   const VirtualShadowTraceResult shadow =
//       TraceLocalVirtualShadow(map - 1u, light.kind, sourceRadius, viewDepth, query);
//
// 식의 CPU 쪽은 Renderer/VirtualShadowLocalRays.h다. 한쪽만 바꾸면 시험이 뜻을 잃는다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowRays.rsh"

// 광선의 길이는 광원까지의 거리 × 0.75 × min(1.5 / (cos + cot(0.03) × sin), 1)이다. 광원에서 본 광선의 각이 커지면
// 그림자 맵으로 어림한 광선이 휜다.
static const float VirtualShadowLocalRayScale = 0.75;
static const float VirtualShadowLocalRayStretch = 1.5;
static const float VirtualShadowLocalRayCotangent = 33.3233327;
// 광원보다 가까운 표면에서 광원의 원판이 반구를 넘지 않게 한다.
static const float VirtualShadowMaxLocalSinRadius = 0.999;
// 가려진 뒤를 이어 볼 때의 한도를 광선이 지나는 깊이로 나눈 것이다.
static const float VirtualShadowLocalExtrapolation = 0.05;
// 기울기 치우침의 한도를 화소의 반폭으로 나눈 것과, 화소의 반폭의 하한(cm)이다.
static const float VirtualShadowMaxLocalSlopeBias = 50.0;
static const float VirtualShadowMinLocalResolution = 0.1;

// clip 좌표를 (mip 0의 texel, 맵의 깊이)로 옮긴다.
float3 VirtualShadowPlaceOf(float4 clip) {
    return float3((float2(clip.x, -clip.y) / clip.w * 0.5 + 0.5) * float(VirtualShadowMapTexels), clip.z / clip.w);
}

// 끝이 가까운 면을 넘지 않게 남길 길이의 몫이다. from은 가까운 면보다 멀다.
float VirtualShadowKeptShare(float from, float to, float nearPlane) {
    return to < nearPlane ? (from - nearPlane) / (from - to) : 1.0;
}

VirtualShadowRay MakeLocalVirtualShadowRay(uint map, uint mip, float4 from, float4 to, float share) {
    VirtualShadowRay ray = (VirtualShadowRay)0;
    ray.map = map;
    ray.mip = mip;
    ray.start = VirtualShadowPlaceOf(from);
    ray.step = VirtualShadowPlaceOf(lerp(from, to, share)) - ray.start;
    // 광원에 가까운 큰 면에서는 광선이 맵의 축으로는 멀어질 수 있다. 한도는 크기만 쓴다.
    ray.slopeLimit = VirtualShadowLocalExtrapolation * abs(ray.step.z);
    return ray;
}

// 표면 위에서, 광선의 시작점이 읽는 texel의 가운데까지 깊이가 바뀌는 만큼이다. local은 광원에서 잰 표면의 점이다.
float VirtualShadowLocalSlopeBias(VirtualShadowRay ray, VirtualShadowClipRows projection, float3 local,
                                  float3 normal, float limit) {
    if (any(ray.start.xy < 0.0) || any(ray.start.xy >= float(VirtualShadowMapTexels))) {
        return 0.0;
    }

    const VirtualShadowTableEntry entry = FindVirtualShadowTableEntry(
        LoadVirtualShadowMap(ray.map), ray.mip, uint2(ray.start.xy) >> (VirtualShadowPageShift + ray.mip));
    const uint mip = ray.mip + entry.coarser;
    const float2 slope = VirtualShadowDepthSlope(projection, false, mip, local, normal);
    const float2 center = 0.5 - frac(ray.start.xy / float(1u << mip));
    return entry.found ? min(VirtualShadowSlopeBiasScale * max(dot(slope, center), 0.0), limit) : 0.0;
}

// 지역 광원의 그림자다. firstMap은 광원의 첫 맵 번호, sourceRadius는 광원의 반지름(cm), viewDepth는 화소의 화면
// 깊이(cm)다. 광원의 가까운 면 안의 점은 막히지 않은 것이다.
VirtualShadowTraceResult TraceLocalVirtualShadow(uint firstMap, uint lightKind, float sourceRadius, float viewDepth,
                                                 VirtualShadowTraceQuery query) {
    VirtualShadowTraceResult result;
    result.visibility = 1.0;
    result.distance = 0.0;
    if (!HasVirtualShadowMap(firstMap)) {
        return result;
    }

    // 광원의 맵들은 원점, 가까운 면, mip의 범위와 치우침이 같다.
    const VirtualShadowPageMap first = LoadVirtualShadowMap(firstMap);
    const VirtualShadowClipRows firstRows = LoadVirtualShadowClipRows(firstMap);
    const float nearPlane = firstRows.rows[3].z;
    const float3 lightPosition = firstRows.origin;
    const bool spot = lightKind == ForwardLightKindSpot;
    const float3 local = query.position - lightPosition;
    const uint localMap = firstMap + (spot ? 0u : PointShadowFace(local));
    const float depth = VirtualShadowClipOf(localMap, query.position).w;
    if (depth < nearPlane) {
        return result;
    }

    const float pixelSize = VirtualShadowPixelSizeAt(firstMap, first, viewDepth);
    const uint mip = VirtualShadowLocalMip(firstMap, first.firstMip, depth, pixelSize);
    const float resolution =
        max(0.5 * pixelSize * exp2(LoadVirtualShadowMapFloat(firstMap, VirtualShadowMapBias)),
            VirtualShadowMinLocalResolution);
    const float distance2 = dot(local, local);
    const float distanceToLight = sqrt(distance2);
    const float maxBias = VirtualShadowMaxLocalSlopeBias * resolution * nearPlane / distance2;
    const float sinRadius = min(sourceRadius / distanceToLight, VirtualShadowMaxLocalSinRadius);
    // 크기가 없는 광원은 광선의 앞부분을 볼 것이 없다.
    const uint samples = sourceRadius > 0.0 ? query.samples : 0u;
    const float3 axis = -local / distanceToLight;
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(axis, tangent, bitangent);
    const float2 slope = -float2(dot(query.normal, tangent), dot(query.normal, bitangent)) /
                         VirtualShadowSlopeDivisor(dot(query.normal, axis));
    // 흩뜨린 시작점을 표면만큼 올리는 거리의 한도다. 광원을 지나치지 않는다.
    const float maxLift = min(VirtualShadowMaxLocalSlopeBias * 2.0 * resolution, 0.5 * distanceToLight);

    uint misses = 0u;
    uint count = 0u;
    float distanceSum = 0.0;
    [loop] while (count < query.rays) {
        const float2 turn = R2Sequence(count);
        const float2 disk = ConcentricSquareToDisk(frac(query.lightNoise + turn)) * sinRadius;
        const float sine2 = dot(disk, disk);
        const float cosine = sqrt(1.0 - sine2);
        const float3 direction = tangent * disk.x + bitangent * disk.y + axis * cosine;
        const float2 offset = (frac(query.texelNoise + turn) - 0.5) * 2.0 * resolution;
        const float lift = min(VirtualShadowSlopeBiasScale * max(dot(slope, offset), 0.0), maxLift);
        const float3 begin = query.position + tangent * offset.x + bitangent * offset.y + axis * lift;
        const float stretch =
            VirtualShadowLocalRayStretch / (cosine + VirtualShadowLocalRayCotangent * sqrt(sine2));
        const float reach = distanceToLight * VirtualShadowLocalRayScale * min(stretch, 1.0);
        const float3 from = begin + direction * min(query.push, reach);
        const float3 to = begin + direction * reach;

        const uint homeMap = firstMap + (spot ? 0u : PointShadowFace(from - lightPosition));
        const uint farMap = firstMap + (spot ? 0u : PointShadowFace(to - lightPosition));
        const VirtualShadowClipRows homeRows = LoadVirtualShadowClipRows(homeMap);
        const float4 homeFrom = VirtualShadowClipOf(homeRows, from);
        const float4 homeTo = VirtualShadowClipOf(homeRows, to);
        VirtualShadowRayHit found = (VirtualShadowRayHit)0;
        // 시작점이 가까운 면 안이면 막을 것이 없다.
        if (homeFrom.w >= nearPlane) {
            float share = VirtualShadowKeptShare(homeFrom.w, homeTo.w, nearPlane);
            float4 farFrom = homeFrom;
            float4 farTo = homeTo;
            bool crosses = false;
            if (farMap != homeMap) {
                const VirtualShadowClipRows farRows = LoadVirtualShadowClipRows(farMap);
                farFrom = VirtualShadowClipOf(farRows, from);
                farTo = VirtualShadowClipOf(farRows, to);
                crosses = farFrom.w >= nearPlane;
                // 두 맵을 같은 걸음으로 따라가야 하므로 함께 줄인다.
                share = crosses ? min(share, VirtualShadowKeptShare(farFrom.w, farTo.w, nearPlane)) : share;
            }

            VirtualShadowRay home = MakeLocalVirtualShadowRay(homeMap, mip, homeFrom, homeTo, share);
            // 흩뜨린 시작점은 원뿔의 가장자리를 조금 넘을 수 있다.
            if (spot) {
                home.start.xy = clamp(home.start.xy, 0.0, float(VirtualShadowMapTexels - 1u));
            }

            const float bias = VirtualShadowLocalSlopeBias(home, homeRows, local, query.normal, maxBias);
            home.start.z += bias;
            VirtualShadowRay ray = home;
            if (crosses) {
                ray = MakeLocalVirtualShadowRay(farMap, mip, farFrom, farTo, share);
                ray.start.z += bias;
            }

            found = TraceVirtualShadowRay(ray, home, crosses, samples,
                                          frac(query.stepNoise + float(count) * VirtualShadowGoldenStep));
            // 두 깊이의 비가 광원에서 잰 거리의 비다.
            distanceSum += found.hit ? length(from - lightPosition) * max(1.0 - found.startDepth / found.depth, 0.0)
                                     : 0.0;
        }

        misses += found.hit ? 0u : 1u;
        ++count;
        if (count < query.rays && VirtualShadowRaysSettled(count - 1u, misses)) {
            break;
        }
    }

    result.visibility = float(misses) / float(count);
    result.distance = distanceSum / float(max(count - misses, 1u));
    return result;
}
