#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

namespace rocks {

// 지형 패널에서 고른 edit layer의 스크립트 brush 목록이 있는
// 묶음이다(Docs/Design/Terrain 18.10.2절). 차례를 정하는 곳과 줄을 더하는 곳이 함께 쓴다.
constexpr StringView PanelScriptBrushCategory("Edit Layer Script Brushes");
constexpr TextLiteral PanelScriptBrushCategoryText =
    Loc("TerrainEditor.Panel.Category.ScriptBrushes", "Edit Layer Script Brushes");

} // namespace rocks
