// CoC 타일 하나를 어떻게 모을지 정한다(Docs/Design/Renderer 51.5.7절 PP2b — UE DOFGatherTileSuggest.ush). gather와
// postfilter가 같이 쓴다. 층 번호는 C++ DepthOfFieldLayer다.
#pragma once

#include "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldCommon.rsh"

static const int DepthOfFieldLayerForeground = 0;
static const int DepthOfFieldLayerHoleFilling = 1;
static const int DepthOfFieldLayerSlightOutOfFocus = 2;
static const int DepthOfFieldLayerBackground = 3;

// 이보다 작은 흐림은 전체 해상도 약한 흐림이 맡는다(UE kMaxSlightOutOfFocusCocRadius). 층의 불투명도는 1 작은
// 반경에서 이 값까지 올라간다.
static const float DepthOfFieldSlightRadius = 3.0;
static const float DepthOfFieldMinGatherRadius = 2.0;
// 타일 안 CoC가 큰 반경의 이 비율 안에서만 다르면 같은 값으로 본다.
static const float DepthOfFieldSameCocError = 0.05;

struct DepthOfFieldTileGather {
    // 거짓이면 이 층에 모을 것이 없다.
    bool gathers;
    // 타일이 닿는 모든 CoC가 거의 같다(색 평균만으로 된다).
    bool sameCoc;
    // 커널 반경(가장 큰 |CoC|)과 카메라에 가장 가까운 CoC다.
    float radius;
    float closest;
    // 배경만: 중심에 닿을 수 있는 가장 작은 CoC다.
    float intersectable;
};

// foreground = (최소, 최대, 0, 0), background = (최대, 최소, 0보다 큰 최소, 보수 거리) 타일 texel이다.
DepthOfFieldTileGather DepthOfFieldPlanTile(int layer, float4 foreground, float4 background) {
    float smallest = -foreground.y;
    float largest = -foreground.x;
    float closest = foreground.x;
    float intersectable = DepthOfFieldUnreachable;
    if (layer == DepthOfFieldLayerBackground) {
        smallest = background.y;
        largest = background.x;
        closest = background.y;
        intersectable = background.z;
    } else if (layer == DepthOfFieldLayerSlightOutOfFocus) {
        const bool hasForeground = foreground.x < 0.0;
        const bool hasBackground = background.x > 0.0;
        const float front = hasForeground ? -foreground.y : DepthOfFieldUnreachable;
        const float back = hasBackground ? background.y : DepthOfFieldUnreachable;
        smallest = min(front, back);
        largest = max(-foreground.x, background.x);
        closest = hasForeground ? foreground.x : background.y;
    }

    DepthOfFieldTileGather tile;
    tile.sameCoc = largest - smallest < largest * DepthOfFieldSameCocError;
    tile.radius = largest;
    tile.closest = closest;
    tile.intersectable = intersectable;
    tile.gathers = largest > DepthOfFieldMinGatherRadius;
    if (layer == DepthOfFieldLayerHoleFilling) {
        // 전경이 다 덮거나 하나도 덮지 않는 타일은 메울 구멍이 없다.
        tile.gathers = tile.gathers && !tile.sameCoc && smallest <= DepthOfFieldSlightRadius;
    } else if (layer == DepthOfFieldLayerSlightOutOfFocus) {
        tile.gathers = smallest <= DepthOfFieldSlightRadius;
    }

    return tile;
}
