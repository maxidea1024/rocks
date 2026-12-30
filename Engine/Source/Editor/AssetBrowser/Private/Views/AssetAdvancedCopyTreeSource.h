#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class AssetAdvancedCopyReport;

// Advanced Copy 보고 트리의 행 원본이다(Docs/Design/RocksStrata 36장 36.3절 23): 보고가 쥔 계획의
// 맨 위 행·자식 행을 그대로 읽는다. 키는 계획 행 번호 + 1이다(0은 쓰지 않는다 — 계획을 다시 만들면
// 트리를 Refresh한다). 보고가 원본보다 오래 산다.
class AssetAdvancedCopyTreeSource final : public ui::TableRowSource {
public:
    explicit AssetAdvancedCopyTreeSource(AssetAdvancedCopyReport& report) noexcept;

    // 계획 행 번호와 트리 키를 서로 바꾼다.
    static uint64 KeyOfRow(uint32 row) noexcept {
        return static_cast<uint64>(row) + 1;
    }

    static uint32 RowOfKey(uint64 key) noexcept {
        return static_cast<uint32>(key - 1);
    }

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    AssetAdvancedCopyReport& report_;
};

} // namespace rocks::editor
