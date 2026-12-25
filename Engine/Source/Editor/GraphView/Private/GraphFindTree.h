#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <GraphView/GraphFind.h>
#include <GraphView/GraphFindTerms.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 찾은 결과의 나무다(Docs/Design/NodeGraph 11.4.14절 GD-V115): 노드·주석이 뿌리이고 맞은 핀이 그
// 아래다. 키는 결과 번호와 핀 번호라 지운 것을 빼도 남은 줄의 키가 그대로다(GD-V117).
//
// 사용 예:
//   tree->SetItems(Move(found));
//   view->Refresh();
//   (void)view->ExpandAll();
class GraphFindTree final : public ui::TableRowSource {
public:
    // 줄 하나가 가리키는 것이다. 다음 SetItems나 Items() 변경까지 유효하다.
    struct Entry {
        // 모르는 키면 null이다.
        const GraphFindItem* item = nullptr;
        // 노드·주석 줄이면 null이다.
        const GraphFindPin* pin = nullptr;
    };

    GraphFindTree(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphFindTree() noexcept override;

    // 결과를 바꾼다. 강조는 Terms()의 지금 검색어로 한다.
    void SetItems(Array<GraphFindItem>&& items) noexcept {
        items_ = Move(items);
    }

    // PruneGraphFindItems가 고친다.
    Array<GraphFindItem>& Items() noexcept {
        return items_;
    }

    const Array<GraphFindItem>& Items() const noexcept {
        return items_;
    }

    GraphFindTerms& Terms() noexcept {
        return terms_;
    }

    const GraphFindTerms& Terms() const noexcept {
        return terms_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    Entry EntryOfKey(uint64 key) const noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    SharedPtr<ui::TextShaper> shaper_;
    Array<GraphFindItem> items_;
    GraphFindTerms terms_;
};

} // namespace rocks::editor
