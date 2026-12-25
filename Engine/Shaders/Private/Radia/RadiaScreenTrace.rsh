// 화면의 깊이로 광선을 추적하고 지난 프레임의 장면 색을 읽는다(Docs/Design/Renderer 37.5m절 4·37.5o절 5.3, UE
// LumenScreenTracing.ush·HZBTracing.ush). 화면 probe와 반사가 함께 쓴다. RadiaProbeCommon.rsh의 파라미터에서 sceneDepth,
// radiaClosestHzb, radiaPreviousSceneColor, radiaPreviousSceneDepth, sceneVelocity를 쓰고, root 상수는 추적하는 CS의
// 뜻이다.
//
// 단계 L은 한 변이 2^L픽셀인 칸이다. 0은 장면 깊이, 그 위는 가장 가까운 깊이의 HZB에서 mip L − 1이다.
//
// 사용 예:
//   const RadiaScreenTrace trace = TraceRadiaScreen(start, direction, maxDistance);
//   if (trace.found) {
//       const float3 position = ScreenToTranslatedWorld(viewRectMin + trace.pixel, trace.deviceZ);
//       const RadiaReprojection past = ReprojectRadiaSurface(trace.pixel, position, ConvertFromDeviceZ(trace.deviceZ));
//       found = ReadRadiaPreviousScene(trace.pixel, past, noise, radiance);
//   }
#pragma once

#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Common/SceneDepthPosition.rsh"
#include "/Engine/Private/Radia/RadiaProbeReprojection.rsh"

// 칸의 경계를 넘을 때 더 나아가는 거리(픽셀)다.
static const float RadiaScreenTraceNudge = 0.01;
// 가까운 평면까지 가지 않게 줄인다.
static const float RadiaScreenTraceNearScale = 0.95;
// 두께와 지난 깊이를 견줄 때 잡음으로 허용 오차를 이 사이에서 바꾼다.
static const float2 RadiaHistoryToleranceRange = float2(0.5, 2.0);

struct RadiaScreenTrace {
    bool found;
    // 멈춘 자리까지의 거리(cm)다.
    float distanceAlong;
    // 맞은 픽셀과 그 깊이다.
    float2 pixel;
    float deviceZ;
};

// 화면 가장자리 20%에서 0으로 줄어든다.
float RadiaScreenVignette(float2 uv) {
    const float2 edge = saturate(abs(uv * 2.0 - 1.0) * 5.0 - 4.0);
    return saturate(1.0 - dot(edge, edge));
}

float RadiaClosestDepth(uint2 cell, uint level) {
    float deviceZ = 0.0;
    if (level == 0u) {
        deviceZ = sceneDepth.Load(int3(int2(viewRectMin) + int2(cell), 0));
    } else {
        deviceZ = radiaClosestHzb.Load(int3(int2(cell), int(level) - 1));
    }

    return deviceZ;
}

