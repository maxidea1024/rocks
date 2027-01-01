#pragma once

#include "FoliagePaletteEntry.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

namespace editor {

class AssetThumbnail;

} // namespace editor

namespace ui {

class TextLabel;

} // namespace ui

// 썸네일 보기의 타일이다(UE SFoliagePaletteItemTile). 썸네일 위에 상자(왼쪽 위), 저장 단추(오른쪽
// 위), 경고(왼쪽 아래), 놓인 수(오른쪽 아래)를 둔다. 꺼진 타입은 흐리다. 상자는 마우스가 있거나,
// 고른 타일 가운데 하나에 마우스가 있을 때 보인다.
class FoliagePaletteTile final : public FoliagePaletteEntry {
    ROCKS_UI_ELEMENT(FoliagePaletteTile, FoliagePaletteEntry)

public:
    // 썸네일의 둘레다.
    static constexpr float Padding = 3.0f;

    using FoliagePaletteEntry::FoliagePaletteEntry;

    // --- 시험용
    ui::TextLabel* CountLabel() const noexcept {
        return count_.Get();
    }
    ui::Frame* CountBadge() const noexcept {
        return badge_.Get();
    }

    void Release() noexcept override;
    void SetSelected(bool isSelected) noexcept override;
    void SyncHover() noexcept override;

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<void> BuildParts() noexcept override;
    Result<void> ShowItem(const FoliagePaletteItem& item) noexcept override;

    SharedPtr<editor::AssetThumbnail> thumbnail_;
    SharedPtr<ui::Frame> badge_;
    SharedPtr<ui::TextLabel> count_;
    bool isSelected_ = false;
    bool isHovered_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
