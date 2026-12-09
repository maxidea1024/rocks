// UI liquid glass 모양 함수다(Docs/Design/UiToolkit 43.2·43.7절). UiGlass.rsf가 쓰고 LQ4 거리장
// 모양도 같은 접기를 쓴다. CPU 기준은 UiRender/GlassShading.h(SampleGlassShape·SampleGlassGroup)이고
// 식이 같아야 한다.

#pragma once

// 섞은 법선이 이보다 짧으면(두 모양 사이 안장점) 앞 모양 법선을 쓴다(GlassMinNormalLength).
static const float GlassMinNormalLength = 1.0e-6;

// 반경 radius 모서리의 superellipse 지수다(43.2절 — GlassEffectiveSmoothing·GlassCornerExponent).
// 곡선이 (1 + s)r 뻗을 자리가 없으면 s를 줄여 원·캡슐은 원호가 된다.
float GlassCornerExponent(float smoothing, float radius, float halfShort) {
    const float effective = radius > 0.0 ? saturate(min(smoothing, halfShort / radius - 1.0)) : 0.0;
    return 2.0 + 3.0 * effective;
}

// 크기 size(왼쪽 위 원점) 둥근 상자의 부호 있는 거리(안쪽 음수)와 바깥 법선이다(43.2절 —
// SampleGlassShape). radii는 왼쪽 위부터 시계 방향이고 짧은 변의 반으로 자른다.
float GlassBoxDistance(float2 local, float2 size, float4 radii, float smoothing, out float2 normal) {
    const float2 halfSize = size * 0.5;
    const float2 centered = local - halfSize;
    const float2 side = float2(centered.x < 0.0 ? -1.0 : 1.0, centered.y < 0.0 ? -1.0 : 1.0);
    const float top = centered.x < 0.0 ? radii.x : radii.y;
    const float bottom = centered.x < 0.0 ? radii.w : radii.z;
    const float halfShort = min(halfSize.x, halfSize.y);
    const float radius = min(centered.y < 0.0 ? top : bottom, halfShort);
    const float exponent = GlassCornerExponent(smoothing, radius, halfShort);
    const float2 q = abs(centered) - (halfSize - radius);
    if (q.x > 0.0 && q.y > 0.0) {
        const float scale = max(q.x, q.y);
        // 모서리 구간에서 q는 양수다. abs는 FXC의 음수 밑 pow 경고(X3571)를 피한다.
        const float2 unit = abs(q / scale);
        const float sum = pow(unit.x, exponent) + pow(unit.y, exponent);
        normal = side * normalize(pow(unit, (exponent - 1.0).xx));
        return scale * pow(sum, 1.0 / exponent) - radius;
    }

    normal = q.x > q.y ? float2(side.x, 0.0) : float2(0.0, side.y);
    return max(q.x, q.y) - radius;
}

// 합친 모양의 거리·법선·불투명도다(43.7절 1 — SampleGlassGroup의 한 걸음).
struct GlassMerged {
    float distance;
    float2 normal;
    float opacity;
};

// 앞(접은) 모양 a에 모양 b(거리·법선·불투명도)를 다항 smooth min(합칠 거리 k, 0이면 min)으로 접는다.
GlassMerged GlassMerge(GlassMerged a, float distance, float2 normal, float opacity, float k) {
    const float h = k > 0.0 ? saturate(0.5 + 0.5 * (distance - a.distance) / k)
                            : (a.distance <= distance ? 1.0 : 0.0);
    const float2 blended = lerp(normal, a.normal, h);
    const float blendedLength = length(blended);
    GlassMerged merged;
    merged.distance = lerp(distance, a.distance, h) - k * h * (1.0 - h);
    merged.normal = blendedLength >= GlassMinNormalLength ? blended / blendedLength : a.normal;
    merged.opacity = lerp(opacity, a.opacity, h);
    return merged;
}
