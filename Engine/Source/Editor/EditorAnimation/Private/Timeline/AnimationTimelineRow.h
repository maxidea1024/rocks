#pragma once

#include <Localization/Text.h>
#include <ToolElements/Time/TrackItem.h>
#include <UiCore/ColorRef.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 타임라인의 줄 하나의 왼쪽에 보이는 것이다(Docs/Design/AnimationComposition 13.14.5절).
struct AnimationTimelineRow {
    // 줄의 번호다. 줄이 밀려도 같다. 이름을 고치거나 다시 찾을 일이 없는 줄이면 None이다. 종류와
    // 번호로 만든다(ToTrackItemId — AnimationTimelineItem.h).
    ui::TrackItemId id = ui::TrackItemId::None;
    Text name{};
    // 이름을 두 번 누르거나 F2를 눌러 고칠 수 있다. id가 있고 name이 고칠 글 그대로여야 한다.
    bool canRename = false;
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
