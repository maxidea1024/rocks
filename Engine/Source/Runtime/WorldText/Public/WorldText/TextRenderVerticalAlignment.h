#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컴포넌트의 자리에 글의 어느 높이가 오는가다(UE EVerticalTextAligment).
ROCKS_ENUM(ScriptType)
enum class TextRenderVerticalAlignment : uint8 {
    // 첫 줄의 위쪽
    TextTop,
    // 글 전체의 가운데
    TextCenter,
    // 마지막 줄의 아래쪽
    TextBottom,
    // 첫 줄의 위쪽을 한 줄 높이만큼 내린 자리
    QuadTop,
};

} // namespace rocks
