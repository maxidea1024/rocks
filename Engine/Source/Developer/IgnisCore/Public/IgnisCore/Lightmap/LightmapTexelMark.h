#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 게시한 atlas의 texel이 무엇인지다(Docs/Design/Ignis 14.19.6절). 보기 모드 LightmapTexels가 색으로
// 보여 준다. 파일과 셰이더가 쓰는 값이므로 바꾸지 않는다.
enum class LightmapTexelMark : uint8 {
    // 어느 할당에도 들지 않는다.
    Outside = 0,
    // 할당 안이지만 표면이 닿지 않는다.
    Empty = 1,
    Valid = 2,
    // 표면이 있지만 값을 쓸 수 없다(IGN013).
    Invalid = 3,
    // 할당의 바깥 한 줄이다. 안쪽 값을 옮긴 자리다(PadLightmapBorder).
    Border = 4,
    // 상태를 적은 파일이 없다.
    Unknown = 5,
};

inline constexpr uint8 LightmapTexelMarkCount = 6;

} // namespace rocks::ignis
