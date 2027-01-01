#pragma once

#include "../Tools/FoliageToolValues.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks {

class FoliageEditorMode;
struct FoliagePanelLink;

namespace ui {

class CheckBox;
class ExpandableArea;
class NumericEntryBox;
class TextComboBox;
class TextShaper;
class VerticalStack;

} // namespace ui

// 패널의 붓 설정과 필터다(Docs/Design/Foliage 11.8절, 11.11절). 지금 도구가 쓰는 것만 보인다.
// 바꾼 값은 바로 모드에 넣고 되돌리기에 남지 않는다. 모드의 값이 바뀌면 패널이 Refresh를 부른다.
//
// 사용 예:
//   auto options = SharedPtr<FoliageToolOptions>::TryMake(allocator, allocator, shaper, link);
//   auto made = options.Value()->Initialize();
//   ...
//   auto shown = options.Value()->Refresh();
class FoliageToolOptions final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(FoliageToolOptions, ui::StackPanel)

public:
    FoliageToolOptions(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                       SharedPtr<FoliagePanelLink> link) noexcept;

    // 한 번만 부른다. 오류: 요소를 만들지 못함, 할당 실패.
    Result<void> Initialize() noexcept;

    // 모드의 도구와 값에 맞춘다. 모드가 끝났으면 아무 일도 없다. 오류: 값을 보이지 못함.
    Result<void> Refresh() noexcept;

    // --- 시험용
    ui::ExpandableArea* BrushArea() const noexcept {
        return brushArea_.Get();
    }
    ui::ExpandableArea* FilterArea() const noexcept {
        return filterArea_.Get();
    }
    ui::NumericEntryBox* BrushSize() const noexcept {
        return brushSize_.Get();
    }
    ui::NumericEntryBox* PaintDensity() const noexcept {
        return paintDensity_.Get();
    }
    ui::NumericEntryBox* EraseDensity() const noexcept {
        return eraseDensity_.Get();
    }
    ui::CheckBox* PlacesOne() const noexcept {
        return placesOne_.Get();
    }
    ui::TextComboBox* Placement() const noexcept {
        return placement_.Get();
    }
    ui::CheckBox* TerrainFilter() const noexcept {
        return terrainFilter_.Get();
    }

private:
    using Element = SharedPtr<ui::Element>;

    Result<void> BuildBrush() noexcept;
    Result<void> BuildPlacing() noexcept;
    Result<void> BuildFilters() noexcept;
    // target의 수 칸을 만들어 줄로 붙인다. 붓의 크기면 cm다.
    Result<void> AddNumber(const TextLiteral& name, const TextLiteral& toolTip,
                           float FoliageToolValues::* target, SharedPtr<ui::NumericEntryBox>& entry,
                           Element& line) noexcept;
    // 세부 정보의 줄과 같은 나눔으로 이름과 값을 놓은 줄을 brush_에 붙인다.
    Result<void> AddLine(const TextLiteral& name, const TextLiteral& toolTip, const Element& value,
                         Element& line) noexcept;
    Result<SharedPtr<ui::CheckBox>> MakeFilter(const TextLiteral& name, const TextLiteral& toolTip,
                                               bool FoliageSurfaceFilter::* target) noexcept;
    Result<void> AddArea(const TextLiteral& title, const Element& body,
                         SharedPtr<ui::ExpandableArea>& area) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<FoliagePanelLink> link_;

    SharedPtr<ui::VerticalStack> brush_;
    SharedPtr<ui::ExpandableArea> brushArea_;
    SharedPtr<ui::ExpandableArea> filterArea_;
    SharedPtr<ui::NumericEntryBox> brushSize_;
    SharedPtr<ui::NumericEntryBox> paintDensity_;
    SharedPtr<ui::NumericEntryBox> eraseDensity_;
    SharedPtr<ui::CheckBox> placesOne_;
    SharedPtr<ui::TextComboBox> placement_;
    SharedPtr<ui::CheckBox> terrainFilter_;
    // 도구에 따라 감추는 줄이다.
    Element brushSizeLine_;
    Element paintDensityLine_;
    Element eraseDensityLine_;
    Element placesOneLine_;
    Element placementLine_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
