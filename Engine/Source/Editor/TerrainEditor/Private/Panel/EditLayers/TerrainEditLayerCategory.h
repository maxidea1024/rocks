#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

namespace rocks {

// 지형 패널에서 edit layer 목록이 있는 묶음이다(Docs/Design/Terrain 8.11.3절). 차례를 정하는 곳과
// 줄을 더하는 곳이 함께 쓴다.
constexpr StringView PanelEditLayerCategory("Edit Layers");
constexpr TextLiteral PanelEditLayerCategoryText =
    Loc("TerrainEditor.Panel.Category.EditLayers", "Edit Layers");

} // namespace rocks
