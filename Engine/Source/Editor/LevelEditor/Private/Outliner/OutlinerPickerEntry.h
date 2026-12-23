#pragma once

#include <Core/Text/String.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// Outliner 선택기 목록의 줄 하나다(OutlinerPicker): 아이콘·그 색·보이는 이름.
struct OutlinerPickerEntry {
    explicit OutlinerPickerEntry(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    ui::VectorImageKey icon;
    ui::ThemeSlot iconColor = ui::ThemeSlot::Foreground;
};

} // namespace rocks::editor
