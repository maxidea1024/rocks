// 표에 없는 요청을 세고 페이지를 주는 두 CS가 함께 쓰는 판정이다(Docs/Design/VirtualShadows 3.5절). 묶음(64칸)마다
// 급한 요청(거친 페이지와 마지막 mip)과 나머지를 따로 센다. 세는 자리는 표의 뒤쪽 묶음이 앞이다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowPages.rsh"

#define GROUP_OPERATION_THREADS 64
#include "/Engine/Private/Common/WaveOperations.rsh"

struct VirtualShadowNewRequest {
    VirtualShadowCell cell;
    // 표에서의 자리다.
    uint place;
    // 새 페이지가 있어야 한다.
    bool wanted;
    bool detail;
    // 0이면 급하다.
    uint tier;
};

VirtualShadowNewRequest FindVirtualShadowNewRequest(uint block, uint index) {
    const uint map = virtualShadowBlocks.Load(block * 4u);
    const VirtualShadowPageMap data = LoadVirtualShadowMap(map);
    VirtualShadowNewRequest result;
    result.place = block * VirtualShadowBlockCells + index;
    result.cell = VirtualShadowCellAt(map, data, result.place);
    const uint request = virtualShadowRequests.Load(result.place * 4u);
    result.wanted = result.cell.valid && (request & VirtualShadowRequested) != 0u &&
                    (virtualShadowTable.Load(result.place * 4u) & VirtualShadowTableHere) == 0u;
    result.detail = (request & VirtualShadowRequestDetail) != 0u;
    result.tier = !result.detail || result.cell.mip == VirtualShadowMipCount - 1u ? 0u : 1u;
    return result;
}

// 세는 버퍼에서 묶음의 자리다.
uint VirtualShadowCountPlace(uint block, uint tier) {
    const uint blocks = VirtualShadowPages.virtualShadowPool.z;
    return tier * blocks + (blocks - 1u - block);
}
