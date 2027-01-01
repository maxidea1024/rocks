#pragma once

#include "../Tools/FoliageToolCommand.h"
#include "../Tools/FoliageToolKind.h"

#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

// 도구 줄의 단추 하나가 보이는 것이다.
struct FoliageToolLook {
    Text name;
    Text toolTip;
    ui::VectorImageKey icon;
};

FoliageToolLook LookOf(FoliageToolKind tool) noexcept;
FoliageToolLook LookOf(FoliageToolCommand command) noexcept;

} // namespace rocks
