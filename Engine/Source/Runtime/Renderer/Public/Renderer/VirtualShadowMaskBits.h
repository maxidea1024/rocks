#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks::render::virtual_shadow_mask {

// 가상 그림자의 화면 마스크에서 광원의 자리를 세는 규칙과, 지역 광원의 값을 묶고 푸는 식이다
// (Docs/Design/VirtualShadows 6.1절). 셰이더 쪽은 VirtualShadow/VirtualShadowMask.rsh이고, 여기는
// 그것을 그대로 옮긴 것이다. 엔진은 TakesSlot으로 마스크를 만들 광원을 고르고, 나머지는 단위 시험과
// GPU 시험이 부른다.
//
// 사용 예(light grid 칸의 목록 차례로):
//   uint32 slot = 0;
//   for (광원 : 칸의 목록) {
//       if (TakesSlot(광원의 칸 6의 y, 광원의 칸 9의 w) && slot < Slots) {
//           Pack(packed, slot++, shadow, noise);
//       }
//   }

// 화소 하나가 담는 광원의 수다.
inline constexpr uint32 Slots = 16;
inline constexpr uint32 SlotBits = 4;
inline constexpr uint32 SlotMax = 15;

// 화소 하나의 값이다. 채널마다 광원 넷이다. 0으로 시작한다.
struct Packed {
    uint32 channels[4] = {};
};

// 광원이 마스크의 자리를 쓰는가다. 인자는 광원 자료(PackForwardLightData)의 칸 6의 y와 칸 9의 w다.
// 가상 그림자가 있고 광선 추적 마스크의 층이 없는 광원이다. 화소가 그 광원을 받지 않아도 센다.
inline bool TakesSlot(float shadowViews, float contactAndLayer) noexcept {
    return shadowViews < 0.0f && static_cast<uint32>(contactAndLayer + 0.5f) / 2 == 0;
}

// slot째 자리에 넣을 4 bit다. noise는 [0, 1)이고, 여러 noise에서의 평균이 shadow다. 0과 1은 그대로
// 남는다.
inline uint32 Quantize(double shadow, double noise) noexcept {
    return math::Min(static_cast<uint32>(math::Clamp(shadow, 0.0, 1.0) * SlotMax + noise), SlotMax);
}

// slot째 자리에 값을 넣는다. 그 자리는 비어 있어야 한다. slot은 Slots보다 작다.
inline void Pack(Packed& packed, uint32 slot, double shadow, double noise) noexcept {
    packed.channels[slot / SlotBits] |= Quantize(shadow, noise) << (slot % SlotBits * SlotBits);
}

// slot째 자리의 4 bit다.
inline uint32 BitsAt(const Packed& packed, uint32 slot) noexcept {
    return (packed.channels[slot / SlotBits] >> (slot % SlotBits * SlotBits)) & SlotMax;
}

inline double Unpack(const Packed& packed, uint32 slot) noexcept {
    return static_cast<double>(BitsAt(packed, slot)) / SlotMax;
}

} // namespace rocks::render::virtual_shadow_mask
