// 한 화소의 계단 가장자리를 찾아 양쪽으로 따라가는 함수다(Docs/Design/Renderer 54.2절 7항·54.4절 3항 — UE 5.8
// TSRSpatialAntiAliasing.ush FindBrowsingDirection·BrowseNeighborhoodBilinear, FXAA와 같은 탐색). 비교하는 값은
// include하는 쪽이 정한다: 공간 AA는 LDR 휘도, 재투영 field는 device Z다.
//
// 사용 예(include 앞에 값 함수를 둔다):
//   float SuperResolutionEdgeValue(int2 pixel) { return tsrEdgeLuma.Load(int3(SuperResolutionClamp(pixel), 0)); }
//   #define SUPER_RESOLUTION_EDGE_STEPS 8
//   #include "/Engine/Private/PostProcess/SuperResolution/SuperResolutionEdge.rsh"
#pragma once

#include "/Engine/Private/PostProcess/SuperResolution/SuperResolutionField.rsh"

// 가운데 화소의 가장자리다.
struct SuperResolutionEdgeSite {
    // 가운데 값과 가장자리 건너 이웃의 값이다.
    float own;
    float other;
    // 가장자리를 따라가는 + 방향과 가장자리 건너는 방향이다.
    int2 direction;
    int2 side;
    // 이웃과 이어지지 않는 점(잡음)일수록 크다.
    float noise;
};

SuperResolutionEdgeSite SuperResolutionFindEdge(int2 pixel) {
    const float c = SuperResolutionEdgeValue(pixel);
    const float n = SuperResolutionEdgeValue(pixel + int2(0, -1));
    const float s = SuperResolutionEdgeValue(pixel + int2(0, 1));
    const float e = SuperResolutionEdgeValue(pixel + int2(1, 0));
    const float w = SuperResolutionEdgeValue(pixel + int2(-1, 0));
    const float ne = SuperResolutionEdgeValue(pixel + int2(1, -1));
    const float nw = SuperResolutionEdgeValue(pixel + int2(-1, -1));
    const float se = SuperResolutionEdgeValue(pixel + int2(1, 1));
    const float sw = SuperResolutionEdgeValue(pixel + int2(-1, 1));
    const float rowC = abs(0.5 * (e + w) - c);
    const float columnC = abs(0.5 * (n + s) - c);
    const float rows = abs(0.5 * (ne + nw) - n) + rowC + abs(0.5 * (se + sw) - s);
    const float columns = abs(0.5 * (ne + se) - e) + columnC + abs(0.5 * (nw + sw) - w);
    const float diffN = abs(n - c);
    const float diffS = abs(s - c);
    const float diffE = abs(e - c);
    const float diffW = abs(w - c);

    // 가로 변동이 크면 가장자리가 세로로 놓였다.
    const bool vertical = rows > columns;
    SuperResolutionEdgeSite site;
    site.own = c;
    site.direction = vertical ? int2(0, 1) : int2(1, 0);
    site.side = int2(0, diffN > diffS ? -1 : 1);
    site.other = diffN > diffS ? n : s;
    if (vertical) {
        site.side = int2(diffW > diffE ? -1 : 1, 0);
        site.other = diffW > diffE ? w : e;
    }

    site.noise = max(saturate(2.0 * rowC - max(diffE, diffW)), saturate(2.0 * columnC - max(diffN, diffS)));
    return site;
}

// direction 쪽으로 limit 화소까지 간다. 가운데와 건너 이웃의 평균에서 벗어나면 멈춘다.
SuperResolutionEdgeSearch SuperResolutionBrowseEdge(int2 pixel, SuperResolutionEdgeSite site, int2 direction,
                                                    uint limit) {
    const float middle = 0.5 * (site.own + site.other);
    const float range = 0.25 * abs(site.other - site.own);
    const float towardEdge = site.other > site.own ? 1.0 : -1.0;
    SuperResolutionEdgeSearch result;
    result.steps = 0.0;
    result.intoEdge = false;
    result.intoOwn = false;
    [unroll] for (uint index = 1u; index <= SUPER_RESOLUTION_EDGE_STEPS; ++index) {
        const bool stopped = result.intoEdge || result.intoOwn || index > limit;
        const int2 at = pixel + direction * int(index);
        const float along = 0.5 * (SuperResolutionEdgeValue(at) + SuperResolutionEdgeValue(at + site.side));
        const float delta = (along - middle) * towardEdge;
        result.intoEdge = result.intoEdge || (!stopped && delta > range);
        result.intoOwn = result.intoOwn || (!stopped && delta < -range);
        result.steps += stopped || abs(delta) > range ? 0.0 : 1.0;
    }

    return result;
}
