// 광선 위에서 국소 광원의 빛을 산란할 자리를 고르는 분포다(Docs/Design/RayScene 13.10절, UE Light/PathTracing*Light.ush의
// PrepareLightVolumeSample). 광원에서 본 각도로 고르게 나누면(equi-angular) 거리²에 반비례하는 빛이 상쇄된다. 거리²에
// 반비례하지 않는 감쇠는 구간에서 고르게 고른다.
//
// 구간은 빛이 닿을 수 있는 곳만 남긴다: 감쇠 반지름의 구, 스폿의 원뿔, 사각 광원의 앞면과 barn door. 거리는 모두 cm이고,
// 광선이 광원에 가장 가까운 자리에서 잰다. 멀리서 온 광선도 정밀도를 잃지 않는다.
//
// include하기 전에 PathTracingLights.rsh의 조건이 필요하다.
//
// 사용 예:
//   const PathLightSegment segment = MakePathLightSegment(light, start, direction, float2(0.0, reach));
//   if (segment.estimate > 0.0) { float pdf; const float along = SamplePathLightSegment(segment, random, pdf); }
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/PathTracing/PathTracingLights.rsh"

// 광원을 바로 지나는 광선도 이만큼(cm) 떨어진 것으로 보고 고른다. 답은 바뀌지 않는다.
static const float PathLightSegmentMinHeight = 0.01;
// 사각 광원의 면에서 이만큼(cm) 떨어진 곳부터 고른다(UE).
static const float PathLightSegmentRectLift = 0.001;

struct PathLightSegment {
    // 이 구간에서 산란할 빛의 어림이다. 0이면 빛이 닿지 않는다.
    float estimate;
    // 광원에 가장 가까운 자리의 광선 위의 거리와, 거기서 광원까지의 거리다. height가 0이면 고르게 고른다.
    float closest;
    float height;
    // 가장 가까운 자리에서 잰 구간과, 광원에서 본 그 각도(radian)다.
    float2 range;
    float angle;
};

// 구간을 한 면의 앞쪽으로 줄인다. distance는 가장 가까운 자리에서 면까지의 앞쪽 거리, slope는 광선을 따라 그 거리가 느는 비율이다.
void ClipPathRange(inout float2 range, float distance, float slope) {
    if (slope > 0.0) {
        range.x = max(range.x, -distance / slope);
    } else if (slope < 0.0) {
        range.y = min(range.y, -distance / slope);
    } else if (distance < 0.0) {
        range.y = range.x;
    }
}

// 구간을 스폿의 바깥 원뿔 안으로 줄인다. nearest는 광원에서 본 가장 가까운 자리이고 direction에 수직이다. axis는 빛이 나아가는 쪽이다.
void ClipPathRangeToCone(inout float2 range, float3 nearest, float3 direction, float3 axis, float cosine) {
    const float square = cosine * cosine;
    const float along = dot(direction, axis);
    const float depth = dot(nearest, axis);
    // 원뿔의 면은 curve t² + 2 along depth t + (depth² − square h²) = 0의 근이다.
    const float raw = along * along - square;
    const float curve = abs(raw) < 1.0e-7 ? -1.0e-7 : raw;
    const float inside = square * (depth * depth + curve * dot(nearest, nearest));
    const float root = sqrt(max(inside, 0.0));
    const float first = (-along * depth + root) / curve;
    const float second = (-along * depth - root) / curve;
    if (curve > 0.0) {
        // 광선이 앞과 뒤의 원뿔을 모두 지난다. 앞의 것만 남긴다.
        range = along > 0.0 ? float2(max(range.x, first), range.y) : float2(range.x, min(range.y, second));
    } else if (inside > 0.0 && depth - along * along * depth / curve > 0.0) {
        range = float2(max(range.x, first), min(range.y, second));
    } else {
        range.y = range.x;
    }
}

// 구간에서 가장 밝은 스폿의 감쇠다. 0이면 원뿔에 닿지 않는다.
float LargestPathSpotMask(ForwardLight light, float3 nearest, float3 direction, float3 axis) {
    const float along = dot(direction, axis);
    const float depth = dot(nearest, axis);
    const float heightSquared = dot(nearest, nearest);
    const float cosine =
        depth > 0.0 && heightSquared > 0.0 ? sqrt(depth * depth / heightSquared + along * along) : abs(along);
    const float opened = saturate((cosine - light.cosOuterCone) * light.invCosConeDifference);
    return opened * opened;
}

