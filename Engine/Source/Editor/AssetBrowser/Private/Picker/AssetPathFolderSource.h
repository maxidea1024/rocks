#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class AssetPathPicker;

// 경로 선택기 폴더 트리의 행 원본이다(Docs/Design/RocksStrata 38장 세부 5 — UE SPathPicker): 뿌리는
// 쓸 수 있는 마운트(`/Game`·프로젝트 플러그인) 뿌리이고 자식은 모델의 키 순 폴더다(이름 짓는 중인
// 임시 폴더는 없다 — 선택기 모델은 임시 항목을 만들지 않는다). 키는 폴더 viewKey이고 행은 Asset
// Browser 폴더 행이다.
class AssetPathFolderSource final : public ui::TableRowSource {
public:
    explicit AssetPathFolderSource(AssetPathPicker& picker) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    AssetPathPicker& picker_;
};

} // namespace rocks::editor
