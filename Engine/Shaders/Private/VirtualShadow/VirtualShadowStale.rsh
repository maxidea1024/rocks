// 제자리에서 변하는 물체(스킨 메시, 켜진 WPO, 입자)가 덮는 페이지에 "동적 층이 낡았다"고 적는다(Docs/Design/VirtualShadows
// 9.4절). 다음 프레임의 VirtualShadowUpdatePagesCompute가 보고 다시 그린다. Polyte의 인스턴스 culling과 보통 메시의 culling이
// 함께 쓴다.
//
// include하기 전에 파라미터 묶음이 virtualShadowMaps, virtualShadowFlags, virtualShadowTable(raw)과
// virtualShadowRecords(raw UAV)를 선언해야 한다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowOverlap.rsh"

// 표의 칸 entry가 가리키는 페이지에 적는다. rowPages는 풀의 가로 페이지 수다.
void SetVirtualShadowStale(uint entry, uint rowPages) {
    const uint2 place = uint2(entry >> VirtualShadowTablePageXShift, entry >> VirtualShadowTablePageYShift) &
                        VirtualShadowTablePageMask;
    const uint page = place.y * rowPages + place.x;
    const uint at = (page * VirtualShadowRecordWords + VirtualShadowRecordState) * 4u;
    // 물체가 겹치면 대부분 이미 켜져 있다.
    if ((virtualShadowRecords.Load(at) & VirtualShadowDynamicStale) == 0u) {
        virtualShadowRecords.InterlockedOr(at, VirtualShadowDynamicStale);
    }
}

// row가 제자리에서 변하는 물체(PolyteDeforms)면, 투영한 상자 box가 덮는 할당된 페이지에 적는다. 이번에 그릴 페이지만이
// 아니다. 그대로 둔 페이지에도 이 물체가 지난 모양으로 그려져 있다. radius는 그 mip의 투영한 반지름, coarse는 거친 페이지에서
// 이 물체를 빼는 문턱이다(VirtualShadowDrawsSize와 같다).
void MarkVirtualShadowStale(uint row, uint mapNumber, VirtualShadowPageMap map, uint mip, HzbBox box, float radius,
                            float coarse, uint rowPages) {
    // 받는 곳 mask를 쓰는 화소의 페이지는 어차피 매 프레임 다시 그린다.
    if ((row & PolyteDeforms) == 0u || (map.mask != VirtualShadowNone && !VirtualShadowHasCoarsePages(map))) {
        return;
    }

    const VirtualShadowOverlap overlap = FindVirtualShadowBoxPages(
        row, mapNumber, map, mip, box, VirtualShadowRectAllocated, VirtualShadowPageAllocated);
    const bool always = (row & PolyteAlwaysVisible) != 0u;
    if (!overlap.visible || !(always || VirtualShadowDrawsSize(map, overlap.detail, radius, coarse))) {
        return;
    }

    const uint bunch = VirtualShadowSmallWindowPages;
    const uint side = VirtualShadowMapPages >> mip;
    const uint table = map.table + VirtualShadowCellOf(map.firstMip, mip, uint2(0u, 0u));
    const uint4 pages = overlap.pages;
    [loop] for (uint bunchY = pages.y / bunch * bunch; bunchY <= pages.w; bunchY += bunch) {
        [loop] for (uint bunchX = pages.x / bunch * bunch; bunchX <= pages.z; bunchX += bunch) {
            const uint2 corner = uint2(bunchX, bunchY);
            const uint4 part = uint4(max(corner, pages.xy), min(corner + (bunch - 1u), pages.zw));
            // 할당된 페이지가 드문 곳을 표를 읽지 않고 건너뛴다.
            if ((GatherVirtualShadowFlags(map, mip, part) & VirtualShadowPageAllocated) == 0u) {
                continue;
            }

            [loop] for (uint y = part.y; y <= part.w; ++y) {
                [loop] for (uint x = part.x; x <= part.z; ++x) {
                    const uint entry = virtualShadowTable.Load((table + y * side + x) * 4u);
                    if ((entry & VirtualShadowTableHere) != 0u) {
                        SetVirtualShadowStale(entry, rowPages);
                    }
                }
            }
        }
    }
}
