#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <UiScreens/Screen.h>

namespace rocks::inventory_sample {

// inventory 견본 화면의 controller다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 3항·6항 b — UE CommonUI UCommonActivatableWidget 파생 화면). 화면 에셋(W_Inventory)의
// 트리는 WidgetSwitcher `Views` 아래 TileView `Tiles`(0번)와 ListView `Rows`(1번)이고 두 목록의
// `items`가 `Inventory` 슬롯의 InventoryViewModel 배열에 결합된다. 조작은 화면이 맡는다(UE처럼
// 목록이 아니라 화면 입력):
// - 사용(InventoryUseActionId — 패드 Accept·Enter): 보이는 목록의 고른 항목 수량을 하나
//   줄인다(0이면 그대로 두고 Info 로그). 고른 항목이 없으면 Info 로그다.
// - 보기 전환(InventoryViewActionId — 패드 왼쪽 위 버튼·Tab): 다른 목록을 보이고 고른 항목을 그
//   목록에서 고르고 그 행으로 navigation한다(초점이 따라간다 — 고른 항목이 없으면 첫 행).
// - 닫기: 화면 기본 뒤로(Back)다(동작 표시줄에 보인다).
// 화면은 활성인 동안 입력 context InventoryInputContextId를 플레이어에 넣고(올리는 쪽이 그 에셋을
// 상주시킨다 — Screen::SetInputMapping), 열리면 보이는 목록에 초점을 두고 고른 항목이 없으면 첫
// 항목을 고른다(첫 방향키가 둘째 항목으로 간다).
// 동작은 처음 초기화 때 BindAction으로 묶어 동작 표시줄에 보인다. 열기·닫기·사용·보기 전환마다
// `[Info][InventorySample]` 줄을 남긴다(Sandbox self-test가 읽는다 — UH3e4). 보기를 떠나거나 닫을
// 때는 그 목록의 항목 수와 붙은 엔트리 수도 남긴다(항목이 많아도 엔트리는 보이는 만큼만 만든다).
//
// 사용 예(화면 스택에 올리기):
//   auto pushed = stack.PushScreen(inventoryScreenClass);   // 에셋 controller
//   (void)screen.SetViewModel(objects, InventoryViewModelName, inventory);
//
// 스레드: 게임 lane(창 스레드)이다.
ROCKS_CLASS()
class ROCKS_UIINVENTORYSAMPLE_API InventoryScreen : public ui::Screen {
    ROCKS_GENERATED_BODY()

public:
    explicit InventoryScreen(Allocator& allocator) noexcept;

    // 사용 동작이다(보이는 목록의 고른 항목 수량 하나 줄임). 처리했으면 참이다 — 고른 항목이 없거나
    // 수량이 0이어도 참(누름을 먹는다), 트리·ViewModel을 찾지 못하면 Error 로그와 거짓이다.
    bool UseSelected() noexcept;
    // 보기 전환 동작이다. 처리했으면 참, 트리를 찾지 못하면 Error 로그와 거짓이다.
    bool ToggleView() noexcept;
    // 보이는 보기 번호다(InventoryTilesIndex·InventoryRowsIndex — 트리가 없으면 Tiles).
    uint32 ActiveView() const noexcept;

    void OnInitialized() noexcept override;
    void OnActivated() noexcept override;
    void OnDeactivated() noexcept override;

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    // 트리에서 이름이 name인 Widget이다(없으면 빈 handle).
    ObjectHandle FindNamed(StringView name) const noexcept;
    // 보기 번호 view의 목록 Widget이다(없으면 빈 handle).
    ObjectHandle ListOf(uint32 view) const noexcept;
    // 보기를 바꾼 뒤 초점을 toList로 옮긴다: selected(빈 handle 가능)가 그 목록에 있으면 고르고 그
    // 행으로, 없으면 첫 행으로, 목록이 비었으면 화면의 초점 대상으로. 실패는 로그다.
    void MoveFocusTo(ObjectHandle toList, ObjectHandle selected) noexcept;
    // 보기 view의 목록이 지금 붙인 엔트리 수와 항목 수를 Info로 남긴다(읽지 못하면 Error).
    void LogEntries(uint32 view) const noexcept;
    // 보이는 목록에 고른 항목이 없으면 첫 항목을 고른다(빈 목록이면 그대로).
    void SelectFirstItem() noexcept;

    ROCKS_NATIVE() ObjectRegistry* objects_ = nullptr;
};

} // namespace rocks::inventory_sample
