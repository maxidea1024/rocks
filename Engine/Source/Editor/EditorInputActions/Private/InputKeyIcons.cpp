#include "InputKeyIcons.h"

#include <Platform/Fatal.h>

namespace rocks::editor {

ui::VectorImageKey InputKeyCategoryIcon(InputKeyCategory category) noexcept {
    switch (category) {
    case InputKeyCategory::Gamepad:
        return ui::VectorImageKey::FromPath("InputKey/Gamepad");
    case InputKeyCategory::Keyboard:
        return ui::VectorImageKey::FromPath("InputKey/Keyboard");
    case InputKeyCategory::Mouse:
        return ui::VectorImageKey::FromPath("InputKey/Mouse");
    case InputKeyCategory::Touch:
        return ui::VectorImageKey::FromPath("InputKey/Touch");
    case InputKeyCategory::Gesture:
        return ui::VectorImageKey::FromPath("InputKey/Gesture");
    case InputKeyCategory::Unbound:
        return {};
    case InputKeyCategory::Count:
        break;
    }

    platform::Fatal("The input key category is out of range");
}

} // namespace rocks::editor