RadiaScreenTrace TraceRadiaScreen(float3 start, float3 direction, float maxDistance) {
    RadiaScreenTrace trace;
    trace.found = false;
    trace.distanceAlong = 0.0;
    trace.pixel = float2(0.0, 0.0);
    trace.deviceZ = 0.0;

    // 카메라 쪽으로 오는 광선은 가까운 평면 앞에서 끝낸다.
    const float startDepth = mul(float4(start, 1.0), translatedWorldToView).z;
    const float towardCamera = -mul(float4(direction, 0.0), translatedWorldToView).z;
    float reach = maxDistance;
    if (towardCamera > 0.0) {
        reach = min(reach, max(startDepth - nearPlane, 0.0) * RadiaScreenTraceNearScale / max(towardCamera, 1.0e-6));
    }

    const float4 clipStart = mul(float4(start, 1.0), translatedWorldToClip);
    const float4 clipEnd = mul(float4(start + direction * reach, 1.0), translatedWorldToClip);
    const float3 first = float3(RadiaScreenUv(clipStart) * renderSize, clipStart.z / max(clipStart.w, 1.0e-6));
    const float3 last = float3(RadiaScreenUv(clipEnd) * renderSize, clipEnd.z / max(clipEnd.w, 1.0e-6));
    const float3 along = last - first;
    const bool inside = all(first.xy >= 0.0) && all(first.xy < renderSize) && startDepth > 0.0 && reach > 0.0;
    if (inside) {
        // 축과 나란한 광선은 아주 작은 기울기로 본다.
        const float3 safe = float3(abs(along.x) < 1.0e-6 ? 1.0e-6 : along.x, abs(along.y) < 1.0e-6 ? 1.0e-6 : along.y,
                                   abs(along.z) < 1.0e-12 ? 1.0e-12 : along.z);
        const float3 inverse = 1.0 / safe;
        const float2 forward = float2(safe.x > 0.0 ? 1.0 : 0.0, safe.y > 0.0 ? 1.0 : 0.0);
        const float2 nudge = (forward * 2.0 - 1.0) * RadiaScreenTraceNudge;
        // 화면을 나가는 때다.
        const float2 leave = (forward * renderSize - first.xy) * inverse.xy;
        const float ending = saturate(min(leave.x, leave.y));
        uint width = 0u;
        uint height = 0u;
        radiaClosestHzb.GetDimensions(width, height);
        const uint lastLevel = max(firstbithigh(max(width, height)), 1u);

        float time = 0.0;
        // 마지막으로 표면 앞에 있던 때다.
        float visible = 0.0;
        uint level = 1u;
        bool stopped = false;
        [loop]
        for (uint stepIndex = 0u; stepIndex < RadiaProbeRoot.probeControl.z && time < ending && !stopped;
             ++stepIndex) {
            const float2 at = clamp(first.xy + along.xy * time + nudge, float2(0.0, 0.0), renderSize - 0.5);
            const float rayZ = first.z + along.z * time;
            const float cellSize = float(1u << level);
            const uint2 cell = uint2(at / cellSize);
            const float2 crossing = ((float2(cell) + forward) * cellSize + nudge - first.xy) * inverse.xy;
            const float nextCell = max(min(crossing.x, crossing.y), time);
            const float surfaceZ = RadiaClosestDepth(cell, level);
            // reversed-Z라 큰 쪽이 앞이다.
            if (rayZ > surfaceZ) {
                visible = time;
                const float surfaceTime = (surfaceZ - first.z) * inverse.z;
                if (safe.z < 0.0 && surfaceTime < nextCell) {
                    time = max(surfaceTime, time);
                    if (level == 0u) {
                        trace.found = true;
                        trace.deviceZ = surfaceZ;
                        stopped = true;
                    } else {
                        --level;
                    }
                } else {
                    time = nextCell;
                    level = min(level + 1u, lastLevel);
                }
            } else if (level > 0u) {
                --level;
            } else {
                // 물체의 두께 안이면 맞은 것이고, 더 뒤면 그 물체의 뒤로 들어간 것이라 알 수 없다.
                const float rayDepth = ConvertFromDeviceZ(rayZ);
                const float behind = rayDepth - ConvertFromDeviceZ(surfaceZ);
                trace.found = behind < RadiaProbeRoot.probeScreen.x * rayDepth;
                trace.deviceZ = surfaceZ;
                stopped = true;
            }
        }

        if (!stopped) {
            visible = min(time, ending);
        }

        // 화면에서 나아간 비율을 거리로 바꾼다. 원근에서는 clip w의 역수가 고르게 바뀐다.
        const float reached = trace.found ? time : visible;
        const float weighted = reached * clipStart.w;
        trace.distanceAlong = reach * saturate(weighted / max((1.0 - reached) * clipEnd.w + weighted, 1.0e-6));
        trace.pixel = clamp(first.xy + along.xy * reached + nudge, float2(0.0, 0.0), renderSize - 0.5);
    }

    return trace;
}

// 맞은 표면의 밝기다. 지난 화면에서 같은 표면을 찾지 못하면 거짓이다.
bool ReadRadiaPreviousScene(float2 pixel, RadiaReprojection past, float noise, out float3 radiance) {
    radiance = float3(0.0, 0.0, 0.0);
    bool found = false;
    const float vignette = min(RadiaScreenVignette(pixel * invRenderSize), RadiaScreenVignette(past.uv));
    if (all(past.uv >= 0.0) && all(past.uv < 1.0) && vignette > noise) {
        uint width = 0u;
        uint height = 0u;
        radiaPreviousSceneDepth.GetDimensions(width, height);
        const int2 texel = int2(past.uv * float2(float(width), float(height)));
        const float stored = radiaPreviousSceneDepth.Load(int3(texel, 0));
        const float tolerance = RadiaProbeRoot.probeScreen.y *
                                lerp(RadiaHistoryToleranceRange.x, RadiaHistoryToleranceRange.y, noise);
        if (stored > 0.0 && abs(stored - past.depth) < tolerance * past.depth) {
            const float4 placed = RadiaProbeRoot.probePreviousColor;
            const float2 colorUv = past.uv * placed.xy + placed.zw;
            const float3 color =
                radiaPreviousSceneColor.SampleLevel(radiaPreviousSceneColorSampler, colorUv, 0.0).rgb;
            // 유한하지 않은 값과 음수는 0이다.
            radiance = -min(-color, 0.0) * RadiaProbeRoot.probeScale.y;
            found = true;
        }
    }

    return found;
}