// 사각 광원의 앞면과 barn door가 여는 쪽이다. barn door는 반대쪽 모서리와 날개의 끝을 잇는 면으로 줄인다(UE).
void ClipPathRangeToRect(inout float2 range, ForwardLight light, float3 nearest, float3 direction) {
    const float3 front = -light.direction;
    ClipPathRange(range, dot(nearest, front) - PathLightSegmentRectLift, dot(direction, front));
    if (light.rectBarnCosAngle > RectLightBarnCosThreshold) {
        const float3 sides[2] = {cross(light.tangent, light.direction), light.tangent};
        const float2 halfSize = float2(light.sourceRadius, light.sourceLength);
        const float sine = sqrt(saturate(1.0 - light.rectBarnCosAngle * light.rectBarnCosAngle));
        const float rise = light.rectBarnLength * light.rectBarnCosAngle;
        [unroll]
        for (uint index = 0u; index < 2u; ++index) {
            const float extent = index == 0u ? halfSize.x : halfSize.y;
            const float width = 2.0 * extent + light.rectBarnLength * sine;
            const float3 upper = front * width + sides[index] * rise;
            const float3 lower = front * width - sides[index] * rise;
            ClipPathRange(range, dot(nearest + sides[index] * extent, upper), dot(direction, upper));
            ClipPathRange(range, dot(nearest - sides[index] * extent, lower), dot(direction, lower));
        }
    }
}

// span은 광선의 시작에서 잰, 볼륨이 있는 구간이다.
PathLightSegment MakePathLightSegment(ForwardLight light, float3 start, float3 direction, float2 span) {
    const float3 toLight = light.position - start;
    PathLightSegment segment = (PathLightSegment)0;
    segment.closest = dot(toLight, direction);
    const float3 nearest = direction * segment.closest - toLight;
    const float heightSquared = dot(nearest, nearest);
    const float reachSquared = 1.0 / max(light.invRadius * light.invRadius, 1.0e-20) - heightSquared;
    if (light.kind == ForwardLightKindDirectional || (light.channels & ForwardPrimitiveLightingChannels) == 0u ||
        reachSquared <= 0.0) {
        return segment;
    }

    const float reach = sqrt(reachSquared);
    float power = Luminance(light.color);
    float2 range = float2(max(span.x - segment.closest, -reach), min(span.y - segment.closest, reach));
    if (light.kind == ForwardLightKindSpot) {
        if (light.cosOuterCone > 0.0) {
            ClipPathRangeToCone(range, nearest, direction, -light.direction, light.cosOuterCone);
        }

        power *= LargestPathSpotMask(light, nearest, direction, -light.direction);
    } else if (light.kind == ForwardLightKindRect) {
        ClipPathRangeToRect(range, light, nearest, direction);
        power *= 4.0 * light.sourceRadius * light.sourceLength;
    }

    segment.range = range;
    if (range.x < range.y) {
        if (light.falloffExponent == 0.0) {
            segment.height = max(sqrt(heightSquared), PathLightSegmentMinHeight);
            // 두 끝의 각도를 따로 구해 빼면 먼 구간에서 정밀도가 모자란다.
            segment.angle = atan2(segment.height * (range.y - range.x),
                                  segment.height * segment.height + range.x * range.y);
            segment.estimate = power * segment.angle / segment.height;
        } else {
            segment.estimate = power * (range.y - range.x);
        }
    }

    return segment;
}

// 광선의 시작에서 잰 거리를 고른다. pdf는 1/cm다. estimate가 0인 구간에는 부르지 않는다.
float SamplePathLightSegment(PathLightSegment segment, float random, out float pdf) {
    float along = lerp(segment.range.x, segment.range.y, random);
    pdf = 1.0 / (segment.range.y - segment.range.x);
    if (segment.height > 0.0) {
        // tan(시작의 각 + 고른 각) × height다.
        float sine;
        float cosine;
        sincos(random * segment.angle, sine, cosine);
        const float turned = (segment.range.x * cosine + segment.height * sine) * segment.height /
                             (segment.height * cosine - segment.range.x * sine);
        along = clamp(turned, segment.range.x, segment.range.y);
        pdf = segment.height / (segment.angle * (segment.height * segment.height + along * along));
    }

    return segment.closest + along;
}
