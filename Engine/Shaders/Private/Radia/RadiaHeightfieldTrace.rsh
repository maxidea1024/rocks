// 지형 하나의 카드 깊이를 높이로 보고 광선을 추적한다(Docs/Design/Renderer 37.5s절 5 — UE LumenSoftwareRayTracing.ush
// ConeTraceHeightfieldSimple). 늘 있는 가장 거친 페이지를 읽으므로 화면이 고운 페이지를 부르고 버려도 맞은 자리가 바뀌지 않는다.
//
// include하기 전에 RadiaCardPageLocation.rsh의 버퍼 둘과 Texture2D<float4> radiaSurfaceDepth, DistanceFieldObjectTrace.rsh의
// 자원을 선언해야 한다.
//
// 사용 예(position은 카메라에 상대적인 world, cm):
//   RadiaHeightfieldTracing tracing;
//   ... // atlasSize, steps, bias
//   const RadiaHeightfieldHit hit =
//       TraceRadiaHeightfield(card, cameraPositionHigh, cameraPositionLow, start, direction, 0.0, 1000.0, tracing);
//   if (hit.found && hit.frontFace) {
//       normal = RadiaHeightfieldNormal(card, cameraPositionHigh, cameraPositionLow,
//                                       start + direction * hit.distanceAlong, tracing.atlasSize);
//   }
#pragma once

#include "/Engine/Private/DistanceField/DistanceFieldObjectTrace.rsh"
#include "/Engine/Private/Radia/RadiaCardPageLocation.rsh"

// 표면이 있는 texel의 무게가 이보다 작으면 높이가 없는 자리다.
static const float RadiaHeightfieldMinimumWeight = 1.0e-3;

struct RadiaHeightfieldTracing {
    // atlas 한 변의 texel 수다.
    float atlasSize;
    // 상자를 지나는 구간을 나누는 걸음 수다(1 이상).
    uint steps;
    // 시작에서 texel 크기의 이 배수까지는 표면을 위에서 아래로 뚫는 것만 맞은 것으로 본다. 카드의 높이는 texel 사이를 잇는
    // 평면이라 표면에서 시작한 광선이 그 아래에 있을 수 있다.
    float bias;
};

struct RadiaHeightfieldHit {
    bool found;
    // 위에서 아래로 뚫었는가다. 거짓이면 지형을 아래에서 본 것이라 읽을 빛이 없다.
    bool frontFace;
    // 광선의 시작에서 맞은 자리까지의 거리(cm)다.
    float distanceAlong;
};

struct RadiaHeightfieldPoint {
    bool found;
    // 카드 평면 공간의 z(cm)다.
    float height;
};

// 광선 위의 한 자리와, 거기서 표면까지의 높이 차이다(양수면 표면보다 위).
struct RadiaHeightfieldStep {
    bool found;
    float time;
    float gap;
};

float3 RadiaHeightfieldLocal(RadiaCardData card, float3 cameraHigh, float3 cameraLow, float3 position) {
    precise const float3 relative = (cameraHigh - card.originHigh) + ((cameraLow - card.originLow) + position);
    return RadiaWorldToCard(card, relative);
}

// 카드 평면 공간의 xy에 있는 표면의 높이다. 찍지 않은 texel(구멍, 카드의 둘레)은 빼고 섞는다.
RadiaHeightfieldPoint LoadRadiaHeightfield(RadiaCardData card, float2 position, float atlasSize) {
    const RadiaPageLocation location = LocateRadiaCardPage(card, position, false, (1.0 / atlasSize).xx);
    float depth = 0.0;
    float weight = 0.0;
    [branch]
    if (location.found) {
        const float2 texel = location.atlasUv * atlasSize - 0.5;
        const float2 corner = floor(texel);
        const float2 fraction = texel - corner;
        [unroll]
        for (uint index = 0u; index < 4u; ++index) {
            const uint2 offset = uint2(index & 1u, index >> 1u);
            const float value = radiaSurfaceDepth.Load(int3(int2(corner) + int2(offset), 0)).x;
            const float share = (offset.x != 0u ? fraction.x : 1.0 - fraction.x) *
                                (offset.y != 0u ? fraction.y : 1.0 - fraction.y) * (value < 1.0 ? 1.0 : 0.0);
            depth += value * share;
            weight += share;
        }
    }

    RadiaHeightfieldPoint result;
    result.found = weight > RadiaHeightfieldMinimumWeight;
    result.height = card.halfExtent.z * (1.0 - 2.0 * depth / max(weight, RadiaHeightfieldMinimumWeight));
    return result;
}

RadiaHeightfieldStep StepRadiaHeightfield(RadiaCardData card, float3 start, float3 direction, float time,
                                          float atlasSize) {
    const float3 position = start + direction * time;
    const RadiaHeightfieldPoint surface = LoadRadiaHeightfield(card, position.xy, atlasSize);
    RadiaHeightfieldStep result;
    result.found = surface.found;
    result.time = time;
    result.gap = position.z - surface.height;
    return result;
}

