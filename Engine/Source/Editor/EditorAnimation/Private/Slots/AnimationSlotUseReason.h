#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 에셋이 슬롯을 쓴다고 본 까닭이다.
enum class AnimationSlotUseReason : uint8 {
    // 지금 내용이 쓴다.
    Content,
    // 지금 내용은 쓰지 않지만 저장된 파일이 쓴다. 에셋을 저장하면 풀린다.
    SavedFile,
};

} // namespace rocks::editor
