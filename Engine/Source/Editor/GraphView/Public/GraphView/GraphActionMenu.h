#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <GraphView/GraphActionMenuStyle.h>
#include <NodeGraphTools/GraphActionSearch.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/MenuStyle.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class SearchBox;
class TextShaper;
class TreeView;

} // namespace rocks::ui

namespace rocks::editor {

class GraphActionMenuSource;

// 노드 생성 메뉴다(Docs/Design/NodeGraph 11.4.7절 GD-V49 — UE
// SGraphEditorActionMenu·SGraphActionMenu). 위 검색 상자 + 분류 나무(TreeView)다.
// 항목(GraphActionEntry — NodeGraphTools가 모은 것)을 받아 정렬하고(SortGraphActions),
// 검색어(GraphActionTerms)에 맞는 항목만 분류 나무(`|`로 나눈 분류 경로)로 보인다. 같은 부모
// 아래에서는 grouping 큰 것, 그다음 분류가 항목보다 먼저, 이름순(대소문자 무시)이다(UE
// AlphabeticalNodeCompare — 분류의 grouping은 그 안 항목의 최대값). 검색어가
// 있거나 보이는 항목이 GraphActionMenuExpandAllBelow 미만이면 모두 펼친다. 검색어가 있으면
// 점수(ScoreGraphAction)가 가장 높은 항목을 고른다(같으면 정렬 순서가 앞선 것). 검색어가 없으면
// 고른 항목이 없다.
//
// 키: 검색 상자 초점에서 위·아래는 보이는 항목(잎) 사이로 고른 항목을 옮긴다(분류 칸은 건너뛰고
// 끝에서 멈춘다 — UE SelectNextAction). Enter는 고른 항목을 실행하고, 없으면 보이는 항목이 하나일
// 때 그것을 실행한다(UE TryToSpawnActiveSuggestion). 잎을 누르면 실행하고, 분류를 누르면 펼침을
// 바꾼다. 잎의 tooltip은 항목 tooltip이다(비면 없음).
//
// 실행은 처리기(onChoose)를 부르는 것뿐이다 — 메뉴 닫기·명령 만들기는 처리기(캔버스)가 한다.
// 처리기는 항목 사본을 받고, 그 안에서 이 메뉴를 닫아 부숴도 된다(호출 동안 자기 참조를 쥔다).
//
// 사용 예(캔버스가 메뉴 factory에서):
//   auto menu = SharedPtr<GraphActionMenu>::TryMake(allocator, allocator, shaper, platform);
//   if (!menu) { return Failure(menu.Error()); }
//   auto ready = menu.Value()->Initialize(entries.View(),
//   GraphActionMenu::ChooseHandler::CreateRaw(
//       this, &GraphCanvas::ChooseAction));
//
// 수명: 항목 문자열은 등록 서술·schema 정적 data를 빌린다 — 등록표가 바뀌기 전에 메뉴를
// 닫는다(캔버스는 바깥 모델 통지에서 닫는다). shaper는 공유로 쥔다. UI 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphActionMenu final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphActionMenu, Element)

public:
    // 항목 실행 처리기다(인자는 고른 항목의 사본 — 처리기 안에서만 유효하다).
    using ChooseHandler = Delegate<void(const nodegraph::GraphActionEntry&)>;

    // platform은 검색 상자의 클립보드다(빈 값이면 붙여넣기·복사가 없다).
    GraphActionMenu(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                    ui::Platform platform) noexcept;
    ~GraphActionMenu() noexcept override;

    GraphActionMenu(const GraphActionMenu&) = delete;
    GraphActionMenu& operator=(const GraphActionMenu&) = delete;

    // 항목을 복사해 정렬하고 부품(검색 상자·나무)을 만든 뒤 검색어 없이 첫 목록을 보인다. 오류: 두
    // 번 부르면 AlreadyExists, 빈 shaper InvalidArgument, 할당 실패 OutOfMemory, 검색 글 만들기
    // 오류.
    Result<void> Initialize(Span<const nodegraph::GraphActionEntry> entries,
                            ChooseHandler&& onChoose) noexcept;

    // 검색어를 바꾼다(검색 상자 글도 바꾼다 — 검색 상자의 바뀜과 같은 길). 오류: 할당 실패(목록은
    // 비운 채다).
    Result<void> SetSearch(StringView text) noexcept;

    StringView Search() const noexcept {
        return search_.View();
    }

    // 정렬한 항목 수와 index번째 항목이다(index는 정렬 순서 — 범위 밖은 Fatal이 아니라 빈 항목).
    usize EntryCount() const noexcept {
        return entries_.Size();
    }

    const nodegraph::GraphActionEntry& EntryAt(usize index) const noexcept;

    // 지금 검색어에 맞아 보이는(접힌 분류 안 포함) 항목 수다.
    usize ShownEntryCount() const noexcept {
        return shownCount_;
    }

    // 지금 고른 항목(정렬 순서 번호)이다. 분류 칸을 골랐거나 고른 것이 없으면 비었다.
    Optional<usize> SelectedEntry() const noexcept;

    // 펼친 분류 안에서 지금 보이는 항목을 위에서부터 out에 넣는다(정렬 순서 번호 — 진단·시험).
    // 오류: 할당 실패.
    Result<void> VisibleEntries(Array<usize>& out) const noexcept;

