#pragma once

#include <EditorFramework/Shell/AssetPickerSelectionMode.h>
#include <EditorFramework/Shell/AssetPickerViewMode.h>

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋 선택기 더 거르기다(참이면 보인다 — UE OnShouldFilterAsset의 반대 뜻).
using AssetPickerFilter = Delegate<bool(AssetId)>;
// 에셋 선택기 고름 알림이다(보기 순서 id — 호출 동안만 산다).
using AssetPickerCallback = Delegate<void(Span<const AssetId>)>;
// 에셋 선택기의 목록을 다시 거르게 한다(UE FRefreshAssetViewDelegate).
using AssetPickerRefresh = Delegate<void()>;

// 에셋 선택기 설정이다(Docs/Design/RocksStrata 33.13절 3 — UE FAssetPickerConfig). 셸
// ShellAssetBrowsing::MakeAssetPicker로 선택기를 만드는 쪽(Inspector 에셋 칸·Open Level 대화상자)이
// 채운다. 선택기가 types를 복사하고 delegate를 옮겨 쥔다.
//
// 사용 예(레벨 하나 고르기):
//   const TypeId levels[] = {LevelAssetTypeId};
//   AssetPickerConfig config{.types = levels, .selection = AssetPickerSelectionMode::Single};
//   config.onConfirmed = AssetPickerCallback::CreateLambda([](Span<const AssetId> ids) noexcept
//   {});
struct AssetPickerConfig {
    // 허용 타입이다(부모 사슬로 맞춘다 — 파생 포함, UE bRecursiveClasses). 비면 모든 형식이다.
    Span<const TypeId> types{};
    // 더 거르기다(거짓이면 뺀다 — 비면 거르지 않는다).
    AssetPickerFilter filter{};
    // UE 기본값(Multi·Tile)과 같다.
    AssetPickerSelectionMode selection = AssetPickerSelectionMode::Multi;
    AssetPickerViewMode view = AssetPickerViewMode::Tile;
    // 처음 고를 에셋이다(null이면 없음 — 목록에 없으면 고르지 않는다).
    AssetId initialSelection{};
    // 열릴 때 검색 상자에 초점을 줄지다(UE bFocusSearchBoxWhenOpened).
    bool focusSearch = true;
    // 보이는 에셋을 다른 화면으로 끌 수 있는지다(UE bAllowDragging — UE의 기본값은 참이다). 끌면
    // AssetDragOperation이고, 여럿을 골랐으면 모두 실린다. 메뉴와 대화상자에서는 끌 곳이 없다.
    bool allowDragging = false;
    // null이 아니면 선택기가 만들어질 때 채운다(UE RefreshAssetViewDelegates). filter의 답이 바뀌면
    // 부른다. 색인이 바뀐 것도 이때 본다. 선택기가 사라진 뒤 불러도 된다. 가리킨 것은 만드는 동안만
    // 쓴다.
    AssetPickerRefresh* refresh = nullptr;
    // 고름이 바뀜(누름·화살표)과 확정(두 번 누르기·Enter)이다.
    AssetPickerCallback onSelected{};
    AssetPickerCallback onConfirmed{};
};

} // namespace rocks::editor
