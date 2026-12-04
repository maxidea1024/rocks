#pragma once

#include "../GalleryParts.h"
#include "BrowserItem.h"

namespace rocks::ui {

class VerticalStack;
class Frame;
class EditableTextBox;
class CheckBox;
class SearchBox;
class SpinBox;
class TextComboBox;
class ExpandableArea;
class ColorPickerButton;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 선택한 견본 에셋에 맞는 읽기 전용 속성을 보여준다.
class BrowserDetails final : public Element {
    ROCKS_UI_ELEMENT(BrowserDetails, Element)

public:
    BrowserDetails(Allocator& allocator, GalleryContext& context,
                   SharedPtr<TextShaper> shaper) noexcept;
    Result<void> Initialize() noexcept;
    Result<void> Show(const BrowserItem* item, StringView path, usize selectionCount) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<void> AddProperty(StringView name, SharedPtr<TextLabel>& value) noexcept;
    void Filter(StringView query) noexcept;
    Result<void> ResetProperty(usize index) noexcept;
    Result<void> SetArrayCount(usize index, usize count) noexcept;
    Allocator& allocator_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<TextLabel> title_;
    SharedPtr<Frame> icon_;
    SharedPtr<TextLabel> type_;
    SharedPtr<TextLabel> path_;
    SharedPtr<Element> actions_;
    SharedPtr<TextLabel> actionStatus_;
    static constexpr usize PropertyCount = 16;
    SharedPtr<TextLabel> names_[PropertyCount];
    SharedPtr<EditableTextBox> values_[PropertyCount];
    SharedPtr<CheckBox> checks_[PropertyCount];
    SharedPtr<SpinBox> spins_[PropertyCount];
    SharedPtr<TextComboBox> combos_[PropertyCount];
    SharedPtr<Frame> referenceIcons_[PropertyCount];
    SharedPtr<Element> references_[PropertyCount];
    SharedPtr<TextComboBox> referenceCombos_[PropertyCount];
    SharedPtr<ColorPickerButton> colors_[PropertyCount];
    SharedPtr<Element> arrays_[PropertyCount];
    SharedPtr<Element> arrayBodies_[PropertyCount];
    SharedPtr<TextLabel> arrayCounts_[PropertyCount];
    SharedPtr<TextLabel> arrayArrows_[PropertyCount];
    SharedPtr<Element> arrayElements_[PropertyCount][3];
    SharedPtr<EditableTextBox> arrayValues_[PropertyCount][3];
    usize arrayCount_[PropertyCount]{};
    bool arrayExpanded_[PropertyCount]{};
    SharedPtr<Element> rows_[PropertyCount];
    StringView propertyNames_[PropertyCount]{};
    StringView defaultValues_[PropertyCount]{};
    SharedPtr<SearchBox> search_;
    SharedPtr<TextLabel> categories_[4];
    SharedPtr<ExpandableArea> categoryAreas_[4];
    SharedPtr<TextLabel> nestedTitles_[2];
    SharedPtr<ExpandableArea> nestedAreas_[2];
};

} // namespace rocks::ui::gallery
