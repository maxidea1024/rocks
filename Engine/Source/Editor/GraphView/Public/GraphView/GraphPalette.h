#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <GraphView/GraphActionKeyText.h>
#include <Localization/Text.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/DragOperation.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class MenuAnchor;
class MenuBuilder;
class SearchBox;
class TextLabel;
class TextShaper;
class TreeView;

} // namespace rocks::ui

namespace rocks::editor {

class GraphActionTree;

// 노드 팔레트다(Docs/Design/NodeGraph 11.4.13절 GD-V102–GD-V105 — UE SGraphPalette). 위 검색 상자와
// 분류 트리다. 항목을 캔버스(GraphCanvas)로 끌어 놓으면 캔버스가 노드를 만든다.
//
// 분류는 처음에 모두 펼치고, 검색어가 바뀌면 다시 모두 펼친다. 검색하면 점수가 가장 높은 항목을
// 고르고, 검색 상자에서 위·아래로 옮긴다. 항목을 누르면 고르기만 한다. 분류를 두 번 누르면 펼침을
// 바꾼다.
//
// 사용 예:
//   auto palette = SharedPtr<GraphPalette>::TryMake(allocator, allocator, shaper);
//   if (!palette || !palette.Value()->Initialize()) { ... }
//   Array<nodegraph::GraphActionEntry> entries(allocator);
//   (void)nodegraph::CollectNodeTypeActions(registry, domain, allocator, entries);
//   (void)palette.Value()->SetEntries(entries.View());
//
// 수명: 항목의 문자열은 빌린다. 다음 SetEntries가 끝날 때까지 살아 있어야 한다. 끌기는 글을 복사해
// 가므로 끄는 중에 항목을 바꿔도 된다. UI 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphPalette final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphPalette, Element)

public:
    // 항목 이름 앞에 보일 색이다(빈 값이면 색 칸이 없다).
    using SwatchSource = Delegate<Optional<LinearColor>(const nodegraph::GraphActionEntry&)>;
    using EntryHandler = Delegate<void(const nodegraph::GraphActionEntry&)>;
    // 항목의 문맥 메뉴에 넣을 것을 더한다. 메뉴는 항목보다 오래 살 수 있으므로 항목이 아니라 필요한
    // 값을 잡는다.
    using EntryMenuHandler = Delegate<void(const nodegraph::GraphActionEntry&, ui::MenuBuilder&)>;

