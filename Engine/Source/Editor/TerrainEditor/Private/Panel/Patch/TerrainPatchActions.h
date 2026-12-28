#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

#include "TerrainPatchAction.h"
#include "TerrainPatchActionOutcome.h"

namespace rocks {

class TerrainPaintLayerSource;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// action을 patches 모두에 undo 하나로 한다(Docs/Design/Terrain 15.11절). 거절한 패치는 건너뛰고
// 나머지에는 한다. 하나라도 실패하면 모두 되돌린다. 아무것도 바꾸지 않았으면 undo도 생기지 않는다.
// 패치나 지형을 빌리고 있지 않은 UI 콜백에서 부른다.
//
// 사용 예:
//   const auto outcome = RunTerrainPatchAction(world, history, service.PaintLayers(),
//                                              TerrainPatchAction::SnapToTerrain, patches);
//   const Text message = TerrainPatchActionMessage(TerrainPatchAction::SnapToTerrain, outcome);
//   if (message.IsValid()) { ... 알림을 띄운다 ... }
TerrainPatchActionOutcome RunTerrainPatchAction(World& world, editor::TransactionHistory& history,
                                                TerrainPaintLayerSource& paintLayers,
                                                TerrainPatchAction action,
                                                Span<const ObjectHandle> patches) noexcept;

// 사용자에게 알릴 글이다. 모두 했으면 무효 Text다.
Text TerrainPatchActionMessage(TerrainPatchAction action,
                               const TerrainPatchActionOutcome& outcome) noexcept;

// 단추의 글이다.
Text TerrainPatchActionName(TerrainPatchAction action) noexcept;

// 단추의 툴팁이다.
Text TerrainPatchActionToolTip(TerrainPatchAction action) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
