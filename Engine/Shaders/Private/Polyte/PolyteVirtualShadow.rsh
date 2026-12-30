// Polyte를 가상 그림자의 풀에 그리는 셰이더들이 함께 쓰는 창 읽기다(Docs/Design/VirtualShadows 5.4절). polyteVisibleRead,
// virtualShadowMaps, virtualShadowTable, virtualShadowDepths를 선언하는 파라미터 묶음을 먼저 include한다.
//
// 정점 셰이더가 창을 읽어 word 둘로 넘기고 픽셀 셰이더가 푼다. 둘째 word는 맵 번호 대신 표의 시작 자리다. 화소마다 맵 자료를
// 다시 읽지 않게 한다.
#pragma once

#include "/Engine/Private/Polyte/PolyteWindow.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowTarget.rsh"

// visible은 보이는 목록의 자리, windows는 창이 시작하는 word다(PolyteWindowStart).
VirtualShadowTarget LoadPolyteShadowTarget(uint visible, uint windows) {
    return VirtualShadowTargetOf(
        DecodePolyteWindow(polyteVisibleRead.Load2((windows + visible * PolyteWindowWords) * 4u)));
}

// side는 버리는 쪽(PolyteCullSide.rsh)이다.
uint2 PackPolyteShadowTarget(VirtualShadowTarget target, uint side) {
    return uint2(EncodePolyteWindow(target.window).x | (side << PolyteWindowSideShift), target.table);
}

uint PolyteShadowTargetSide(uint2 packed) {
    return packed.x >> PolyteWindowSideShift;
}

// 화소를 풀에 쓴다. position은 SV_Position이다.
void WritePolyteShadowDepth(uint2 packed, float2 position, float depth) {
    WriteVirtualShadowDepth(DecodePolyteWindow(packed), packed.y, uint2(position), depth);
}
