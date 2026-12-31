// 물체를 고르는 culling이 페이지의 기록에 적는 것이다: 제자리에서 변하는 물체(스킨 메시, 켜진 WPO, 입자)가 덮는 페이지의
// "동적 층이 낡았다"(Docs/Design/VirtualShadows 9.4절)와, page가 덜 올라와 성기게 그린 Polyte가 덮는 페이지의 "더 자세한
// 단계를 기다린다"(9.6절). 다음 프레임의 VirtualShadowUpdatePagesCompute가 보고 다시 그린다.
//
// include하기 전에 파라미터 묶음이 virtualShadowMaps, virtualShadowFlags, virtualShadowTable(raw)과
// virtualShadowRecords(raw UAV)를 선언해야 한다.
//
// 사용 예:
//   MarkVirtualShadowStale(row, mapNumber, map, mip, box, radius, coarse, rowPages);
//   MarkVirtualShadowLodPending(row, mapNumber, map, mip, lodBox, polyteRevision, rowPages);
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowOverlap.rsh"

// 페이지에 적을 것이다.
struct VirtualShadowPageNote {
    // 표의 칸과 플래그 피라미드에서 적을 페이지를 고르는 bit다.
    uint tableBits;
    uint pageBits;
    // 기록의 상태에 켤 bit다.
    uint stateBit;
    // bit와 함께 적을 값과 그 word다. 적을 값이 없으면 VirtualShadowRecordState다.
    uint word;
    uint value;
};

// 표의 칸 entry가 가리키는 페이지에 적는다. rowPages는 풀의 가로 페이지 수다.
void NoteVirtualShadowPage(uint entry, VirtualShadowPageNote note, uint rowPages) {
    const uint2 place = uint2(entry >> VirtualShadowTablePageXShift, entry >> VirtualShadowTablePageYShift) &
                        VirtualShadowTablePageMask;
    const uint base = (place.y * rowPages + place.x) * VirtualShadowRecordWords;
    const uint at = (base + VirtualShadowRecordState) * 4u;
    // 물체가 겹치면 대부분 이미 켜져 있다.
    if ((virtualShadowRecords.Load(at) & note.stateBit) == 0u) {
        virtualShadowRecords.InterlockedOr(at, note.stateBit);
        // 한 프레임에는 모두 같은 값을 적는다.
        if (note.word != VirtualShadowRecordState) {
            virtualShadowRecords.Store((base + note.word) * 4u, note.value);
        }
    }
}

// pages(양 끝을 포함한다) 가운데 note가 고르는 페이지에 적는다.
void NoteVirtualShadowPages(VirtualShadowPageMap map, uint mip, uint4 pages, VirtualShadowPageNote note,
                            uint rowPages) {
    const uint bunch = VirtualShadowSmallWindowPages;
    const uint side = VirtualShadowMapPages >> mip;
    const uint table = map.table + VirtualShadowCellOf(map.firstMip, mip, uint2(0u, 0u));
    [loop] for (uint bunchY = pages.y / bunch * bunch; bunchY <= pages.w; bunchY += bunch) {
        [loop] for (uint bunchX = pages.x / bunch * bunch; bunchX <= pages.z; bunchX += bunch) {
            const uint2 corner = uint2(bunchX, bunchY);
            const uint4 part = uint4(max(corner, pages.xy), min(corner + (bunch - 1u), pages.zw));
            // 고를 페이지가 드문 곳을 표를 읽지 않고 건너뛴다.
            if ((GatherVirtualShadowFlags(map, mip, part) & note.pageBits) == 0u) {
                continue;
            }

            [loop] for (uint y = part.y; y <= part.w; ++y) {
                [loop] for (uint x = part.x; x <= part.z; ++x) {
                    const uint entry = virtualShadowTable.Load((table + y * side + x) * 4u);
                    if ((entry & note.tableBits) != 0u) {
                        NoteVirtualShadowPage(entry, note, rowPages);
                    }
                }
            }
        }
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
    if (overlap.visible && (always || VirtualShadowDrawsSize(map, overlap.detail, radius, coarse))) {
        VirtualShadowPageNote note;
        note.tableBits = VirtualShadowTableHere;
        note.pageBits = VirtualShadowPageAllocated;
        note.stateBit = VirtualShadowDynamicStale;
        note.word = VirtualShadowRecordState;
        note.value = 0u;
        NoteVirtualShadowPages(map, mip, overlap.pages, note, rowPages);
    }
}

// row의 Polyte를 이번에 그리는 페이지 가운데, box가 덮는 것에 적는다. box는 투영한 LOD 구의 상자다. 더 자세한 단계가 닿을 수
// 있는 곳을 모두 덮는다. revision은 지금까지 올라온 Polyte page의 번호다. 제자리에서 변하는 물체는 적지 않는다. 덮는
// 페이지를 어차피 매 프레임 다시 그린다.
void MarkVirtualShadowLodPending(uint row, uint mapNumber, VirtualShadowPageMap map, uint mip, HzbBox box,
                                 uint revision, uint rowPages) {
    if ((row & PolyteDeforms) != 0u) {
        return;
    }

    const VirtualShadowOverlap overlap = FindVirtualShadowBoxOverlap(row, mapNumber, map, mip, box);
    if (overlap.visible) {
        const bool toStatic = VirtualShadowDrawsStaticLayer(row, map);
        VirtualShadowPageNote note;
        note.tableBits = toStatic ? VirtualShadowTableDrawStatic : VirtualShadowTableDrawDynamic;
        note.pageBits = VirtualShadowUncachedOf(toStatic);
        note.stateBit = toStatic ? VirtualShadowStaticLodPending : VirtualShadowDynamicLodPending;
        note.word = toStatic ? VirtualShadowRecordStaticLodPage : VirtualShadowRecordDynamicLodPage;
        note.value = revision;
        NoteVirtualShadowPages(map, mip, overlap.pages, note, rowPages);
    }
}
