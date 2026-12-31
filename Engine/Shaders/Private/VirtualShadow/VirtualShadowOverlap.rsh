// 물체가 그림자 맵의 그릴 페이지와 겹치는지 본다(Docs/Design/VirtualShadows 5.2절). Polyte의 인스턴스, 노드, cluster와 보통
// 메시의 인스턴스가 같은 함수를 쓴다. 물체의 행에 든 플래그(PolyteDrawsStatic, PolyteAlwaysVisible)의 뜻도 같다.
//
// include하기 전에 파라미터 묶음이 virtualShadowMaps와 virtualShadowFlags(raw)를 선언해야 한다.
//
// 사용 예:
//   const HzbBox box = HzbProjectBox(object, camera, center, extent);
//   const VirtualShadowOverlap overlap = FindVirtualShadowBoxOverlap(row, map, data, mip, box);
//   if (overlap.visible) { ... overlap.pages의 페이지에 그린다 ... }
#pragma once

#include "/Engine/Private/Scene/HzbOcclusion.rsh"
#include "/Engine/Private/Scene/WorldOffsetRange.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowCommon.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"

// 거친 페이지뿐인 자리에서 빼는 물체의 반지름(texel)이다: 정적 물체, 움직이는 보통 메시, 움직이는 Polyte.
static const float VirtualShadowCoarseStaticRadius = 1.0;
static const float VirtualShadowCoarseDynamicRadius = 16.0;
static const float VirtualShadowCoarsePolyteRadius = 4.0;

struct VirtualShadowOverlap {
    // 그릴 페이지와 겹칠 수 있다. 틀리면 그려질 화소가 없다.
    bool visible;
    // 겹치는 자리에 화소가 직접 읽는 페이지가 있을 수 있다.
    bool detail;
    // 그릴 페이지 사각형으로 자른 페이지(왼쪽 위 xy, 오른쪽 아래 zw — 양 끝을 포함한다)다.
    uint4 pages;
};

// 맵과 mip의 페이지 사각형(양 끝을 포함한다)이다. 비었으면 x가 z보다 크다. kind는 VirtualShadowRect*다.
uint4 LoadVirtualShadowRect(uint mapNumber, uint mip, uint kind) {
    const uint base = mapNumber * VirtualShadowMapRectWords +
                      (mip * VirtualShadowRectKinds + kind) * VirtualShadowRectWords;
    const uint4 words = virtualShadowFlags.Load4(base * 4u);
    return words.z == 0u ? uint4(1u, 1u, 0u, 0u)
                         : uint4(VirtualShadowMapPages - words.xy, words.zw - 1u);
}

// 맵의 원점에 있는 카메라다. viewHigh와 viewLow는 맵 자료의 카메라(원점을 잰 자리)이고, 물체의 위치도 이 둘을 기준으로
// 나눠 준다.
HzbCamera VirtualShadowMapCamera(uint mapNumber, VirtualShadowPageMap map, float3 viewHigh, float3 viewLow) {
    const VirtualShadowClipRows projection = LoadVirtualShadowClipRows(mapNumber);
    HzbCamera camera = (HzbCamera)0;
    camera.positionHigh = viewHigh;
    camera.positionLow = viewLow + projection.origin;
    camera.translatedToClip =
        float4x4(projection.rows[0], projection.rows[1], projection.rows[2], projection.rows[3]);
    // 원근의 clip.z는 늘 가까운 면의 거리다.
    camera.projection = float2(0.0, projection.rows[3].z);
    camera.ortho = (map.flags & VirtualShadowMapClipmap) != 0u;
    // 방향광은 가까운 면보다 앞의 물체도 그림자를 드리운다(2.1절).
    camera.nearClip = !camera.ortho;
    return camera;
}

// pages(양 끝을 포함한다)의 플래그를 모은다. 사각형이 2 × 2칸 안에 드는 단을 읽으므로 둘레의 것이 섞일 수 있다. 빠지는 것은
// 없다.
uint GatherVirtualShadowFlags(VirtualShadowPageMap map, uint mip, uint4 pages) {
    const uint2 size = pages.zw - pages.xy;
    const uint largest = max(size.x, size.y);
    uint level = largest <= 1u ? 0u : firstbithigh(largest);
    level += any((pages.zw >> level) - (pages.xy >> level) > 1u) ? 1u : 0u;
    const uint start = VirtualShadowFlagsStart(map, mip);
    const uint4 cells = pages >> level;
    uint flags = 0u;
    [loop] for (uint y = cells.y; y <= cells.w; ++y) {
        [loop] for (uint x = cells.x; x <= cells.z; ++x) {
            flags |= virtualShadowFlags.Load((start + VirtualShadowCellOf(mip, mip + level, uint2(x, y))) * 4u);
        }
    }

    return flags;
}

