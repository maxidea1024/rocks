// surface cache 페이지를 얼마나 급하게 다시 비출지 정한다(Docs/Design/Renderer 37.5h절 4.2 — UE LumenSceneLighting.usf
// GetPriorityBucketIndex). CPU 짝은 Renderer/RadiaLightingUpdate.h다.
//
// include하기 전에 파라미터 묶음이 radiaCards, radiaCardPages, Buffer<float4> radiaLightingViews를 선언해야 한다.
#pragma once

#include "/Engine/Private/Radia/RadiaCardCommon.rsh"
#include "/Engine/Private/Radia/RadiaCardPageCommon.rsh"
#include "/Engine/Shared/RadiaLightingLayout.h"

// 카드 가운데를 view의 카메라에 상대적인 world로 옮긴다.
float3 RadiaCardFromView(RadiaCardData card, uint view) {
    const uint base = view * RadiaLightingViewFloat4Count;
    const float3 high = radiaLightingViews.Load(base + RadiaLightingViewCameraHigh).xyz;
    const float3 low = radiaLightingViews.Load(base + RadiaLightingViewCameraLow).xyz;
    precise const float3 relative = (card.originHigh - high) + (card.originLow - low);
    return relative;
}

// 카드 평면 공간의 상자에서 view의 카메라까지의 거리(cm)다.
float RadiaBoxDistance(RadiaCardData card, float3 center, float3 halfSize, uint view) {
    const float3 camera = RadiaWorldToCard(card, -RadiaCardFromView(card, view));
    return length(max(abs(camera - center) - halfSize, 0.0));
}

// 상자가 view의 절두체(여유 포함) 안에 걸치는가다.
bool RadiaBoxNearFrustum(RadiaCardData card, float3 center, float3 halfSize, uint view) {
    const float3 placed = RadiaCardFromView(card, view) + RadiaCardToWorld(card, center);
    const uint base = view * RadiaLightingViewFloat4Count + RadiaLightingViewPlanes;
    bool inside = true;
    [unroll]
    for (uint index = 0u; index < RadiaLightingViewPlaneCount; ++index) {
        const float4 plane = radiaLightingViews.Load(base + index);
        const float radius = dot(abs(RadiaWorldToCard(card, plane.xyz)), halfSize);
        inside = inside && dot(plane.xyz, placed) + plane.w >= -radius;
    }

    return inside;
}

// 페이지가 갱신되는 속도(0–2)다. inverseExtent = 1 ÷ 첫 clipmap의 반 크기(cm)다.
float RadiaUpdateSpeed(RadiaCardData card, RadiaCardPageData page, uint viewCount, float inverseExtent) {
    // 페이지가 덮는 카드 평면의 상자다(v는 아래쪽이 +다).
    const float2 low = (page.cardRect.xy * 2.0 - 1.0) * card.halfExtent.xy;
    const float2 high = (page.cardRect.zw * 2.0 - 1.0) * card.halfExtent.xy;
    const float2 middle = 0.5 * (low + high);
    const float3 center = float3(middle.x, -middle.y, 0.0);
    const float3 halfSize = float3(0.5 * (high - low), card.halfExtent.z);
    float closest = 100000000.0;
    bool nearFrustum = false;
    [loop]
    for (uint view = 0u; view < viewCount; ++view) {
        closest = min(closest, RadiaBoxDistance(card, center, halfSize, view));
        nearFrustum = RadiaBoxNearFrustum(card, center, halfSize, view) || nearFrustum;
    }

    return (nearFrustum ? 2.0 : 1.0) / (1.0 + closest * inverseExtent);
}

// 급한 순서의 칸이다(0이 가장 급하다). frames는 마지막으로 비춘 뒤의 프레임 수(1 이상)다.
uint RadiaUpdateBucket(uint frames, float speed) {
    const float importance = log2(max(4.0 * float(frames) * speed, 1.0));
    const float last = float(RadiaLightingBucketCount - 1u);
    return uint(last - clamp(importance, 0.0, last));
}
