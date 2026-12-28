#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks {

// 패널의 콤보가 고르게 하는 section의 크기와 수다(TerrainSizing이 허용하는 값 모두). New와 Resize
// 도구가 함께 쓴다.
inline constexpr int32 TerrainSectionSizes[] = {7, 15, 31, 63, 127, 255};
inline constexpr int32 TerrainSectionCounts[] = {1, 2};

// 항목의 글이다. 예: "63×63 Quads", "2×2 Sections".
Text TerrainSectionSizeText(int32 quads) noexcept;
Text TerrainSectionCountText(int32 count) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
