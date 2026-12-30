#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditLayerAction.h"

#include <Base/Types.h>
#include <Localization/Text.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class TerrainEditLayerList;
struct TerrainEditLayerEntry;

// edit layer 목록의 글이다(Docs/Design/Terrain 8.11.2절). 원문은 UE의 것이다.

// 할 수 있는 일의 글이다. layer는 그 일의 layer고, below는 그 아래(Collapse) 또는 맨
// 아래(CollapseAll) layer다. 없어도 된다. type은 Clear가 지울 대상이다. Reorder는 빈 글이다.
Text TerrainEditLayerActionText(TerrainEditLayerAction action, TerrainToolTargetType type,
                                const TerrainEditLayerEntry* layer,
                                const TerrainEditLayerEntry* below) noexcept;

// action을 할 수 없는 까닭이다. None이면 빈 글이다. layer가 없는 Create와 CollapseAll은 null을
// 준다. Clear와 SingleLayerKindExists는 여기서 다루지 않는다(TerrainEditBlockText,
// TerrainEditLayerKindExistsText).
Text TerrainEditLayerRefusalText(TerrainEditLayerAction action, TerrainEditLayerRefusal refusal,
                                 const TerrainEditLayerList& list,
                                 const TerrainEditLayerEntry* layer) noexcept;

// 하나만 둘 수 있는 종류의 layer가 이미 count개 있다.
Text TerrainEditLayerKindExistsText(Text&& kind, usize count) noexcept;

// 도구가 쓸 이름의 layer가 이미 있지만 종류가 다르다. wanted는 도구가 쓰는 종류의 이름이다.
Text TerrainEditLayerOtherKindText(const TerrainEditLayerEntry& layer, const Text& wanted) noexcept;

// 이름으로 쓸 수 없는 까닭이다.
Text TerrainEditLayerNameEmptyText() noexcept;
Text TerrainEditLayerNameInvalidText() noexcept;

// edit layer를 바꾸지 못했다.
Text TerrainEditLayerFailedText() noexcept;
// spline을 Splines layer에 반영하지 못해 합칠 수 없다.
Text TerrainEditLayerSplinesFailedText() noexcept;
// 다른 편집이 끝나지 않아 edit layer를 바꿀 수 없다.
Text TerrainEditLayerBusyText() noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
