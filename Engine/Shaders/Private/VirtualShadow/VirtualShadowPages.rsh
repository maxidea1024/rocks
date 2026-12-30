// 가상 그림자의 페이지 관리 CS들이 함께 쓰는 자원과 함수다(Docs/Design/VirtualShadows 3장). 파라미터 묶음은
// VirtualShadowPageParameters이고 버퍼의 배치는 Shared/VirtualShadowPageLayout.h다.
//
// root 상수 VirtualShadowPages:
//   virtualShadowPool = (페이지 수, 풀의 가로 페이지 수, 표의 묶음 수, CPU가 적은 요청의 수)
//   virtualShadowRun = (이 실행의 번호, 이 프레임 첫 실행의 번호, 지난 프레임 첫 실행의 번호, 이 번호보다 전에
//                       요청된 페이지는 놓는다)
//   virtualShadowFrame = (화면, 프레임 번호, 지난 맵의 수, 플래그 VirtualShadowRun*)
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Shared/VirtualShadowPageLayout.h"
#include "/Engine/Generated/RendererShaders/VirtualShadowPageConstants.rsh"
#include "/Engine/Generated/RendererShaders/VirtualShadowPageParameters.rsh"

// 이 프레임의 첫 실행이다(지난 맵 번호를 옮긴다). 풀을 막 만들었다(기록과 차례가 없다).
static const uint VirtualShadowRunFirst = 1u;
static const uint VirtualShadowRunReset = 2u;

struct VirtualShadowPageMap {
    uint flags;
    uint table;
    uint pageFlags;
    uint mask;
    uint firstMip;
    int2 next;
    uint stepsLeft;
    uint view;
};

// 표의 칸 하나가 맵의 어디인지다.
struct VirtualShadowCell {
    uint map;
    uint mip;
    uint2 page;
    // 묶음을 채우는 빈칸이면 거짓이다.
    bool valid;
};

struct VirtualShadowRecord {
    uint map;
    uint state;
    uint requested;
    uint drawn;
    uint lodPage;
};

VirtualShadowPageMap LoadVirtualShadowMap(uint map) {
    const uint base = map * VirtualShadowMapWords;
    const uint4 first = virtualShadowMaps.Load4((base + VirtualShadowMapFlags) * 4u);
    const uint4 second = virtualShadowMaps.Load4((base + VirtualShadowMapFirstMip) * 4u);
    VirtualShadowPageMap result;
    result.flags = first.x;
    result.table = first.y;
    result.pageFlags = first.z;
    result.mask = first.w;
    result.firstMip = second.x;
    result.next = asint(second.yz);
    result.stepsLeft = second.w;
    result.view = virtualShadowMaps.Load((base + VirtualShadowMapView) * 4u);
    return result;
}

// mip부터 마지막 mip까지의 칸 수다.
uint VirtualShadowPyramidCells(uint mip) {
    return ((4u << (2u * (VirtualShadowMipCount - 1u - mip))) - 1u) / 3u;
}

// 맵 안에서 페이지의 칸이다. 표와 요청이 함께 쓴다.
uint VirtualShadowCellOf(uint firstMip, uint mip, uint2 page) {
    return VirtualShadowPyramidCells(firstMip) - VirtualShadowPyramidCells(mip) +
           page.y * (VirtualShadowMapPages >> mip) + page.x;
}

// 묶음의 칸을 맵, mip, 페이지로 푼다.
VirtualShadowCell VirtualShadowCellAt(uint map, VirtualShadowPageMap data, uint cell) {
    uint rest = cell - data.table;
    VirtualShadowCell result;
    result.map = map;
    result.mip = data.firstMip;
    if ((data.flags & VirtualShadowMapClipmap) == 0u) {
        [loop] while (result.mip < VirtualShadowMipCount) {
            const uint side = VirtualShadowMapPages >> result.mip;
            if (rest < side * side) {
                break;
            }

            rest -= side * side;
            ++result.mip;
        }
    }

    result.valid = result.mip < VirtualShadowMipCount;
    const uint side = max(VirtualShadowMapPages >> result.mip, 1u);
    result.page = uint2(rest % side, rest / side);
    return result;
}

VirtualShadowRecord LoadVirtualShadowRecord(uint page) {
    const uint base = page * VirtualShadowRecordWords * 4u;
    const uint4 words = virtualShadowRecords.Load4(base);
    VirtualShadowRecord result;
    result.map = words.x;
    result.state = words.y;
    result.requested = words.z;
    result.drawn = words.w;
    result.lodPage = virtualShadowRecords.Load(base + VirtualShadowRecordLodPage * 4u);
    return result;
}

void StoreVirtualShadowRecord(uint page, VirtualShadowRecord record) {
    const uint base = page * VirtualShadowRecordWords * 4u;
    virtualShadowRecords.Store4(base, uint4(record.map, record.state, record.requested, record.drawn));
    virtualShadowRecords.Store(base + VirtualShadowRecordLodPage * 4u, record.lodPage);
}

uint2 VirtualShadowRecordPage(uint state) {
    return uint2(state, state >> VirtualShadowRecordPageYShift) & 0xFFu;
}

uint VirtualShadowRecordMip(uint state) {
    return (state >> VirtualShadowRecordMipShift) & 0xFu;
}

uint PackVirtualShadowRecordPage(uint2 page, uint mip) {
    return page.x | (page.y << VirtualShadowRecordPageYShift) | (mip << VirtualShadowRecordMipShift);
}

// 풀의 페이지 번호를 가로세로 자리로 바꿔 표의 칸에 넣는다.
uint VirtualShadowTableEntry(uint page) {
    const uint row = VirtualShadowPages.virtualShadowPool.y;
    return VirtualShadowTableHere | VirtualShadowTableAny | ((page % row) << VirtualShadowTablePageXShift) |
           ((page / row) << VirtualShadowTablePageYShift);
}
