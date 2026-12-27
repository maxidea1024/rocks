// rect light의 모양이다(Docs/Design/Renderer 32.14절 RS9e2b — UE 5.8 RectLight.ush FRect·GetRect). 텍스처를 읽지 않아
// 조명과 광선 추적 그림자(RayTracing/RayShadowSampling.rsh)가 같이 쓴다.
#pragma once

// barn door를 계산하는 cos 하한(UE 0.035 — 88°보다 열리면 가림 없음)과 0 나눔 방지 값(UE 0.0001·0.001)이다.
static const float RectLightBarnCosThreshold = 0.035;
static const float RectLightBarnMinLength = 0.0001;
static const float RectLightBarnMinCosEta = 0.001;
// 음영점이 면 앞에 있어야 하는 거리(UE IntegrateBxDF Distance > 0.001)다.
static const float RectLightMinDistance = 0.001;

// UE FRect다: origin은 음영점 → (보이는) 사각형 중심, axisX·axisY·axisZ는 (가로, 세로, 면 법선 — 광원 데이터
// direction), extent는 보이는 반 크기다.
//
// fullExtent·offset은 원래(가리기 전) 반 크기와 보이는 중심의 원래 좌표 offset(UE FullExtent·Offset — texture
// UV용), atlas*는 source texture 슬롯(UV offset·scale, 최대 mip — 무효면 texture 없음, 32.14.5절 RS9e2c)이다.
struct RectLightRect {
    float3 origin;
    float3 axisX;
    float3 axisY;
    float3 axisZ;
    float2 extent;
    float2 fullExtent;
    float2 offset;
    float2 atlasUvOffset;
    float2 atlasUvScale;
    float atlasMaxMip;
};

// UE GetRect(bComputeVisibleRect 참)다: barn door가 가린 만큼 사각형을 줄이고 중심을 옮긴다.
RectLightRect MakeRectLightRect(float3 toLight, float3 direction, float3 tangent, float halfWidth, float halfHeight,
                                float barnCosAngle, float barnLength, float4 atlasUv, float atlasMaxMip) {
    RectLightRect rect;
    rect.origin = toLight;
    rect.axisY = tangent;
    rect.axisZ = direction;
    rect.axisX = cross(rect.axisY, rect.axisZ);
    rect.extent = float2(halfWidth, halfHeight);
    rect.fullExtent = rect.extent;
    rect.offset = float2(0.0, 0.0);
    rect.atlasUvOffset = atlasUv.xy;
    rect.atlasUvScale = atlasUv.zw;
    rect.atlasMaxMip = atlasMaxMip;
    if (barnCosAngle > RectLightBarnCosThreshold) {
        const float3 lightDpDv = -rect.axisY;
        const float3 lightDpDu = -rect.axisX;
        const float2 lightExtent = float2(halfWidth, halfHeight);
        float3 shadingPoint = float3(dot(rect.axisX, toLight), dot(rect.axisY, toLight), dot(rect.axisZ, toLight));
        const float cosTheta = barnCosAngle;
        const float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
        const float barnDepth = min(shadingPoint.z, cosTheta * barnLength);
        const float ratio = barnDepth / max(RectLightBarnMinLength, cosTheta * barnLength);
        const float barnSide = sinTheta * barnLength * ratio;
        // HLSL sign은 int를 돌려준다.
        const float2 signs = float2(sign(shadingPoint.xy));
        shadingPoint.xy = signs * max(abs(shadingPoint.xy), lightExtent + barnSide.xx);
        const float3 corner = float3(signs * (lightExtent + barnSide.xx), barnDepth);
        const float3 projected = shadingPoint - corner;
        const float cosEta = max(projected.z, RectLightBarnMinCosEta);
        const float2 tanEta = abs(projected.xy) / cosEta;
        const float2 shadowSide = barnDepth * tanEta;
        const float2 minXY = clamp(-lightExtent + (shadowSide - barnSide.xx) * max(0.0, -signs), -lightExtent,
                                   lightExtent);
        const float2 maxXY = clamp(lightExtent - (shadowSide - barnSide.xx) * max(0.0, signs), -lightExtent,
                                   lightExtent);
        const float2 offset = 0.5 * (minXY + maxXY);
        rect.extent = 0.5 * (maxXY - minXY);
        rect.origin = rect.origin + lightDpDu * offset.x + lightDpDv * offset.y;
        rect.offset = -offset;
    }

    return rect;
}

// UE IsRectVisible와 IntegrateBxDF의 면 앞 거리 조건이다.
bool RectLightVisible(RectLightRect rect) {
    return rect.extent.x != 0.0 && rect.extent.y != 0.0 && dot(rect.axisZ, rect.origin) > RectLightMinDistance;
}
