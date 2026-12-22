#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

// inventory 견본 에셋의 경로와 짓기 함수다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 c). 모두 고정 id라 다시 만들어도 참조가 이어진다(액션·입력
// context id는 UiInventorySample/InventorySampleNames.h). 짓기 함수는 소유 스레드에서 부르고 안에서
// objects의 소유 접근 범위를 연다. 실패하면 일부만 채워질 수 있다(부른 쪽은 그 패키지를 저장하지
// 않는다).
namespace rocks::inventory_sample {

inline constexpr StringView InventoryUseActionPath = "/Game/Input/IA_InventoryUse";
inline constexpr StringView InventoryViewActionPath = "/Game/Input/IA_InventoryView";
inline constexpr StringView InventoryInputContextPath = "/Game/Input/IC_Inventory";
inline constexpr StringView InventoryEntryAssetPath = "/Game/Ui/W_InventoryEntry";
inline constexpr AssetId InventoryEntryAssetId{Guid{0x2c8e51b7f4094ad3ull, 0x8a1d7f36c2e5b049ull}};
inline constexpr StringView InventoryScreenAssetPath = "/Game/Ui/W_Inventory";
inline constexpr AssetId InventoryScreenAssetId{Guid{0x61f3a80d92bc4e17ull, 0xa4c97e0b53d8261full}};

// 동작 표시줄에 보이는 두 액션의 이름이다(에셋 문구).
inline constexpr StringView InventoryUseDisplayName = "Use";
inline constexpr StringView InventoryViewDisplayName = "Switch View";
// 두 액션의 key다(패드, 키보드 — UE key 이름). navigation이 쓰는 key(방향키·Tab·D-pad)는 초점을
// 가진 목록이 먼저 먹어 화면 동작까지 오지 않으므로 넣지 않는다.
inline constexpr StringView InventoryUseKeys[] = {"Gamepad_FaceButton_Bottom", "Enter"};
inline constexpr StringView InventoryViewKeys[] = {"Gamepad_LeftShoulder", "V"};

// 엔트리 트리의 Widget 이름이다(선택 테두리는 InventoryEntrySelectionName).
inline constexpr StringView InventoryEntryIconName = "Icon";
inline constexpr StringView InventoryEntryNameName = "Name";
inline constexpr StringView InventoryEntryQuantityName = "Quantity";

// asset(InputAction)을 고른 항목 사용 액션으로 채운다(Boolean, 이름 InventoryUseDisplayName). 오류:
// Resolve·Text 만들기 오류.
ROCKS_UIINVENTORYSAMPLETOOLS_API Result<void> BuildInventoryUseAction(ObjectRegistry& objects,
                                                                      ObjectHandle asset) noexcept;
// asset(InputAction)을 보기 전환 액션으로 채운다(Boolean, 이름 InventoryViewDisplayName). 오류는
// 위와 같다.
ROCKS_UIINVENTORYSAMPLETOOLS_API Result<void> BuildInventoryViewAction(ObjectRegistry& objects,
                                                                       ObjectHandle asset) noexcept;

// context(InputContext)에 두 액션(use·view — 액션 에셋 handle)을 잇고 InventoryUseKeys·
// InventoryViewKeys를 이 순서로 묶는다. 오류: Resolve·참조·할당 오류.
ROCKS_UIINVENTORYSAMPLETOOLS_API Result<void>
BuildInventoryInputContext(ObjectRegistry& objects, ObjectHandle context, ObjectHandle use,
                           ObjectHandle view) noexcept;

// asset(WidgetAsset)을 목록 엔트리로 짓는다: controller InventoryEntryWidget, 루트 BorderWidget
// "Selection" 안 가로 상자에 색 칸 "Icon"(tint ← Item.iconColor), 이름 "Name"(text ← Item.name),
// 수량 "Quantity"(text ← IntToText(Item.quantity)), ViewModel 정의 "Item"(Manual). 오류:
// Resolve·Widget 만들기·확장 오류(이미 지은 에셋이면 AlreadyExists).
ROCKS_UIINVENTORYSAMPLETOOLS_API Result<void> BuildInventoryEntry(ObjectRegistry& objects,
                                                                  ObjectHandle asset) noexcept;

// asset(WidgetAsset)을 inventory 화면으로 짓는다: controller InventoryScreen, 바탕 BorderWidget 안
// 세로 상자에 제목과 WidgetSwitcher "Views"(TileView "Tiles", ListView "Rows" — 처음 보이는 것은
// Rows). 두 목록은 엔트리 에셋 InventoryEntryAssetId·엔트리 ViewModel "Item"을 쓰고 `items`가
// ViewModel 정의 "Inventory"(Manual)의 `items`에 결합된다. 오류는 BuildInventoryEntry와 같다.
//
// 사용 예(열린 패키지의 대표 에셋):
//   if (auto built = BuildInventoryScreen(set.Registry(), asset.Value()); !built) { ... }
ROCKS_UIINVENTORYSAMPLETOOLS_API Result<void> BuildInventoryScreen(ObjectRegistry& objects,
                                                                   ObjectHandle asset) noexcept;

} // namespace rocks::inventory_sample
