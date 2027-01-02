#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 큰 그림이 보이는 채널이다. 채널 하나는 회색으로 보인다.
enum class TexturePreviewChannel : uint8 {
    Color,
    Red,
    Green,
    Blue,
    Alpha
};

} // namespace rocks::editor