// texels는 물체가 그 mip에서 덮는 texel 사각형(양 끝을 포함한다), kind는 견줄 페이지 사각형(VirtualShadowRect*), wanted는
// 찾는 페이지의 플래그(VirtualShadowPage*)다.
VirtualShadowOverlap FindVirtualShadowOverlap(uint mapNumber, VirtualShadowPageMap map, uint mip, uint4 texels,
                                              uint kind, uint wanted) {
    const uint4 bounds = LoadVirtualShadowRect(mapNumber, mip, kind);
    const uint4 covered = texels >> VirtualShadowPageShift;
    VirtualShadowOverlap overlap;
    overlap.pages = uint4(max(covered.xy, bounds.xy), min(covered.zw, bounds.zw));
    overlap.visible = all(overlap.pages.xy <= overlap.pages.zw);
    overlap.detail = false;
    if (overlap.visible) {
        const uint flags = GatherVirtualShadowFlags(map, mip, overlap.pages);
        overlap.visible = (flags & wanted) != 0u;
        overlap.detail = (flags & VirtualShadowPageDetail) != 0u;
    }

    return overlap;
}

// 이 크기의 물체를 그리는가다. radius는 물체 전체의 투영한 반지름(texel), coarseRadius는 위의 문턱이다.
bool VirtualShadowDrawsSize(VirtualShadowPageMap map, bool detail, float radius, float coarseRadius) {
    // 캐시하는 맵에서는 빼지 않는다. 작은 물체가 모여 만든 그림자가 캐시에서 영영 빠진다.
    const bool cached = (map.flags & VirtualShadowMapStaticLayer) != 0u;
    return (detail || radius >= coarseRadius) && (cached || radius * 2.0 >= 1.0);
}

// 행의 플래그를 이 맵에 맞게 고친다. WPO가 거리로 꺼지는 물체(PolyteOffsetByDistance)는 꺼지는 맵에서는 움직이지 않는
// 물체이고, 아니면 늘 변하는 물체다. disableDistanceSquared는 GPU Scene의 끄는 거리의 제곱이다. 아래의 함수에는 고친 행을
// 준다. CPU의 같은 함수는 Renderer/VirtualShadowCasters.h의 VirtualShadowRowInMap이다.
uint VirtualShadowRowInMap(uint row, float disableDistanceSquared, uint mapNumber) {
    uint result = row;
    if ((row & PolyteOffsetByDistance) != 0u) {
        const float range = LoadVirtualShadowMapFloat(mapNumber, VirtualShadowMapWorldOffsetRange);
        // 꺼지면 상자를 넘지 않으므로 늘 보일 까닭도 없다.
        const uint wrong = WorldOffsetStopsInRange(disableDistanceSquared, range)
                               ? PolyteDeforms | PolyteAlwaysVisible
                               : PolyteDrawsStatic;
        result = row & ~(PolyteOffsetByDistance | wrong);
    }

    return result;
}

// 물체를 정적 층에 그리는가다. 정적 층이 없는 맵은 모두 동적 층에 그린다(4.2절).
bool VirtualShadowDrawsStaticLayer(uint row, VirtualShadowPageMap map) {
    return (row & PolyteDrawsStatic) != 0u && (map.flags & VirtualShadowMapStaticLayer) != 0u;
}

// 그 층을 이번에 그려야 하는 페이지의 플래그다.
uint VirtualShadowUncachedOf(bool toStatic) {
    return toStatic ? VirtualShadowPageStaticUncached : VirtualShadowPageDynamicUncached;
}

// 투영한 상자가 kind(VirtualShadowRect*)의 사각형에서 wanted(VirtualShadowPage*)가 켜진 페이지와 겹치는가다. 늘 보이는
// 물체는 맵 전체를 덮는 것으로 본다.
VirtualShadowOverlap FindVirtualShadowBoxPages(uint row, uint mapNumber, VirtualShadowPageMap map, uint mip, HzbBox box,
                                               uint kind, uint wanted) {
    const int size = int(VirtualShadowMapTexels >> mip);
    const bool always = (row & PolyteAlwaysVisible) != 0u;
    const HzbRect rect = HzbRectOf(box, int2(size, size));
    VirtualShadowOverlap overlap = (VirtualShadowOverlap)0;
    if (always || (box.between && !box.outside && rect.coversPixel)) {
        const uint4 texels = always ? uint4(0u, 0u, uint(size - 1), uint(size - 1)) : uint4(rect.pixels);
        overlap = FindVirtualShadowOverlap(mapNumber, map, mip, texels, kind, wanted);
    }

    return overlap;
}

// 투영한 상자가 그릴 페이지와 겹치는가다.
VirtualShadowOverlap FindVirtualShadowBoxOverlap(uint row, uint mapNumber, VirtualShadowPageMap map, uint mip,
                                                 HzbBox box) {
    return FindVirtualShadowBoxPages(row, mapNumber, map, mip, box, VirtualShadowRectDraw,
                                     VirtualShadowUncachedOf(VirtualShadowDrawsStaticLayer(row, map)));
}

// 투영한 반지름(mip 0의 texel)이다. camera는 맵의 원점에 있다. 원근의 texel 폭은 깊이 1 cm마다의 값이다.
float VirtualShadowProjectedRadius(uint mapNumber, HzbObject object, HzbCamera camera, float3 center, float3 extent) {
    const float distance = camera.ortho ? 1.0 : length(HzbTranslatedPosition(object, camera, center));
    const float texel = LoadVirtualShadowMapFloat(mapNumber, VirtualShadowMapTexelSize) * max(distance, 1.0);
    return length(extent * HzbAxisScale(object)) / texel;
}
