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
    // 기본은 목록이 물려준 색이다(고르면 밝아진다).
    ui::ColorRef nameColor{ui::ColorSource::Foreground};
};

} // namespace rocks::editor
