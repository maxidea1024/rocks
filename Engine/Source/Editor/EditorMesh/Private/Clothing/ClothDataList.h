#pragma once

#include "ClothList.h"

namespace rocks::editor {

// Clothing 탭의 천 목록이다(Docs/Design/MeshEditor 12.5절 2 — UE SClothAssetSelector의 AssetList).
// 문맥 메뉴는 Rename, Delete, "Delete LOD{n}"(LOD가 둘 이상),
// Rebuild Asset Parameter Masks(LOD가 둘 이상일 때 켜짐)다.
//
// 사용 예:
//   auto list = SharedPtr<ClothDataList>::TryMake(allocator, allocator, ClothList::Args{…});
//   if (list) { (void)list.Value()->Initialize(); }
class ClothDataList final : public ClothList {
    ROCKS_UI_ELEMENT(ClothDataList, ClothList)

public:
    ClothDataList(Allocator& allocator, Args&& args) noexcept;

    Result<void> Describe(uint32 row, RowContent& out) noexcept override;
    // 앞뒤 공백을 뺀 이름이 비었거나 "None"이면 거짓이다.
    bool ValidateName(StringView text, Text& error) const noexcept override;
    void Rename(uint32 row, StringView name) noexcept override;

protected:
    uint32 ItemCount() const noexcept override;
    uint32 SelectedItem() const noexcept override;
    void SelectItem(uint32 item) noexcept override;
    void Delete(uint32 item) noexcept override;
    TextLiteral EmptyText() const noexcept override;
    void FillMenu(ui::MenuBuilder& menu) noexcept override;

private:
    bool CanRebuildMasks() const noexcept;
};

} // namespace rocks::editor
