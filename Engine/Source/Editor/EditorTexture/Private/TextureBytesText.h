#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 텍스처 메모리 크기의 표시 글이다: 1 MB 미만은 올림한 KB, 그 위는 소수 한 자리 MB다.
Text TextureBytesText(uint64 bytes) noexcept;

} // namespace rocks::editor
