#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 지금 편집할 수 없는 까닭이다(Docs/Design/RocksStrata/51-EditorModes.ko.md STD334). 모드가 자기
// 화면에 보인다.
enum class EditorModeBlock : uint8 {
    // 편집할 수 있다.
    None,
    // 열린 레벨이 없다. Selection 말고는 켤 수 없다.
    NoLevel,
    // Tryout 중이다. 모드는 남지만 편집하지 않는다.
    Tryout
};

} // namespace rocks::editor
