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
};

// Output Log 목록의 행 원본이다(Docs/Design/UiToolkit 37.3절): 보이는 줄마다 한 줄 TextLabel(Mono,
// 수준별 색). OutputLog만 만든다.
class OutputLogRowSource final : public TableRowSource {
public:
    explicit OutputLogRowSource(OutputLog& owner) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;

private:
    OutputLog& owner_;
};

} // namespace rocks::ui
