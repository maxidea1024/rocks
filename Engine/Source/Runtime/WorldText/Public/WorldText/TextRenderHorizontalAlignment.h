#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컴포넌트의 자리에 줄의 어느 쪽 끝이 오는가다(UE EHorizTextAligment). 앞(+X)에서 읽을 때의
// 방향이다.
ROCKS_ENUM(ScriptType)
enum class TextRenderHorizontalAlignment : uint8 {
    Left,
    Center,
    Right,
};

} // namespace rocks
