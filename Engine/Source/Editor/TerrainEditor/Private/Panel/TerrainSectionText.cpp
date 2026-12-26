// section 크기와 수의 화면 글(Docs/Design/Terrain 7.9.6절과 8.9.8절).
#include "TerrainSectionText.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Localization/Loc.h>

namespace rocks {

namespace {

constexpr TextLiteral SectionSizeFormat =
    Loc("TerrainEditor.Panel.SectionSize.Option", "{Quads}\u00D7{Quads} Quads");
constexpr TextLiteral SectionOneText =
    Loc("TerrainEditor.Panel.SectionCount.One", "1\u00D71 Section");
constexpr TextLiteral SectionFourText =
    Loc("TerrainEditor.Panel.SectionCount.Four", "2\u00D72 Sections");

} // namespace

Text TerrainSectionSizeText(int32 quads) noexcept {
    return SectionSizeFormat.Format({{"Quads", quads}});
}

Text TerrainSectionCountText(int32 count) noexcept {
    return Text(count == 1 ? SectionOneText : SectionFourText);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
