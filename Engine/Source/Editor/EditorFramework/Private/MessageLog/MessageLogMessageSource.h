#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class MessageLogListView;

// Message Log 메시지 목록의 행 원본이다(37-EI6f4d.ko.md 32.126절 d3-D5). 키는 보이는 자리 + 1이다
// (listing·거르기가 바뀌면 본체가 Refresh로 전부 다시 묶는다). 행은 MessageLogMessageRow이고, 위치
// 글 누르기는 본체의 원천 열기다.
class MessageLogMessageSource final : public ui::TableRowSource {
public:
    explicit MessageLogMessageSource(MessageLogListView& view) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    MessageLogListView& view_;
};

} // namespace rocks::editor
