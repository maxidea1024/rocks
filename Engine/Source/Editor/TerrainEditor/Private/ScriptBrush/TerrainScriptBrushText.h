#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainScriptBrushState.h"

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainEditor/TerrainBrushFailure.h>

namespace rocks {

// 스크립트 brush의 화면 글이다(Docs/Design/Terrain 18.10절). 원문은 UE의 것을 따른다.

// brush가 실패한 까닭이다. 예: "its script failed".
Text TerrainScriptBrushReasonText(TerrainBrushFailureReason reason) noexcept;
// 상태 칸의 툴팁이다. None이면 빈 글이다. reason은 Failed일 때만 쓴다.
Text TerrainScriptBrushStateText(TerrainScriptBrushState state,
                                 TerrainBrushFailureReason reason) noexcept;

// brush 하나가 실패했다. 알림 상자의 글이다.
Text TerrainScriptBrushFailedText(StringView brush, TerrainBrushFailureReason reason) noexcept;
// 단 count개가 실패했거나, 실패한 brush를 모른다.
Text TerrainScriptBrushesFailedText(usize count) noexcept;
// 지형의 brush를 읽지 못해 갱신하지 않는다.
Text TerrainScriptBrushesUnreadText() noexcept;
// 다시 그리는 데 오래 걸린다.
Text TerrainScriptBrushesUpdatingText() noexcept;
// count개의 brush가 edit layer에 붙지 않았다.
Text TerrainUnassignedScriptBrushesText(usize count) noexcept;

// edit layer의 종류(kind는 표시 이름)가 brush를 받지 않는다(UE).
Text TerrainScriptBrushLayerRefusedText(const Text& kind) noexcept;
// edit layer가 잠겨 붙은 brush를 바꿀 수 없다.
Text TerrainScriptBrushLayerLockedText() noexcept;
// 새 brush가 아무것도 바꾸지 않아 놓지 않았다. brush는 클래스의 이름이다.
Text TerrainScriptBrushNothingText(StringView brush) noexcept;
// 복제할 수 없는 brush다(prefab 배치의 Actor, 저장하지 않는 Actor).
Text TerrainScriptBrushNotCopiedText() noexcept;
// 스크립트 brush를 바꾸지 못했다.
Text TerrainScriptBrushFailedChangeText() noexcept;
// 다른 편집이 끝나지 않아 스크립트 brush를 바꿀 수 없다.
Text TerrainScriptBrushBusyText() noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
