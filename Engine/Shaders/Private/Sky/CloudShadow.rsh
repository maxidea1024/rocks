#include "/Engine/Generated/RendererShaders/SkyAtmosphereConstants.rsh"
#include "/Engine/Private/Sky/CloudCoordinates.rsh"

// 주 태양의 직사광만 감쇠한다. 위치는 표면 또는 안개 격자의 translated world(cm)다.
float CloudSunVisibility(float3 translated, float3 lightDirection) {
    const float3 sun = atmosphereLight0Direction.xyz;
    const float strength = saturate(atmosphereCloudMotion.z);
    [branch]
    if (strength <= 0.0 || dot(sun, lightDirection) < 0.99999) {
        return 1.0;
    }

    const float3 delta = translated * 0.01;
    const float height = (CloudCameraMeters().z + delta.z - atmosphereCloudLayer.x * 0.01) /
                         (atmosphereCloudLayer.y * 0.01);
    if (height >= 1.0) {
        return 1.0;
    }

    const float2 offset = atmosphereCloudProjection.zw + delta.xy - CloudSunSlope() * delta.z;
    const float2 uv = offset / (CloudTexelMeters * atmosphereCloudMotion.w) + 0.5;
    const float edge = max(abs(uv.x - 0.5), abs(uv.y - 0.5));
    const float fade = 1.0 - smoothstep(0.44, 0.495, edge);
    const float4 tau = cloudShadow.SampleLevel(cloudShadowSampler, saturate(uv), 0.0);
    // 아래쪽부터 구름 높이 0, 1/4, 1/2, 3/4의 누적 광학 깊이다. 윗면의 광학 깊이는 0이다.
    const float4 weight = saturate(1.0 - abs(saturate(height) * 4.0 - float4(0.0, 1.0, 2.0, 3.0)));
    const float transmission = exp(-dot(tau, weight));
    return lerp(1.0, transmission, strength * fade * smoothstep(0.025, 0.12, sun.z));
}
