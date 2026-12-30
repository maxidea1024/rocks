#pragma once

#include <Localization/Text.h>
#include <UiFramework/Controls/NoticeKind.h>

namespace rocks {

// 패널의 단추 아래에 보이는 알림이다(Docs/Design/Terrain 7.9.6절과 8.9.8절).
struct TerrainEditNotice {
    ui::NoticeKind kind = ui::NoticeKind::Warning;
    Text message;
};

} // namespace rocks
