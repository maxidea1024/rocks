// Radia world probe를 고치는 CS들이 함께 쓰는 함수다(Docs/Design/Renderer 37.5n절 5·6). 파라미터 묶음은 RadiaWorldProbe이고,
// CS마다 자기가 쓰는 자원만 묶인다.
//
// root 상수 RadiaWorldProbeRoot: worldProbeGrid = (격자의 한 변, clipmap 수, atlas 한 변의 probe 수, probe마다의 광선 한
// 변), worldProbeUpdate = (이번 갱신의 번호, 쓰지 않는 probe를 두는 갱신 수, 추적하는 비용의 상한, RadiaWorldProbeFlag*),
// worldProbeScreen = (화면 probe atlas의 폭, 화면 probe 수의 상한, surface cache 한 변의 texel 수, 광선 추적의 반지름),
// worldProbeTrace = (광선의 최대 거리(cm), 이 거리(cm)보다 먼 probe는 절반 해상도로 추적한다, 저장하는 노출 배율, 섞지 않는 각도(라디안))이다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Generated/RendererShaders/RadiaWorldProbeParameters.rsh"
#include "/Engine/Generated/RendererShaders/RadiaWorldProbeConstants.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/Radia/RadiaWorldProbePlacement.rsh"

uint RadiaWorldProbeCellCount() {
    const uint grid = RadiaWorldProbeRoot.worldProbeGrid.x;
    return grid * grid * grid * RadiaWorldProbeRoot.worldProbeGrid.y;
}

// 자리의 수다.
uint RadiaWorldProbeCapacity() {
    return RadiaWorldProbeRoot.worldProbeGrid.z * RadiaWorldProbeRoot.worldProbeGrid.z;
}

// 상태 버퍼에서의 byte 자리다.
uint RadiaWorldProbeFreeAddress(uint index) {
    return (RadiaWorldProbeStateHeadUints + index) * 4u;
}

uint RadiaWorldProbeUsedAddress(uint probe) {
    return (RadiaWorldProbeStateHeadUints + RadiaWorldProbeCapacity() + probe) * 4u;
}

uint RadiaWorldProbeTracedAddress(uint probe) {
    return (RadiaWorldProbeStateHeadUints + 2u * RadiaWorldProbeCapacity() + probe) * 4u;
}

uint2 RadiaWorldProbeSlot(uint probe) {
    return uint2(probe % RadiaWorldProbeRoot.worldProbeGrid.z, probe / RadiaWorldProbeRoot.worldProbeGrid.z);
}

struct RadiaWorldProbeTraceEntry {
    RadiaWorldProbeCell place;
    uint probe;
    bool coarse;
};

RadiaWorldProbeTraceEntry LoadRadiaWorldProbeTrace(uint index) {
    const uint2 packed = radiaWorldProbeTraces.Load2(index * (RadiaWorldProbeTraceUints * 4u));
    RadiaWorldProbeTraceEntry entry;
    entry.place = UnpackRadiaWorldProbeCell(packed.x);
    entry.probe = packed.y & ~RadiaWorldProbeTraceCoarse;
    entry.coarse = (packed.y & RadiaWorldProbeTraceCoarse) != 0u;
    return entry;
}