    GraphPalette(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphPalette() noexcept override;

    GraphPalette(const GraphPalette&) = delete;
    GraphPalette& operator=(const GraphPalette&) = delete;

    // 부품을 만든다. 다른 함수보다 먼저 부른다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // 항목을 바꾼다. 검색어, 접은 분류, 고른 항목, 스크롤 자리는 그대로 둔다. 오류: Initialize 전
    // NotReady, 할당 실패(목록이 빈다).
    Result<void> SetEntries(Span<const nodegraph::GraphActionEntry> entries) noexcept;

    // 검색어를 바꾼다(검색 상자에 친 것과 같다). 오류: Initialize 전 NotReady, 할당 실패(목록이
    // 빈다).
    Result<void> SetSearch(StringView text) noexcept;

    // 정렬 순서로 index번째 항목이다(범위 밖이면 빈 항목).
    usize EntryCount() const noexcept;
    const nodegraph::GraphActionEntry& EntryAt(usize index) const noexcept;
    // 검색어에 맞는 항목 수다(접은 분류 안 포함).
    usize ShownEntryCount() const noexcept;
    // 고른 항목의 번호다(분류를 골랐거나 없으면 비었다).
    Optional<usize> SelectedEntry() const noexcept;

    // 항목마다 오른쪽 끝에 보일 키 글자를 주는 쪽이다. 다음에 묶는 행부터 쓰므로 바로 보이려면
    // RefreshKeyTexts를 부른다. 처리기가 쓰는 재료보다 이 요소가 오래 살면 먼저 비운다.
    void SetKeyTextSource(GraphActionKeyText&& source) noexcept;
    // 보이는 행의 키 글자를 다시 묻는다(단축키가 바뀐 뒤).
    void RefreshKeyTexts() noexcept;

    // 항목마다 이름 앞에 작은 색 칸을 두게 한다(GD-V148). 다음에 묶는 행부터 쓴다. 처리기가 쓰는
    // 재료보다 이 요소가 오래 살면 먼저 비운다(아래 두 처리기도 같다).
    void SetSwatchSource(SwatchSource&& source) noexcept;
    // 항목을 두 번 눌렀을 때다(GD-V148). 분류는 부르지 않고 펼침만 바꾼다.
    void SetOnEntryActivated(EntryHandler&& handler) noexcept;
    // 항목을 오른쪽 버튼으로 누르면 여는 메뉴를 채운다(GD-V148). 없으면 메뉴가 없다.
    void SetOnExtendEntryMenu(EntryMenuHandler&& handler) noexcept;
    // 항목이 하나도 없을 때 검색 상자 아래에 흐리게 보일 글이다(빈 글이면 보이지 않는다). 오류:
    // Initialize 전 NotReady, 셰이핑 오류.
    Result<void> SetEmptyText(const Text& text) noexcept;

    // index번째 항목의 메뉴를 창 좌표 window에 연다(오른쪽 버튼과 같다). 처리기가 없거나 범위
    // 밖이거나 열지 못하면 거짓이다.
    bool OpenEntryMenu(usize index, Vec2 window, uint32 user = 0) noexcept;
    // 항목 메뉴다(Initialize 전이면 null).
    ui::MenuAnchor* EntryMenu() const noexcept;

    // index번째 항목의 끌기 연산이다(행을 끌 때와 같다). 오류: 범위 밖 InvalidArgument, 할당 실패.
    Result<SharedPtr<ui::DragOperation>> MakeDrag(usize index) noexcept;

    // 트리 마디의 이름과 분류인지다(키는 Tree()의 항목 키다).
    StringView KeyLabel(uint64 key) const noexcept;
    bool IsCategoryKey(uint64 key) const noexcept;

    // 부품이다(Initialize 전이면 null).
    ui::SearchBox* SearchField() const noexcept;
    ui::TreeView* Tree() const noexcept;

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           ui::KeyChord chord) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 항목을 모두 뺀다. 오류: 할당 실패.
    Result<void> ClearEntries() noexcept;
    void OnSearchChanged(StringView text) noexcept;
    void OnItemDoubleClicked(uint64 key) noexcept;
    // window(창 좌표)에 있는 행의 항목이다(분류나 빈 곳이면 비었다).
    Optional<usize> EntryAtPoint(Vec2 window) const noexcept;
    Result<SharedPtr<ui::Element>> MakeEntryMenu() noexcept;
    // 항목이 있는지에 맞춰 빈 목록의 글을 보이거나 접는다.
    void UpdateEmptyText() noexcept;
    ui::PointerReply OnRowDrag(uint64 key, const ui::PointerEvent& event) noexcept;
    // 검색어로 트리를 다시 만들고 모두 펼친다. 돌려주는 값은 점수가 가장 높은 항목의 키다(없으면
    // 0). 실패는 Warning을 남기고 목록을 비운다.
    Result<uint64> Rebuild() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    String search_;
    SharedPtr<GraphActionTree> actions_;
    SharedPtr<ui::SearchBox> searchBox_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::TextLabel> empty_;
    SharedPtr<ui::MenuAnchor> entryMenu_;
    EntryHandler activated_;
    EntryMenuHandler extendMenu_;
    // 메뉴를 여는 항목이다(OpenEntryMenu가 여는 동안만 쓴다).
    usize menuEntry_ = 0;
    bool hasEmptyText_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
