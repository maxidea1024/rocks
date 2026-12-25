// 이번 갱신에 쓰는 probe의 급한 정도와 비용이다(Docs/Design/Renderer 37.5n절 5). RadiaWorldProbeRank와
// RadiaWorldProbeSelect가 같은 답을 얻어야 한다.
#pragma once

#include "/Engine/Private/Radia/RadiaWorldProbeCommon.rsh"

struct RadiaWorldProbeRequest {
    // 이번 갱신에 화면이 쓰는 probe다.
    bool wanted;
    uint probe;
    RadiaWorldProbeCell place;
    // 0이 가장 급하다. 한 번도 추적하지 않은 probe다.
    uint rank;
    bool coarse;
};

// coarseFirst이면 처음 추적하는 probe를 모두 절반 해상도로 본다.
RadiaWorldProbeRequest RadiaWorldProbeRequestOf(uint number, bool coarseFirst) {
    RadiaWorldProbeRequest request;
    request.wanted = false;
    request.probe = 0u;
    request.place = RadiaWorldProbeCellOf(number, RadiaWorldProbeRoot.worldProbeGrid.x);
    request.rank = 0u;
    request.coarse = false;
    const uint entry = radiaWorldProbeCellsTarget.Load(number * 4u);
    if (RadiaWorldProbePlaced(entry)) {
        const uint update = RadiaWorldProbeRoot.worldProbeUpdate.x;
        request.probe = RadiaWorldProbeNumber(entry);
        request.wanted = radiaWorldProbeStateTarget.Load(RadiaWorldProbeUsedAddress(request.probe)) == update;
        if (request.wanted) {
            const uint traced = radiaWorldProbeStateTarget.Load(RadiaWorldProbeTracedAddress(request.probe));
            request.rank = traced == 0u ? 0u : RadiaWorldProbeRankOf(update - traced, request.place.clipmap);
            const RadiaWorldProbeClipmap placed = LoadRadiaWorldProbeClipmap(request.place.clipmap);
            const float away = length(RadiaWorldProbePosition(placed, request.place.cell));
            // 광선 한 변이 타일 하나뿐이면 더 줄이지 않는다.
            request.coarse = RadiaWorldProbeRoot.worldProbeGrid.w > RadiaWorldProbeTileRays &&
                             (away > RadiaWorldProbeRoot.worldProbeTrace.y || (coarseFirst && request.rank == 0u));
        }
    }

    return request;
}

uint RadiaWorldProbeCostOf(RadiaWorldProbeRequest request) {
    return request.coarse ? RadiaWorldProbeCoarseCost : RadiaWorldProbeFineCost;
}
