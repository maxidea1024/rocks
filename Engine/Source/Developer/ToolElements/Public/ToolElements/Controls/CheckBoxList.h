#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/CheckState.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CheckBox;
class HeaderRow;
class ListView;
class TextShaper;

// 체크 상자가 붙은 항목 목록이다(UE SCheckBoxList — Docs/Design/UiToolkit 41.3절 a3b). 머리 줄은
// [모두 체크 상자 | 항목 열 글자], 그 아래는 선택 없는 목록이고 행마다 [체크 상자 | 항목 요소]다.
//
// - 머리 체크 상태: 켠 것·끈 것이 섞이면 Indeterminate, 모두 켜짐이면 Checked, 그 밖(빈 목록
//   포함)은 Unchecked다. 머리를 누르면 Checked가 아니면 모두 켜고 Checked면 모두 끈다.
// - 바뀜 콜백 인자는 항목 번호이고, 머리 체크로 모두 바뀌었으면 -1이다. SetItemChecked는 부르지
//   않는다(코드가 바꾼 것 — UE에 없는 Rocks 추가).
//
// 사용 예:
//   auto list = SharedPtr<CheckBoxList>::TryMake(allocator, allocator, shaper);
//   (void)list.Value()->Initialize({.itemHeaderLabel = Loc("Demo.Assets", "Assets")});
//   (void)list.Value()->AddItem(Loc("Demo.Rock", "Rock"), true);
//   Array<bool> values(allocator);
//   (void)list.Value()->Values(values);
class ROCKS_TOOLELEMENTS_API CheckBoxList : public Frame, private TableRowSource {
    ROCKS_UI_ELEMENT(CheckBoxList, Frame)

public:
    // 바뀐 항목 번호다(머리 체크면 -1).
    using ItemChangedCallback = Delegate<void(int32)>;

    struct Args {
        // 항목 열 머리 글자다(UE ItemHeaderLabel).
        Text itemHeaderLabel{};
        // 거짓이면 머리 체크 상자를 숨긴다(자리는 둔다 — UE Hidden).
        bool includeGlobalCheckBoxInHeaderRow = true;
        ItemChangedCallback onItemCheckStateChanged{};
    };

    CheckBoxList(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~CheckBoxList() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없으면 InvalidArgument, 그 밖은 글자·할당 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    // 항목을 뒤에 더하고 그 번호다. Initialize 전이면 NotReady, 빈 요소나 다른 트리에 있는
    // 요소(부모 있음·다른 Application의 루트)는 InvalidArgument다.
    Result<usize> AddItem(const Text& text, bool checked) noexcept;
    Result<usize> AddItem(const SharedPtr<Element>& content, bool checked) noexcept;
    // 범위 밖은 InvalidArgument다(뒤 항목 번호가 하나씩 당겨진다).
    Result<void> RemoveItem(usize index) noexcept;
    void RemoveAll() noexcept;
    // 범위 밖은 거짓이다.
    bool IsItemChecked(usize index) const noexcept;
    // 범위 밖은 InvalidArgument다.
    Result<void> SetItemChecked(usize index, bool checked) noexcept;
    // 항목 순서대로 체크 값을 채운다(UE GetValues — out은 비우고 채운다). 할당 실패는 그 오류다.
    Result<void> Values(Array<bool>& out) const noexcept;
    usize Count() const noexcept;
    CheckState HeaderState() const noexcept;
    CheckBox* HeaderCheckBox() const noexcept;
    ListView* List() const noexcept;
    HeaderRow* Header() const noexcept;

private:
    struct Item {
        uint64 key = 0;
        SharedPtr<Element> content;
        bool checked = false;
    };

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    void ReleaseRow(Element& row, TableItem item) noexcept override;

    // 키의 항목 번호다(키는 더한 순서로 커진다 — 이분 탐색).
    Optional<usize> IndexOfKey(uint64 key) const noexcept;
    void HandleItemChanged(uint64 key, CheckState state) noexcept;
    void HandleHeaderChanged(CheckState state) noexcept;
    void UpdateHeaderState() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Array<Item> items_;
    SharedPtr<HeaderRow> header_;
    SharedPtr<CheckBox> headerCheck_;
    SharedPtr<ListView> list_;
    ItemChangedCallback onChanged_{};
    CheckState headerState_ = CheckState::Unchecked;
    uint64 nextKey_ = 1;
    bool initialized_ = false;
};

} // namespace rocks::ui
