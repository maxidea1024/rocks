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

// 견본 Content Browser의 Details 패널이다(Docs/Design/UiToolkit 26.12절 — UE SDetailsView 모양).
// 선택한 견본 에셋의 형식에 맞는 속성 줄을 보인다. 값은 편집할 수 있지만 견본 안에서만 바뀌고
// 저장하지 않는다(되돌리기 버튼은 처음 값으로). 검색 상자는 이름으로 줄을 거른다.
//
// 사용 예:
//   auto details = SharedPtr<BrowserDetails>::TryMake(allocator, allocator, context, shaper);
//   (void)details.Value()->Initialize();
//   (void)details.Value()->Show(item, "/Game/Props", 1);
class BrowserDetails final : public Element {
    ROCKS_UI_ELEMENT(BrowserDetails, Element)

public:
    // 배열 속성이 보이는 원소 수의 상한이다(견본).
    static constexpr usize ArrayElementCapacity = 3;

    BrowserDetails(Allocator& allocator, GalleryContext& context,
                   SharedPtr<TextShaper> shaper) noexcept;
    // 속성 줄을 미리 만든다. 할당·글자 설정 실패는 그 오류다.
    Result<void> Initialize() noexcept;
    // item(없으면 빈 패널)의 속성을 보인다. path는 머리에 보일 경로, selectionCount가 1보다 크면
    // 여러 개 선택 표시다. 글자·값 설정 실패는 그 오류다.
    Result<void> Show(const BrowserItem* item, StringView path, usize selectionCount) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    // 이름이 property인 배열 속성의 펼침·추가 버튼이다(배열이 아니거나 없으면 nullptr — 시험용).
    Button* ArrayToggle(StringView property) const noexcept;
    Button* ArrayAddButton(StringView property) const noexcept;

private:
    // 이름이 property인 보이는 배열 속성의 칸 번호다(없으면 PropertyCount).
    usize ArrayIndex(StringView property) const noexcept;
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
    SharedPtr<Frame> arrayArrows_[PropertyCount];
    SharedPtr<Button> arrayToggles_[PropertyCount];
    SharedPtr<Button> arrayAdds_[PropertyCount];
    SharedPtr<Element> arrayElements_[PropertyCount][ArrayElementCapacity];
    SharedPtr<EditableTextBox> arrayValues_[PropertyCount][ArrayElementCapacity];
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
