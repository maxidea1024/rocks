#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <GraphView/GraphActionKeyText.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/DragOperation.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class SearchBox;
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
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 항목을 모두 뺀다. 오류: 할당 실패.
    Result<void> ClearEntries() noexcept;
    void OnSearchChanged(StringView text) noexcept;
    void OnItemDoubleClicked(uint64 key) noexcept;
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
    bool initialized_ = false;
};

} // namespace rocks::editor
