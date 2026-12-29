#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 가상 텍스처 에셋의 속성 창에 더하는 읽기만 하는 행이다.
enum class VirtualTextureInfoRow : uint8 {
    Size,
    PageTableSize,
    CurrentPriority,
    // 뒤의 둘은 에디터의 장치가 있어야 보인다.
    Layers,
    Memory,
};

inline constexpr usize VirtualTextureInfoRowCount = 5;

} // namespace rocks::editor
