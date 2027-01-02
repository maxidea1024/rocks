#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <GraphView/GraphActionKeyText.h>
#include <Localization/Text.h>
#include <NodeGraphTools/GraphActionSearch.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 노드 항목의 분류 트리다(Docs/Design/NodeGraph 11.4.13절 GD-V102 — 노드 메뉴 GraphActionMenu와
// 팔레트 GraphPalette가 함께 쓴다). 항목을 정렬해 쥐고, 검색어에 맞는 항목만 분류 경로(`|`로
// 나눔)로 묶어 TreeView에 준다. 같은 부모 아래에서는 grouping 큰 것, 그다음 분류가 항목보다 먼저,
// 이름순이다(UE AlphabeticalNodeCompare).
//
// 키는 마디 번호다. 0은 보이지 않는 뿌리이고, 다시 거르면(Filter) 번호가 바뀐다.
//
// 사용 예:
//   if (auto set = tree->SetEntries(entries); !set) { return set; }
//   auto best = tree->Filter(searchText);   // 점수가 가장 높은 항목의 키(검색어가 없으면 0)
//   view->Refresh();
//
// 수명: 항목의 문자열은 빌린다. 다음 SetEntries가 끝날 때까지 살아 있어야 한다. UI 스레드 전용이다.
class GraphActionTree final : public ui::TableRowSource {
public:
    GraphActionTree(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphActionTree() noexcept override;

    // 항목을 바꾸고 정렬한다. 보이는 마디는 비우므로 이어서 Filter를 부른다. 오류: 할당 실패, 검색
    // 글 만들기 오류(항목이 빈다).
    Result<void> SetEntries(Span<const nodegraph::GraphActionEntry> entries) noexcept;
    // 검색어에 맞는 항목으로 트리를 다시 만든다. 돌려주는 값은 점수가 가장 높은 항목의 키다(같으면
    // 앞선 항목, 검색어나 맞는 항목이 없으면 0). 오류: 할당 실패(마디가 빈다).
    Result<uint64> Filter(StringView search) noexcept;

    usize EntryCount() const noexcept {
        return entries_.Size();
    }

    // 정렬 순서로 index번째 항목이다(범위 밖이면 빈 항목).
    const nodegraph::GraphActionEntry& EntryAt(usize index) const noexcept;

    usize ShownEntryCount() const noexcept {
        return shownCount_;
    }

    // 마지막 Filter의 검색어가 있었는지다.
    bool Searching() const noexcept {
        return !terms_.IsEmpty();
    }

    // 마디 수다(뿌리 포함 — 키는 1부터 이 수 미만).
    uint64 KeyCount() const noexcept {
        return nodes_.Size();
    }

    bool IsCategoryKey(uint64 key) const noexcept;
    // 항목 마디의 항목 번호다(분류·모르는 키면 비었다).
    Optional<usize> EntryOfKey(uint64 key) const noexcept;
    // 항목 번호의 키다(보이지 않으면 0).
    uint64 KeyOfEntry(usize entry) const noexcept;
    // entry와 같은 항목의 키다(종류·도메인 번호·호스트 값·분류가 같은 것 — 없거나 보이지 않으면 0).
    uint64 FindEntryKey(const nodegraph::GraphActionEntry& entry) const noexcept;
    // 분류 마디의 경로를 out에 쓴다("A|B"). 오류: 할당 실패, 분류가 아니면 InvalidArgument.
    Result<void> CategoryPath(uint64 key, String& out) const noexcept;
    // 경로의 분류 키다(없으면 0).
    uint64 FindCategoryKey(StringView path) const noexcept;

    StringView KeyLabel(uint64 key) const noexcept;
    // 항목의 설명이다(분류·모르는 키면 비었다).
    StringView KeyToolTip(uint64 key) const noexcept;
    // 이름 안의 검색어 일치 구간을 out에 넣는다(비우고 채운다). 오류: 할당 실패.
    Result<void> KeyHighlights(uint64 key, Array<ui::TextByteRange>& out) const noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 행의 오른쪽 끝에 보일 키 글자를 주는 쪽이다(없으면 글자가 없다). 행을 묶을 때 부른다.
    void SetKeyTextSource(GraphActionKeyText&& source) noexcept {
        keyText_ = Move(source);
    }

    // 이름 앞 색 칸의 색을 주는 쪽이다(없으면 칸이 없다). 행을 묶을 때 부른다.
    void SetSwatchSource(
        Delegate<Optional<LinearColor>(const nodegraph::GraphActionEntry&)>&& source) noexcept {
        swatch_ = Move(source);
    }

    // 항목의 색이다(분류·모르는 키·색이 없는 항목이면 비었다).
    Optional<LinearColor> KeySwatch(uint64 key) const noexcept;

    // 항목의 키 글자다(분류·모르는 키·키가 없는 항목이면 빈 Text).
    Text KeyShortcut(uint64 key) const noexcept;

    // 행의 높이, 칸 사이 간격, 글자 크기다. 행을 만들기 전에 정한다. 이미 있는 행은 다음에 묶을 때
    // 새 크기를 쓴다.
    void SetRowMetrics(float height, float gap, float fontSize) noexcept {
        rowHeight_ = height;
        rowGap_ = gap;
        rowFontSize_ = fontSize;
    }

    float RowFontSize() const noexcept {
        return rowFontSize_;
    }

    float RowHeight() const noexcept {
        return rowHeight_;
    }

    float RowGap() const noexcept {
        return rowGap_;
    }

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    struct Node {
        StringView label;
        uint32 parent = 0;
        // 항목 번호다. 분류면 NoEntry다.
        uint32 entry = 0;
        // 정렬한 자식 목록(children_)의 시작과 수다.
        uint32 firstChild = 0;
        uint32 childCount = 0;
        // 정렬 묶음이다(분류는 안의 항목 중 가장 큰 값).
        int32 grouping = 0;
    };

    static constexpr uint32 NoEntry = NumericLimits<uint32>::Max();

    void ClearNodes() noexcept;
    Result<void> BuildNodes(Span<const uint32> shown) noexcept;
    Result<uint32> FindOrAddCategory(uint32 parent, StringView label, int32 grouping) noexcept;
    // parent 바로 아래의 분류다(없으면 0).
    uint32 FindCategory(uint32 parent, StringView label) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Array<nodegraph::GraphActionEntry> entries_;
    Array<nodegraph::GraphActionSearchText> texts_;
    nodegraph::GraphActionTerms terms_;
    Array<Node> nodes_;
    Array<uint32> children_;
    // 항목 번호의 마디다(보이지 않으면 0).
    Array<uint32> entryNodes_;
    usize shownCount_ = 0;
    float rowHeight_ = 0;
    float rowGap_ = 0;
    float rowFontSize_ = ui::NormalFontSize;
    GraphActionKeyText keyText_;
    Delegate<Optional<LinearColor>(const nodegraph::GraphActionEntry&)> swatch_;
};

} // namespace rocks::editor
