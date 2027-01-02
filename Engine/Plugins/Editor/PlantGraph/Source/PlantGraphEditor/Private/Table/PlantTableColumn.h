#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

namespace rocks::plant {

// 자료 표의 열 하나다. digits는 소수점 아래 자릿수이고, 0이면 정수다.
struct PlantTableColumn {
    StringView id;
    TextLiteral label;
    TextLiteral toolTip;
    uint32 digits = 0;
    float width = 80.0f;
};

} // namespace rocks::plant