// 두 자리를 잇는 선과 표면을 잇는 선이 만나는 거리다. 두 gap의 부호가 달라야 한다.
float RadiaHeightfieldCrossing(RadiaHeightfieldStep previous, RadiaHeightfieldStep next) {
    const float change = previous.gap - next.gap;
    const float share = abs(change) > 1.0e-6 ? saturate(previous.gap / change) : 0.0;
    return lerp(previous.time, next.time, share);
}

// 지형 카드 하나를 [from, to](cm)에서 추적한다. 카메라의 위치는 두 float이고, start는 거기에 상대적인 world다. direction은
// 단위 벡터다.
RadiaHeightfieldHit TraceRadiaHeightfield(RadiaCardData card, float3 cameraHigh, float3 cameraLow, float3 start,
                                          float3 direction, float from, float to, RadiaHeightfieldTracing tracing) {
    RadiaHeightfieldHit hit;
    hit.found = false;
    hit.frontFace = false;
    hit.distanceAlong = to;
    const float3 localStart = RadiaHeightfieldLocal(card, cameraHigh, cameraLow, start);
    const float3 localDirection = RadiaWorldToCard(card, direction);
    const float2 interval = DistanceFieldBoxInterval(localStart, localDirection, card.halfExtent, to);
    const float first = max(interval.x, from);
    const float last = interval.y;
    [branch]
    if (card.visible && first < last) {
        // 카드의 texelSize는 texel의 반이다.
        const float texel = 2.0 * card.texelSize;
        const float nearEnd = min(tracing.bias * texel, last);
        RadiaHeightfieldStep previous =
            StepRadiaHeightfield(card, localStart, localDirection, first, tracing.atlasSize);
        [branch]
        if (first < nearEnd) {
            const RadiaHeightfieldStep next =
                StepRadiaHeightfield(card, localStart, localDirection, nearEnd, tracing.atlasSize);
            if (previous.found && next.found && previous.gap > 0.0 && next.gap <= 0.0) {
                hit.found = true;
                hit.frontFace = true;
                hit.distanceAlong = RadiaHeightfieldCrossing(previous, next);
            }

            previous = next;
        }

        const float stride = max(texel, (last - previous.time) / float(tracing.steps));
        [loop]
        for (uint index = 0u; index < tracing.steps && !hit.found && previous.time < last; ++index) {
            // 마지막 걸음은 구간의 끝을 본다.
            const float time = index + 1u == tracing.steps ? last : min(previous.time + stride, last);
            const RadiaHeightfieldStep next =
                StepRadiaHeightfield(card, localStart, localDirection, time, tracing.atlasSize);
            if (previous.found && next.found && (previous.gap > 0.0) != (next.gap > 0.0)) {
                hit.found = true;
                hit.frontFace = previous.gap > 0.0;
                hit.distanceAlong = RadiaHeightfieldCrossing(previous, next);
            }

            previous = next;
        }
    }

    return hit;
}

// 한 축으로 texel 하나씩 떨어진 두 자리의 높이로 구한 기울기다. 표면이 없는 쪽은 가운데의 높이를 쓴다. axis는 (1, 0)이나
// (0, 1)이다.
float RadiaHeightfieldSlope(RadiaCardData card, float2 position, float height, float2 axis, float atlasSize) {
    const float texel = 2.0 * card.texelSize;
    const float along = dot(position, axis);
    const float limit = dot(card.halfExtent.xy, axis);
    const float upper = min(along + texel, limit);
    const float lower = max(along - texel, -limit);
    const RadiaHeightfieldPoint above = LoadRadiaHeightfield(card, position + axis * (upper - along), atlasSize);
    const RadiaHeightfieldPoint below = LoadRadiaHeightfield(card, position + axis * (lower - along), atlasSize);
    const float rise = (above.found ? above.height : height) - (below.found ? below.height : height);
    const float run = (above.found ? upper : along) - (below.found ? lower : along);
    return run > 0.0 ? rise / max(run, 1.0e-4) : 0.0;
}

// 표면의 위쪽 world 법선이다. position은 맞은 자리(카메라에 상대적인 world)다.
float3 RadiaHeightfieldNormal(RadiaCardData card, float3 cameraHigh, float3 cameraLow, float3 position,
                              float atlasSize) {
    const float3 local = RadiaHeightfieldLocal(card, cameraHigh, cameraLow, position);
    const float2 inside = clamp(local.xy, -card.halfExtent.xy, card.halfExtent.xy);
    const float slopeX = RadiaHeightfieldSlope(card, inside, local.z, float2(1.0, 0.0), atlasSize);
    const float slopeY = RadiaHeightfieldSlope(card, inside, local.z, float2(0.0, 1.0), atlasSize);
    return normalize(RadiaCardToWorld(card, float3(-slopeX, -slopeY, 1.0)));
}
