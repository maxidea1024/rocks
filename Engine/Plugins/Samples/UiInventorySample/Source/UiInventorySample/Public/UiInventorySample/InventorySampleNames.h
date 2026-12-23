#pragma once

#include <Base/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>

// inventory 견본의 고정 이름과 id다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 6항 b·c). 견본 에셋을 쓰는 명령(ui-inventory-content — UH3e3)과 화면·엔트리 controller가
// 같은 값을 쓴다. 액션 id는 입력 액션 에셋 id의 값이다(화면이 BindAction으로 묶는다).
namespace rocks::inventory_sample {

// 화면 트리의 Widget 이름이다: 두 보기를 든 WidgetSwitcher, 그 0번 TileView, 1번 ListView.
inline constexpr StringView InventoryViewsName = "Views";
inline constexpr StringView InventoryTilesName = "Tiles";
inline constexpr StringView InventoryRowsName = "Rows";
// 보기 번호다(WidgetSwitcher 페이지 순서).
inline constexpr uint32 InventoryTilesIndex = 0;
inline constexpr uint32 InventoryRowsIndex = 1;

// 엔트리 트리의 선택 테두리(BorderWidget) 이름이다.
inline constexpr StringView InventoryEntrySelectionName = "Selection";

// ViewModel 정의 이름이다: 화면의 InventoryViewModel 슬롯과 엔트리의 InventoryItemViewModel 슬롯.
inline constexpr StringView InventoryViewModelName = "Inventory";
inline constexpr StringView InventoryItemViewModelName = "Item";

// 입력 액션 에셋 id(IA_InventoryUse — 고른 항목 사용, IA_InventoryView — 보기 전환)다.
inline constexpr Guid InventoryUseActionId{0x4b1d7c2e90a34f58ull, 0x9e61c3d07a5b2f14ull};
inline constexpr Guid InventoryViewActionId{0x7f20a9c4d81b4e36ull, 0xb35e1a6c94d07f28ull};
// 화면이 활성인 동안 플레이어에 넣는 입력 context 에셋 id(IC_Inventory)와 우선순위다(HUD context의
// 0보다 높다 — 같은 key를 화면이 먼저 본다).
inline constexpr Guid InventoryInputContextId{0x18e4d05fb37a4c92ull, 0x86c1f92e4da7305bull};
inline constexpr int32 InventoryInputContextPriority = 1;

// 엔트리 선택 테두리의 색이다(고름 — 강조 파랑, 고르지 않음 — 패널 바탕). 고른 색은 흰 글자와 대비
// 4.5 이상이다.
inline constexpr LinearColor InventoryEntrySelectedTint{0.03f, 0.16f, 0.50f, 1.0f};
inline constexpr LinearColor InventoryEntryNormalTint{0.12f, 0.12f, 0.14f, 1.0f};

} // namespace rocks::inventory_sample
