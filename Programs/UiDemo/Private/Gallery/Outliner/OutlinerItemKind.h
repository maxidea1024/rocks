#pragma once

#include <Base/Types.h>

namespace rocks::ui::gallery {

// Outliner 항목 종류다(UE SSceneOutliner의 World·폴더·액터 항목 — Docs/Design/UiToolkit 26.11절).
enum class OutlinerItemKind : uint8 {
    World,
    Folder,
    Actor
};

} // namespace rocks::ui::gallery
