#pragma once

#include "FoliagePaletteEntry.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

namespace ui {

class TextLabel;

} // namespace ui

// 목록 보기의 줄이다(UE SFoliagePaletteItemRow): 상자, 그림과 이름, 놓인 수, 저장 단추. 칸의 자리는
// 머리줄을 따른다. 바탕과 글자색은 목록이 맡는다.
class FoliagePaletteRow final : public FoliagePaletteEntry {
    ROCKS_UI_ELEMENT(FoliagePaletteRow, FoliagePaletteEntry)

public:
    static constexpr float Height = 24.0f;

    using FoliagePaletteEntry::FoliagePaletteEntry;

    // --- 시험용
    ui::TextLabel* NameLabel() const noexcept {
        return name_.Get();
    }
    ui::TextLabel* CountLabel() const noexcept {
        return count_.Get();
    }

    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildParts() noexcept override;
    Result<void> ShowItem(const FoliagePaletteItem& item) noexcept override;
    Result<void> ArrangeName() noexcept;
    // child를 x에, 줄의 가운데 높이에 놓는다.
    Result<void> PlaceMiddle(ui::Element& child, float x, Vec2 size) noexcept;

    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> count_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
