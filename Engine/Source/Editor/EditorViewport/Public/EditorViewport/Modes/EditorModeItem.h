#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class Text;

} // namespace rocks

namespace rocks::editor {

// 모드 목록의 한 줄이다(EditorModeManager::At). 가리키는 값은 다음 등록·놓기까지 유효하다.
struct EditorModeItem {
    StringView id{};
    const Text* displayName = nullptr;
    ui::VectorImageKey icon{};
    Guid command{};
    bool active = false;
};

} // namespace rocks::editor
