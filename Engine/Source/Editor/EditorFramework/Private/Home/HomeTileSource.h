#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class HomeTiles;

// 홈 창 최근 프로젝트 타일의 행 원본이다(Docs/Design/RocksStrata 43.4.1절 6). 키는 항목 자리 + 1
// 이다(목록이 바뀌면 본체가 Refresh로 전부 다시 묶는다). 행은 HomeTile이다.
class HomeTileSource final : public ui::TableRowSource {
public:
    explicit HomeTileSource(HomeTiles& tiles) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    HomeTiles& tiles_;
};

} // namespace rocks::editor
