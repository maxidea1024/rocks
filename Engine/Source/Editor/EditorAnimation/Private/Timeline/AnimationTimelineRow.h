#pragma once

#include <Localization/Text.h>
#include <UiCore/ColorRef.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 타임라인의 줄 하나의 왼쪽에 보이는 것이다(Docs/Design/AnimationComposition 13.14.5절).
struct AnimationTimelineRow {
    Text name{};
    // 비어 있으면 툴팁이 없다.
    Text toolTip{};
    // 들여쓰기의 깊이다.
    uint8 depth = 0;
    // 아래에 딸린 줄이 있으면 접는 화살표가 있다.
    bool hasChildren = false;
    bool isCollapsed = false;
    // 이름 앞의 아이콘과 그 까닭이다. 비어 있으면 없다.
    ui::VectorImageKey icon{};
    ui::ColorRef iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground);
    Text iconToolTip{};
    // 줄의 메뉴 단추에 적는 글이다. 비어 있으면 단추도 오른쪽 메뉴도 없다.
    Text menuLabel{};
};

} // namespace rocks::editor
