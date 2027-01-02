#pragma once

#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class OutputLog;

// Output Log 줄 행이다(한 줄 레이블 — 접근성은 목록 항목, 글자는 줄 글자).
class OutputLogRow final : public TextLabel {
    ROCKS_UI_ELEMENT(OutputLogRow, TextLabel)

public:
    using TextLabel::TextLabel;

    AccessibleRole GetAccessibleRole() const noexcept override {
        return AccessibleRole::ListItem;
    }

    // 글자 뒤 바탕을 옅게 칠할지다(분류 강조).
    void SetLineHighlighted(bool highlighted) noexcept;
    bool IsLineHighlighted() const noexcept {
        return highlighted_;
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    bool highlighted_ = false;
};

// Output Log 목록의 행 원본이다(Docs/Design/UiToolkit 37.3절): 보이는 줄마다 한 줄 TextLabel(Mono,
// 수준별 색). OutputLog만 만든다.
class OutputLogRowSource final : public TableRowSource {
public:
    explicit OutputLogRowSource(OutputLog& owner) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    // 행 글자·색은 줄 키로 정해진다 — 같은 키면 목록 번호만 바뀐 것이라 다시 묶지 않는다(앞 줄이
    // 빠질 때 남은 행이 셰이핑을 다시 하지 않는다, 50.6절).
    Result<void> UpdateRow(Element& row, TableItem previous, TableItem item) noexcept override;

private:
    // 검색 글자가 든 자리마다 바탕을 칠한다(UE BeginSearch).
    Result<void> MarkSearch(TextLabel& label, StringView text) const noexcept;

    OutputLog& owner_;
};

} // namespace rocks::ui
