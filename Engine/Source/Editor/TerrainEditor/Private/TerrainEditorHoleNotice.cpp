#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorHoleNotice.h"

#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>
#include <Terrain/TerrainAllocator.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks {

namespace {

constexpr TextLiteral HoleNoticeText =
    Loc("TerrainEditor.HolesNeedMaterial",
        "Assign a regular, non-engine material to the terrain to see holes created with the "
        "visibility tool.");

} // namespace

ui::NotificationInfo TerrainEditorHoleNotice::MakeInfo() noexcept {
    ui::NotificationInfo info(TerrainAllocator());
    info.text = Text(HoleNoticeText);
    info.expireDuration = TerrainHoleNoticeExpire;
    return info;
}

void TerrainEditorHoleNotice::Show() noexcept {
    if (!shown_.IsExpired()) {
        return;
    }

    if (auto added = notifications_.Add(MakeInfo())) {
        shown_ = added.Value();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
