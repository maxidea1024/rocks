#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Meta/TypeSchema.h>
#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks {

struct FoliagePaletteItem;

namespace editor {

class AssetKindRegistry;

} // namespace editor

// 수를 짧게 적는다. 1000부터 유효 숫자 셋과 K, M, B다("999", "1.23K", "45.6M").
Text FoliageShortCount(usize count) noexcept;

// item의 이름이다. 없는 에셋이면 그렇다는 글이다.
Text FoliageItemName(const FoliagePaletteItem& item) noexcept;
// 종류를 찾을 클래스다. 색인에 없는 새 에셋은 액터 타입인지로 정한다.
TypeId FoliageItemClass(const FoliagePaletteItem& item) noexcept;
// 이름, 종류, 정확한 수다. kinds는 null일 수 있다.
Text FoliageItemToolTip(const FoliagePaletteItem& item,
                        const editor::AssetKindRegistry* kinds) noexcept;
// 칠할 수 없거나 놓인 액터가 어긋난 까닭이다. 없으면 빈 글이다.
Text FoliageItemProblem(const FoliagePaletteItem& item) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
