#pragma once

#include "ClothList.h"

#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <MeshTools/Clothing/ClothColorChannel.h>

namespace rocks::editor {

// Clothing 탭의 마스크 목록이다(Docs/Design/MeshEditor 12.5절 3 — UE SClothAssetSelector의
// MaskList): 고른 천 LOD의 마스크를 켜기·Name·Target 열로 보인다. 문맥 메뉴는 Rename, Set Target,
// Delete, Copy From Mask, Copy From Vertex Color다.
class ClothMaskList final : public ClothList {
    ROCKS_UI_ELEMENT(ClothMaskList, ClothList)

public:
    ClothMaskList(Allocator& allocator, Args&& args) noexcept;

    // 고른 천 LOD에 마스크를 더하고, 고르고, 이름 칸을 연다.
    void AddMask() noexcept;
    bool CanAddMask() const noexcept;

    Result<void> Describe(uint32 row, RowContent& out) noexcept override;
    // 빈 이름이면 거짓이다.
    bool ValidateName(StringView text, Text& error) const noexcept override;
    void Rename(uint32 row, StringView name) noexcept override;
    void SetEnabledFlag(uint32 row, bool enabled) noexcept override;

protected:
    uint32 ItemCount() const noexcept override;
    uint32 SelectedItem() const noexcept override;
    void SelectItem(uint32 item) noexcept override;
    void Delete(uint32 item) noexcept override;
    // 고른 천과 천 LOD다.
    uint64 Owner() const noexcept override;
    TextLiteral EmptyText() const noexcept override;
    Result<SharedPtr<ui::HeaderRow>> MakeHeader() noexcept override;
    void FillMenu(ui::MenuBuilder& menu) noexcept override;

private:
    Result<void> FillTargets(ui::MenuBuilder& menu) noexcept;
    Result<void> FillSources(ui::MenuBuilder& menu) noexcept;
    Result<void> FillVertexColors(ui::MenuBuilder& menu) noexcept;
    // 고른 천 LOD에 시뮬레이션 정점 색이 있는지다.
    bool HasColors() const noexcept;
    void SetTarget(ClothWeightTarget target) noexcept;
    void CopyFrom(uint32 mask) noexcept;
    // 메뉴를 닫고 색을 옮긴다.
    void CopyFromVertexColor(ClothColorChannel channel, float scale) noexcept;
};

} // namespace rocks::editor
