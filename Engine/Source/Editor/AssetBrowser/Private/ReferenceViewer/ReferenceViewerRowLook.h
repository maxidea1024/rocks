#pragma once

#include <UiCore/ColorRef.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// Reference Viewer 행의 아이콘·색이다(Docs/Design/RocksStrata 33.14절 4 — ReferenceViewerPanel::
// LookOf). 에셋 행은 종류 등록부 아이콘·색(없으면 일반 파일), Missing은 경고, More는 흐린 줄임표다.
struct ReferenceViewerRowLook {
    ui::VectorImageKey icon{};
    ui::ThemeSlot tint = ui::ThemeSlot::Foreground;
    ui::ColorRef nameColor{.source = ui::ColorSource::Theme, .slot = ui::ThemeSlot::Foreground};
};

} // namespace rocks::editor
