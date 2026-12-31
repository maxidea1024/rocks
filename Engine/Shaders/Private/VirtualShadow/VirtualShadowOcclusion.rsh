// 막는 물체에 가려진 상자를 찾는다(Docs/Design/VirtualShadows 11.3절). 풀의 페이지마다 둔 HZB를 이번 표로 읽는다. CPU 기준은
// Renderer/VirtualShadowOcclusionReference다.
//
// include하기 전에 파라미터 묶음이 virtualShadowMaps, virtualShadowTable(raw), virtualShadowRecords(raw)를 선언해야 한다.
//
// 사용 예:
//   const VirtualShadowOverlap overlap = FindVirtualShadowBoxOverlap(row, map, data, mip, box);
//   if (overlap.visible) {
//       const uint answer = FindVirtualShadowOcclusion(hzb, row, map, data, mip, box, overlap.pages, false, rowPages);
//       if (answer == VirtualShadowSeen) { ... 그린다 ... }
//   }
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowOverlap.rsh"

// 답이다. Deferred는 지난 HZB로만 가려졌다는 뜻이다. 이번 HZB를 만든 뒤 다시 묻는다.
static const uint VirtualShadowSeen = 0u;
static const uint VirtualShadowDeferred = 1u;
static const uint VirtualShadowHidden = 2u;

// 이보다 많은 페이지에 걸친 상자는 보지 않는다.
static const uint VirtualShadowOcclusionPages = 4u;
// 읽는 사각형의 한 변(HZB의 texel)이다.
static const int VirtualShadowOcclusionTexels = 4;
// 어긋남을 덮는 여유다: 깊이의 비율, 광원까지의 거리에 곱하는 texel.
static const float VirtualShadowDepthSlack = 1.0 / 1048576.0;
static const float VirtualShadowDistanceTexels = 1.0 / 512.0;

// box는 그 맵에 투영한 상자, pages는 그릴 페이지 사각형으로 자른 페이지(VirtualShadowOverlap::pages)다. afterHzb는 이번
// HZB를 만든 뒤인가다. 참이면 답이 Deferred인 일이 없다. rowPages는 풀의 가로 페이지 수다.
uint FindVirtualShadowOcclusion(Texture2D<float> hzb, uint row, uint mapNumber, VirtualShadowPageMap map, uint mip,
                                HzbBox box, uint4 pages, bool afterHzb, uint rowPages) {
    if ((row & PolyteAlwaysVisible) != 0u || box.crossesNear ||
        any(pages.zw - pages.xy >= VirtualShadowOcclusionPages)) {
        return VirtualShadowSeen;
    }

    // 직교 투영의 깊이는 고르고, 원근의 깊이는 가까운 면의 거리 ÷ 광원에서의 깊이다.
    float depth = box.rectMax.z;
    float grow = 1.0;
    if ((map.flags & VirtualShadowMapClipmap) != 0u) {
        depth += VirtualShadowDepthSlack;
    } else {
        const VirtualShadowClipRows projection = LoadVirtualShadowClipRows(mapNumber);
        const float away = length(projection.origin) * depth / projection.rows[3].z;
        depth += depth * VirtualShadowDepthSlack * (1.0 + away);
        grow += away * VirtualShadowDistanceTexels;
    }

    // HZB의 mip 0 texel로, 맵의 왼쪽 위에서 잰 사각형(양 끝을 포함한다)이다.
    const float side = float((VirtualShadowMapTexels / 2u) >> mip);
    const float4 place =
        saturate(float4(box.rectMin.x, -box.rectMax.y, box.rectMax.x, -box.rectMin.y) * 0.5 + 0.5) * side;
    const int2 low = int2(floor(place.xy - grow));
    const int2 high = int2(floor(place.zw + grow));
    uint level = 0u;
    [loop] while (level + 1u < VirtualShadowHzbMips &&
                  any((high >> level) - (low >> level) >= VirtualShadowOcclusionTexels)) {
        ++level;
    }

    const uint draws = VirtualShadowDrawsStaticLayer(row, map) ? VirtualShadowTableDrawStatic
                                                               : VirtualShadowTableDrawDynamic;
    const uint table = map.table + VirtualShadowCellOf(map.firstMip, mip, uint2(0u, 0u));
    const uint tableSide = VirtualShadowMapPages >> mip;
    const int lastTexel = int(VirtualShadowHzbPageTexels) - 1;
    bool deferred = false;
    [loop] for (uint y = pages.y; y <= pages.w; ++y) {
        [loop] for (uint x = pages.x; x <= pages.z; ++x) {
            const uint entry = virtualShadowTable.Load((table + y * tableSide + x) * 4u);
            // 이번에 그리지 않는 페이지에는 남길 것도 없다.
            if ((entry & draws) == 0u) {
                continue;
            }

            const uint2 poolPage =
                uint2(entry >> VirtualShadowTablePageXShift, entry >> VirtualShadowTablePageYShift) &
                VirtualShadowTablePageMask;
            const uint state = virtualShadowRecords.Load(
                ((poolPage.y * rowPages + poolPage.x) * VirtualShadowRecordWords + VirtualShadowRecordHzb) * 4u);
            const bool ready = (state & VirtualShadowHzbReady) != 0u;
            if (!ready && (afterHzb || (state & VirtualShadowHzbPrevious) == 0u)) {
                return VirtualShadowSeen;
            }

            const int2 origin = int2(uint2(x, y) * VirtualShadowHzbPageTexels);
            const int2 first = clamp(low - origin, 0, lastTexel) >> level;
            const int2 last = clamp(high - origin, 0, lastTexel) >> level;
            const int2 corner = int2((poolPage * VirtualShadowHzbPageTexels) >> level);
            [loop] for (int v = first.y; v <= last.y; ++v) {
                [loop] for (int u = first.x; u <= last.x; ++u) {
                    // 가까울수록 큰 깊이다. 0은 비어 있는 자리다.
                    if (depth >= hzb.Load(int3(corner + int2(u, v), level))) {
                        return VirtualShadowSeen;
                    }
                }
            }

            deferred = deferred || !ready;
        }
    }

    return deferred ? VirtualShadowDeferred : VirtualShadowHidden;
}
