#pragma once

#include "InputKeyCatalog.h"
#include "InputKeyCategory.h"
#include "InputKeySearch.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <InputActions/InputKey.h>
#include <Localization/TextContext.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class SearchBox;
class StackPanel;
class TextShaper;
class TreeView;

} // namespace rocks::ui

namespace rocks::editor {

class InputKeyPickerRow;

// 키 콤보의 메뉴 내용이다(Docs/Design/InputActions 9.5절 — UE SKeySelector의 메뉴): 찾기 칸과 분류
// 트리. 열면 지금 키의 분류가 펼쳐지고 그 키가 골라져 있다. 찾는 동안에는 맞는 키의 분류가 모두
// 펼쳐지고 처음 맞는 키가 골라진다. 찾기 칸에서 위·아래는 고른 줄을 옮기고 Enter는 그 키를 고른다.
// 분류를 누르면 접거나 편다. 소유 스레드 전용이다.
//
// 사용 예(콤보의 메뉴를 만들 때):
//   auto picker = SharedPtr<InputKeyPicker>::TryMake(allocator, allocator);
//   auto ready = picker.Value()->Initialize({.shaper = shaper, .platform = platform,
//                                            .context = context, .current = key,
//                                            .onPicked = ...});
class InputKeyPicker final : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(InputKeyPicker, ui::Element)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 이름을 푸는 언어다. 검색도 이 언어의 이름을 본다.
        TextContextSnapshot context{};
        // 처음에 골라 둘 키다. 비우면 고르지 않는다(값이 여럿이거나 모르는 이름).
        Optional<input::InputKey> current{};
        // 고른 키다(비우는 항목이면 잘못된 키). 한 번만 부른다. 부르는 동안 이 판이 없어져도 된다.
        Delegate<void(input::InputKey)> onPicked{};
    };

    explicit InputKeyPicker(Allocator& allocator) noexcept;
    ~InputKeyPicker() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 찾는 글로 거른다. 빈 글이면 모두 보인다. 오류: 거르는 중의 할당 실패(전의 목록 그대로다),
    // 거른 뒤 펼치거나 고르는 중의 할당 실패(목록은 새것이고 고른 줄이 없을 수 있다).
    Result<void> SetSearchText(StringView text) noexcept;

    // 시험이 보는 부품이다.
    ui::SearchBox* Search() const noexcept;
    ui::TreeView* List() const noexcept;
    // 골라져 있는 키다. 분류가 골라졌거나 고른 것이 없으면 빈 값이다.
    Optional<input::InputKey> SelectedKey() const noexcept;
    // 이름이 name인 행이다(화면에 없으면 null).
    InputKeyPickerRow* FindRow(StringView name) const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 찾은 줄(found_)에서 한 분류가 차지하는 구간이다.
    struct Group {
        InputKeyCategory category = InputKeyCategory::Unbound;
        uint32 first = 0;
        uint32 count = 0;
    };

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

    Result<void> BuildParts(ui::StackPanel& column) noexcept;
    Result<void> ShowAll() noexcept;
    Result<void> ShowFound() noexcept;
    Result<void> SelectAndReveal(uint64 key) noexcept;
    const Group* FindGroup(uint64 key) const noexcept;
    // 줄 key를 고른다. 분류면 접거나 편다.
    void Choose(uint64 key) noexcept;
    void ChooseSelected() noexcept;
    void CommitSearch(StringView text, ui::TextCommitReason reason) noexcept;
    void MoveSelection(bool down) noexcept;
    ui::KeyReply PreviewSearchKey(const ui::KeyEvent& key) noexcept;

    Allocator& allocator_;
    Args args_{};
    InputKeyCatalog catalog_;
    InputKeySearch search_;
    Array<uint32> found_;
    Array<Group> groups_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::SearchBox> searchBox_;
    SharedPtr<ui::TreeView> tree_;
};

} // namespace rocks::editor
