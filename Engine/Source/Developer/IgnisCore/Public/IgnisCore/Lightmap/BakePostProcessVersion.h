#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 누적 값을 texel로 바꾸는 후처리의 판이다(Docs/Design/Ignis 14.15.2·14.18.7절). 식을 바꾸면
// 올린다. 할당 파일과 볼륨 파일만 다시 만들고 단위 파일은 이어 쓴다.
inline constexpr uint32 BakePostProcessVersion = 2;

} // namespace rocks::ignis
