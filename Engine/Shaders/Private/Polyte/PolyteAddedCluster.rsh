// 이번 단계(Main이나 Post)에 더해진 cluster를 차례로 읽는다(Docs/Design/Polyte 5.7.2절과 9.4절). polyteStateRead,
// polyteVisibleRead, polytePages를 선언하는 파라미터 묶음을 먼저 include한다. dispatch는 래스터 인자의
// PolyteRasterAddedDispatchOffset으로 한다.
#pragma once

#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"

// 앞쪽(소프트웨어)과 뒤쪽(하드웨어) 구간을 이은 목록의 cluster 하나다.
struct PolyteAddedCluster {
    bool used;
    // 하드웨어로 그리는 항목인가다.
    bool hardware;
    // 보이는 목록의 자리다.
    uint visible;
    uint row;
    // PolyteDrawCluster.flags다.
    uint flags;
    uint view;
    PolyteCluster cluster;
};

// capacity는 보이는 목록의 용량이다.
PolyteAddedCluster LoadPolyteAddedCluster(uint index, uint capacity) {
    const uint2 ends = polyteStateRead.Load2(PolyteStateSoftware * 4u);
    const uint2 begins = polyteStateRead.Load2(PolyteStateMainSoftware * 4u);
    const uint software = ends.x - begins.x;
    PolyteAddedCluster added;
    added.used = index < software + (ends.y - begins.y);
    added.hardware = index >= software;
    const uint place = index < software ? begins.x + index : capacity - 1u - (begins.y + (index - software));
    added.visible = added.used ? place : 0u;
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(added.visible);
    added.row = draw.row;
    added.flags = draw.flags;
    added.view = draw.view;
    added.cluster = LoadPolyteCluster(polytePages, draw.place);
    return added;
}
