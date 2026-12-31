// 물체가 그릴 페이지를 표에서 찾아 창의 범위를 정한다(Docs/Design/VirtualShadows 5.4·5.5절). Polyte의 cluster와 보통 메시의
// 인스턴스가 함께 쓴다. 파라미터 묶음이 virtualShadowTable(raw)과 virtualShadowRecords(raw UAV)를 먼저 선언해야 한다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowCommon.rsh"

// 그릴 페이지를 감싼 범위(양 끝을 포함한다)다. 비었으면 low가 high보다 크다.
struct VirtualShadowDrawnPages {
    uint2 low;
    uint2 high;
};

VirtualShadowDrawnPages NoVirtualShadowDrawnPages() {
    VirtualShadowDrawnPages drawn;
    drawn.low = uint2(VirtualShadowMapPages, VirtualShadowMapPages);
    drawn.high = uint2(0u, 0u);
    return drawn;
}

// 페이지에 무엇인가 그린다고 적는다(3.6절). 아무것도 그리지 않은 페이지는 합치기와 다음 프레임의 초기화를 건너뛴다. entry는
// 표의 칸, clean은 VirtualShadow*Clean, rowPages는 풀의 가로 페이지 수다.
void ClearVirtualShadowClean(uint entry, uint clean, uint rowPages) {
    const uint2 place = uint2(entry >> VirtualShadowTablePageXShift, entry >> VirtualShadowTablePageYShift) &
                        VirtualShadowTablePageMask;
    const uint page = place.y * rowPages + place.x;
    const uint at = (page * VirtualShadowRecordWords + VirtualShadowRecordState) * 4u;
    // 대부분 이미 꺼져 있다.
    if ((virtualShadowRecords.Load(at) & clean) != 0u) {
        virtualShadowRecords.InterlockedAnd(at, ~clean);
    }
}

// pages(양 끝을 포함한다)에서 그 층을 그려도 되는 것을 drawn에 더하고, 그린다고 적는다.
void AddVirtualShadowDrawnPages(inout VirtualShadowDrawnPages drawn, VirtualShadowPageMap map, uint mip, uint4 pages,
                                bool toStatic, uint rowPages) {
    const uint draws = toStatic ? VirtualShadowTableDrawStatic : VirtualShadowTableDrawDynamic;
    const uint clean = toStatic ? VirtualShadowStaticClean : VirtualShadowDynamicClean;
    const uint side = VirtualShadowMapPages >> mip;
    const uint table = map.table + VirtualShadowCellOf(map.firstMip, mip, uint2(0u, 0u));
    [loop] for (uint y = pages.y; y <= pages.w; ++y) {
        [loop] for (uint x = pages.x; x <= pages.z; ++x) {
            const uint entry = virtualShadowTable.Load((table + y * side + x) * 4u);
            if ((entry & draws) != 0u) {
                drawn.low = min(drawn.low, uint2(x, y));
                drawn.high = max(drawn.high, uint2(x, y));
                ClearVirtualShadowClean(entry, clean, rowPages);
            }
        }
    }
}