    // 고른 항목을 보이는 다음(step > 0)·앞(step < 0) 항목으로 옮긴다(끝에서 멈춘다). 고른 항목이
    // 없으면 처음 보이는 항목을 고른다. 보이는 항목이 없으면 아무것도 하지 않는다.
    void SelectNext(int32 step) noexcept;

    // Enter다: 고른 항목을 실행하고, 없으면 보이는 항목이 하나일 때 그것을 실행한다. 실행했으면
    // 참이다.
    bool Confirm() noexcept;

    // index번째 항목(정렬 순서)을 실행한다(잎 누름과 같다). 범위 밖이면 거짓이다.
    bool ChooseEntry(usize index) noexcept;

    void SetStyle(const GraphActionMenuStyle& style) noexcept;

    const GraphActionMenuStyle& Style() const noexcept {
        return style_;
    }

    // 부품이다(Initialize 전이면 null — 시험·초점).
    ui::SearchBox* SearchField() const noexcept;
    ui::TreeView* Tree() const noexcept;

    // 초점은 검색 상자로 넘긴다(UE SGraphActionMenu 열면 검색 상자 초점).
    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           ui::KeyChord chord) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

    // 행 원본·행이 쓰는 나무 조회다(키는 마디 번호 — 0은 보이지 않는 뿌리이고 ChildCount(0)·
    // ChildKey(0, i)가 뿌리 행이다).
    uint32 ChildCount(uint64 key) const noexcept;
    uint64 ChildKey(uint64 key, uint32 index) const noexcept;
    bool IsCategoryKey(uint64 key) const noexcept;
    // 마디의 표시 이름(분류 조각 또는 항목 이름)·tooltip(항목만)이다. 모르는 키는 빈 글이다.
    StringView KeyLabel(uint64 key) const noexcept;
    StringView KeyToolTip(uint64 key) const noexcept;
    // 마디 이름 안 검색어 일치 구간(이름 byte — 대소문자 무시 ASCII 일치)을 out에 넣는다(비우고
    // 채운다). 오류: 할당 실패.
    Result<void> KeyHighlights(uint64 key, Array<ui::TextByteRange>& out) const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    Allocator& RowAllocator() const noexcept {
        return allocator_;
    }

protected:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    // 분류 나무 마디다. 0번은 뿌리(보이지 않음)다. entry가 NoEntry면 분류다.
    struct MenuNode {
        StringView label;
        uint32 parent = 0;
        uint32 entry = 0;
        // 정렬한 자식 목록(children_)의 시작과 수다.
        uint32 firstChild = 0;
        uint32 childCount = 0;
        // 정렬 묶음이다(분류는 안의 항목 중 가장 큰 값).
        int32 grouping = 0;
    };

    Result<void> BuildParts() noexcept;
    // 검색어로 보이는 항목을 고르고 분류 나무를 다시 만든 뒤 나무를 새로 고친다.
    Result<void> Rebuild() noexcept;
    Result<void> BuildTree(Span<const uint32> shown) noexcept;
    // parent 아래 이름이 label인 분류 마디(없으면 만든다)다.
    Result<uint32> FindOrAddCategory(uint32 parent, StringView label, int32 grouping) noexcept;
    // 정렬한 항목 번호의 잎 마디 키다(보이지 않으면 0).
    uint64 KeyOfEntry(uint32 entry) const noexcept;
    // 나무에서 key 하나만 고르고 보이게 한다(0이면 고름을 비운다).
    void SelectKey(uint64 key) noexcept;
    // 펼친 분류를 따라 보이는 잎 키를 위에서부터 모은다.
    Result<void> CollectVisibleLeaves(uint32 node, Array<uint64>& out) const noexcept;
    void OnSearchChanged(StringView text) noexcept;
    void OnSearchCommitted(StringView text, ui::TextCommitReason reason) noexcept;
    void OnItemClicked(uint64 key) noexcept;
    // 처리기를 부른다(자기 참조를 쥐고 항목을 복사한다).
    void Run(uint32 entry) noexcept;

    static constexpr uint32 NoEntry = NumericLimits<uint32>::Max();

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    GraphActionMenuStyle style_;
    ui::MenuStyle menuStyle_;
    ChooseHandler onChoose_;
    Array<nodegraph::GraphActionEntry> entries_;
    Array<nodegraph::GraphActionSearchText> texts_;
    nodegraph::GraphActionTerms terms_;
    String search_;
    Array<MenuNode> nodes_;
    Array<uint32> children_;
    // 정렬한 항목 번호 → 잎 마디 번호(보이지 않으면 0)다.
    Array<uint32> entryNodes_;
    usize shownCount_ = 0;
    SharedPtr<GraphActionMenuSource> source_;
    SharedPtr<ui::SearchBox> searchBox_;
    SharedPtr<ui::TreeView> tree_;
    bool initialized_ = false;
};

// 보이는 항목이 이 수보다 적으면 검색어가 없어도 모두 펼친다(UE SGraphActionMenu ShouldExpandNodes
// — NumActions < 10).
inline constexpr usize GraphActionMenuExpandAllBelow = 10;

} // namespace rocks::editor
