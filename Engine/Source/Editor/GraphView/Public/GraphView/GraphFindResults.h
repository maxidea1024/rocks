#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphFind.h>
#include <GraphView/GraphViewModelListener.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

class SearchBox;
class TextLabel;
class TextShaper;
class TreeView;

} // namespace rocks::ui

namespace rocks::editor {

class GraphFindTree;

// 그래프 찾기 화면이다(Docs/Design/NodeGraph 11.4.14절 GD-V112–GD-V118 — UE SFindInMaterial). 위
// 검색 칸과 아래 결과 나무다. Enter를 누르면 캔버스가 연 문서 전체(하위 그래프 포함)에서 찾는다.
// 줄을 고르면 캔버스가 그 노드나 주석으로 간다. 지워진 것의 줄은 다음 배치에서 뺀다.
//
// 사용 예:
//   auto results = SharedPtr<GraphFindResults>::TryMake(allocator, allocator, shaper);
//   if (!results || !results.Value()->Initialize()) { ... }
//   results.Value()->SetSource(&words);          // 편집기 고유의 검색 글(없어도 된다)
//   if (auto connected = results.Value()->Connect(canvas); !connected) { ... }
//
// 수명: 캔버스와 모델은 약하게 쥔다. UI 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphFindResults final : public ui::Element,
                                                   private GraphViewModelListener {
    ROCKS_UI_ELEMENT(GraphFindResults, Element)

public:
    GraphFindResults(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphFindResults() noexcept override;

    GraphFindResults(const GraphFindResults&) = delete;
    GraphFindResults& operator=(const GraphFindResults&) = delete;

    // 부품을 만든다. 다른 함수보다 먼저 부른다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // 찾을 캔버스다(null이면 뗀다). 캔버스가 모델을 바꾼 뒤에도 다시 부른다. 모델이 바뀌면 결과를
    // 비우고 검색어는 둔다. 오류: Initialize 전 NotReady, 구독 할당 실패(떼어진 상태가 된다).
    Result<void> Connect(const SharedPtr<GraphCanvas>& canvas) noexcept;

    // 결과로 갈 때 쓸 캔버스를 고르는 함수다. graph는 갈 그래프다. 탭이 여럿인 창이 그 그래프를
    // 이미 보이는 탭을 준다(GraphTabs::Reveal). 정하지 않았거나 null을 주면 Connect한 캔버스다. 이
    // 요소보다 먼저 사라지면 먼저 비운다.
    void SetReveal(Delegate<SharedPtr<GraphCanvas>(Guid graph)>&& reveal) noexcept;

    // 편집기 고유의 검색 글이다(null이면 없음). 이 요소보다 먼저 사라지면 먼저 null로 바꾼다.
    void SetSource(GraphFindSource* source) noexcept {
        source_ = source;
    }

    // text로 찾는다(검색 칸에 치고 Enter를 누른 것과 같다). 빈 글이면 결과를 비운다. 오류:
    // Initialize 전·연결 전 NotReady, 모델 읽기 오류, FindInGraphs 오류(결과가 빈다).
    Result<void> Search(StringView text) noexcept;

    // 정해진 노드를 결과로 보인다(쓰는 곳 찾기 등 — UE PopulateSearchItems). 검색 칸은 비운다.
    // 오류: Search와 같다. nodes가 비었으면 지금 결과를 그대로 두고 성공이다.
    //
    // 사용 예:
    //   (void)results->ShowNodes(usages.View());
    Result<void> ShowNodes(Span<const Guid> nodes) noexcept;

    // 검색 칸에 초점을 주고 글을 모두 고른다(UE FocusForUse). 탭을 막 열어 아직 창에 붙지
    // 않았으면 다음 배치에서 준다.
    void FocusSearch() noexcept;

    // 결과를 비운다("No Results found"도 지운다).
    void Clear() noexcept;

    // 지금 결과다(다음 찾기·배치까지 유효하다).
    Span<const GraphFindItem> Items() const noexcept;
    // 찾았지만 맞는 것이 없어 "No Results found"를 보이는지다.
    bool ShowsNoResults() const noexcept;

    // 부품이다(Initialize 전이면 null).
    ui::SearchBox* SearchField() const noexcept;
    ui::TreeView* Tree() const noexcept;

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    void Disconnect() noexcept;
    void OnSearchCommitted(StringView text, ui::TextCommitReason reason) noexcept;
    void OnItemClicked(uint64 key) noexcept;
    void OnItemsSelected(ui::SelectionCause cause) noexcept;
    // 검색 칸에 초점을 주려 해 본다(창에 붙지 않았거나 초점을 줄 수 없으면 거짓).
    bool TryFocusSearch() noexcept;
    // 줄이 가리키는 노드나 주석으로 간다.
    void Reveal(uint64 key) noexcept;
    // 지금 검색어로(nodes가 있으면 그 노드로) 결과를 만들어 보인다.
    Result<void> Collect(Optional<Span<const Guid>> nodes) noexcept;
    // text를 이 창의 언어로 푼다. 비어 있으면(말풍선 없음, 이름 없는 핀) 빈 글이다.
    Result<void> ResolveShownText(const Text& text, String& out) const noexcept;
    // 결과를 바꿔 모두 펼쳐 보인다.
    Result<void> Show(Array<GraphFindItem>&& items, bool searched) noexcept;
    // 문서에서 사라진 줄을 뺀다(실패는 Warning을 남긴다).
    void Prune() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<GraphFindTree> found_;
    SharedPtr<ui::SearchBox> searchBox_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::TextLabel> noResults_;
    WeakPtr<GraphCanvas> canvas_;
    WeakPtr<GraphViewModel> model_;
    GraphFindSource* source_ = nullptr;
    Delegate<SharedPtr<GraphCanvas>(Guid)> reveal_;
    bool prunePending_ = false;
    // 핀 줄도 다시 봐야 하는지다.
    bool prunePins_ = false;
    bool focusPending_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
