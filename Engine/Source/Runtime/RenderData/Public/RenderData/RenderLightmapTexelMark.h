#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 구운 라이트맵 texel이 무엇인지다. 보기 모드 LightmapTexels가 색으로 보인다(Docs/Design/Ignis
// 14.19.6절). 값은 ignis::LightmapTexelMark와 셰이더(LightmapDensityColor.rsh)와 같다.
enum class RenderLightmapTexelMark : uint8 {
    // 어느 할당에도 들지 않는다. 물체의 상태로는 "라이트맵을 받지 않음"이다.
    Outside = 0,
    Empty = 1,
    Valid = 2,
    Invalid = 3,
    Border = 4,
    Unknown = 5,
};

inline constexpr uint32 RenderLightmapTexelMarkCount = 6;

// 상태 하나의 bit 수와, 낱말 하나에 드는 상태의 수다. 낮은 bit가 앞 texel이다.
inline constexpr uint32 RenderLightmapTexelMarkBits = 4;
inline constexpr uint32 RenderLightmapTexelMarksPerWord = 32 / RenderLightmapTexelMarkBits;

// width × height texel의 상태를 묶는 데 드는 낱말 수다.
constexpr uint64 RenderLightmapTexelWordCount(uint32 width, uint32 height) noexcept {
    return (uint64{width} * height + RenderLightmapTexelMarksPerWord - 1) /
           RenderLightmapTexelMarksPerWord;
}

} // namespace rocks::render
