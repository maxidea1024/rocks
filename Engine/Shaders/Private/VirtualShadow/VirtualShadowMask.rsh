// 가상 그림자의 화면 마스크에서 광원의 자리를 세는 규칙과, 지역 광원의 값을 묶고 푸는 함수다(Docs/Design/VirtualShadows
// 6.1절). 마스크를 만드는 셰이더와 조명이 함께 쓴다. 한쪽만 바꾸면 남의 그림자를 읽는다.
//
// 자리는 방향광이면 광원 자료의 차례로, 지역 광원이면 light grid 칸의 목록 차례로, TakesVirtualShadowMask가 참인 광원만
// 센 수다. 화소가 그 광원을 받지 않아도 센다.
//
// 식의 CPU 쪽은 Renderer/VirtualShadowMaskBits.h다.
#pragma once

#include "/Engine/Private/Lighting/ForwardLightData.rsh"

// 화소 하나가 담는 지역 광원의 수다. 채널 하나(16 bit)에 4 bit씩 넷이 든다.
static const uint VirtualShadowMaskSlots = 16u;
static const uint VirtualShadowMaskSlotBits = 4u;
static const uint VirtualShadowMaskSlotMax = 15u;

// 광원이 마스크의 자리를 쓰는가다. shadowViews는 광원 자료의 칸 6의 y, contactAndLayer는 칸 9의 w다. 광선 추적 광원의
// 그림자는 다른 마스크에 있다.
bool TakesVirtualShadowMask(float shadowViews, float contactAndLayer) {
    return ForwardLightVirtualShadow(shadowViews) != 0u && ForwardLightRayShadowLayer(contactAndLayer) == 0u;
}

// slot째 자리에 값을 넣는다. 그 자리는 0이어야 한다. noise [0, 1)는 화소마다 다른 값이라 4 bit로 줄여도 평균이 치우치지
// 않는다. 0과 1은 그대로 남는다.
uint4 PackVirtualShadow(uint4 packed, uint slot, float shadow, float noise) {
    const uint bits = min(uint(saturate(shadow) * float(VirtualShadowMaskSlotMax) + noise), VirtualShadowMaskSlotMax);
    packed[slot / VirtualShadowMaskSlotBits] |=
        bits << (slot % VirtualShadowMaskSlotBits * VirtualShadowMaskSlotBits);
    return packed;
}

float UnpackVirtualShadow(uint4 packed, uint slot) {
    const uint bits = packed[slot / VirtualShadowMaskSlotBits] >>
                      (slot % VirtualShadowMaskSlotBits * VirtualShadowMaskSlotBits);
    return float(bits & VirtualShadowMaskSlotMax) / float(VirtualShadowMaskSlotMax);
}
