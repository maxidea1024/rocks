#pragma once

#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

// 팔레트의 항목을 나타내는 종류 그림이다.
struct FoliageItemPicture {
    ui::VectorImageKey icon;
    ui::ThemeSlot tint = ui::ThemeSlot::Foreground;
};

} // namespace rocks
