#include "PropertyGridPropertyRow.h"

#include <ToolElements/PropertyGrid/PropertyGridRowIndent.h>
#include "PropertyGridRowWarning.h"
#include "PropertyGridText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::ui {

namespace {

// 분할 막대 칸 번호다(이름 | 값 | 오른쪽).
constexpr usize NameSlot = 0;
constexpr usize ValueSlot = 1;
// 배열 머리 버튼 아이콘·원소 메뉴 화살표 크기다(UE Icons.PlusCircle·Delete 16).
constexpr Vec2 RowIconSize{16, 16};
// 배열 머리 단추의 간격이다. UE는 단추(20×18)를 22 폭 상자 가운데에 두고 상자마다 앞에 4를
// 둔다(DetailPropertyRow.cpp).
constexpr float ArrayFirstButtonGap = 5.0f;
constexpr float ArrayButtonGap = 6.0f;
// 원소 메뉴 단추의 안쪽 여백이다(UE SimpleComboButton ContentPadding 2).
constexpr Vec4 ElementMenuPadding{2, 2, 2, 2};
// 비활성 이름·값의 흐림이다(UE 비활성 전경 — 편집 조건 끔·enabled 거짓).
constexpr float DisabledOpacity = 0.45f;

bool HasGridText(const PropertyGridText& text) noexcept {
    return text.text.IsValid() && !text.text.IsEmpty();
}

// 열 부분의 높이가 content이고 경고 줄의 높이가 warning인 행의 높이다(구분선 포함).
float RowHeight(float content, float warning) noexcept {
    return math::Max(PropertyGridRowMinHeight, content) + PropertyGridRowSeparator + warning;
}

// stack 안에서 target이 시작하는 x다. 앞의 칸은 모두 Auto라 원하는 폭 그대로 놓인다. 칸 사이
// 간격(spacing)이 0인 쌓기만 받는다.
float SlotStart(const StackPanel& stack, const Element& target) noexcept {
    float start = 0;
    for (usize i = 0; i < stack.ChildCount(); ++i) {
        const Element& child = *stack.ChildAt(i);
        const StackSlot* slot = stack.FindSlotLayout(child);
        if (!slot || child.GetVisibility() == Visibility::Collapsed) {
            continue;
        }

        start += slot->before;
        if (&child == &target) {
            return start;
        }

        start += math::Clamp(child.SlotDesiredSize().x, slot->minSize, slot->maxSize) + slot->after;
    }

    return start;
}

SplitterStyle GridSplitterStyle() noexcept {
    // 손잡이 두께 1·판정 5, 보통·올림 모두 Recessed(색이 바뀌지 않는다 — UE DetailsView.Splitter).
    return {.handle = StyleBrush::Color(ThemeSlot::Recessed),
            .handleHighlight = StyleBrush::Color(ThemeSlot::Recessed),
            .handleSize = PropertyGridSplitterThickness,
            .hitSize = PropertyGridSplitterHitSize};
}

// 행 툴팁 글이다: 도움말, 빈 줄, 원본 안내(Docs/Design/RocksStrata 31장 세부 14 c1). 안내가 없으면
// 도움말만, 도움말이 없으면 안내만이다.
Text RowToolTipText(const PropertyGridItem& data) noexcept {
    if (data.toolTipNote == nullptr || data.toolTipNote->IsEmpty()) {
        return data.toolTip.text.Clone();
    }

    if (data.toolTip.text.IsEmpty()) {
        return data.toolTipNote->Clone();
    }

    return Text::Format(PropertyGridToolTipWithNote,
                        {{"ToolTip", data.toolTip.text}, {"Note", *data.toolTipNote}});
}

// 컨테이너 종류마다의 원소 수 서식이다(UE SPropertyEditorArray).
TextLiteral ContainerCountFormat(PropertyGridContainerKind kind) noexcept {
    switch (kind) {
    case PropertyGridContainerKind::Set:
        return PropertyGridSetCount;
    case PropertyGridContainerKind::Map:
        return PropertyGridMapCount;
    case PropertyGridContainerKind::Array:
        break;
    }

    return PropertyGridArrayCount;
}

// 배열 원소 메뉴 글자다(UE PropertyEditorModule 원소 메뉴).
constexpr TextLiteral GridElementInsert = PropertyGridInsertElementLabel;
constexpr TextLiteral GridElementDelete = ui::CommonText::Delete;
constexpr TextLiteral GridElementDuplicate = ui::CommonText::Duplicate;
// 원소 이름의 대괄호는 번역하지 않는다.
constexpr TextLiteral GridIndexOpen = Invariant("[");
constexpr TextLiteral GridIndexClose = Invariant("]");

// Group 행(값 칸 없음)의 값 칸 폭이다 — 내용 폭 그대로.
constexpr PropertyGridValueWidth GroupValueWidth{};

// 항목의 값 칸 폭이다(35.16절 — 비우면 종류 기본, UE 사용자 정의 행 기본 125·125).
PropertyGridValueWidth ResolveValueWidth(const PropertyGridItem& item) noexcept {
    if (item.valueWidth) {
        return *item.valueWidth;
    }

    switch (item.kind) {
    case PropertyGridItemKind::ArrayHeader:
        return PropertyGridContainerValueWidth;
    case PropertyGridItemKind::Group:
        return GroupValueWidth;
    default:
        break;
    }

    return PropertyGridDefaultValueWidth;
}

// 배열 구조를 바꾼 뒤 격자를 다시 읽는다(행은 다음 배치에서 다시 묶인다 — 누른 단추가 든 행은 이
// 콜백이 끝날 때까지 그대로다).
void RefreshStructure(PropertyGrid& grid) noexcept {
    if (auto refreshed = grid.Refresh(); !refreshed) {
        Log::Warning(LogToolElements, "The property grid could not refresh: {Error}",
                     ErrorCodeName(refreshed.Error()));
    }
}

} // namespace

PropertyGridPropertyRow::PropertyGridPropertyRow(Allocator& allocator) noexcept
    : PropertyGridRow(allocator) {
}

Splitter* PropertyGridPropertyRow::Columns() const noexcept {
    return columns_.Get();
}

ResetToDefaultButton* PropertyGridPropertyRow::ResetButton() const noexcept {
    return reset_.Get();
}

CheckBox* PropertyGridPropertyRow::EditCondition() const noexcept {
    return editCondition_.Get();
}

TextLabel* PropertyGridPropertyRow::NameLabel() const noexcept {
    return name_.Get();
}

Element* PropertyGridPropertyRow::ValueElement() const noexcept {
    return value_.Get();
}

const SharedPtr<Element>& PropertyGridPropertyRow::ValueReference() const noexcept {
    return value_;
}

Button* PropertyGridPropertyRow::ArrayAddButton() const noexcept {
    return arrayAdd_.Get();
}

Button* PropertyGridPropertyRow::ArrayClearButton() const noexcept {
    return arrayClear_.Get();
}

MenuAnchor* PropertyGridPropertyRow::ElementMenu() const noexcept {
    return elementMenu_.Get();
}

Result<SharedPtr<Button>> PropertyGridPropertyRow::MakeIconButton(PropertyGrid& grid,
                                                                  VectorImageKey icon,
                                                                  const Text& toolTip) noexcept {
    Allocator& allocator = grid.GridAllocator();
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!button || !image) {
        return Result<SharedPtr<Button>>::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(RowIconSize);
    image.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built =
        image.Value()->SetStyleBrush(StyleBrush::Svg(icon, RowIconSize, ThemeSlot::Foreground));
    if (built) {
        built = button.Value()->Construct({.content = image.Value(),
                                           .horizontalAlignment = StackAlignment::Center,
                                           .verticalAlignment = StackAlignment::Center});
    }

    if (built) {
        built = button.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (built) {
        built = SetTextToolTip(*button.Value(), allocator, grid.SharedShaper(), toolTip);
    }

    return built ? Result<SharedPtr<Button>>::Success(button.Value())
                 : Result<SharedPtr<Button>>::Failure(built.Error());
}

Result<SharedPtr<Element>>
PropertyGridPropertyRow::MakeName(PropertyGrid& grid, const PropertyGridItem& item) noexcept {
    Allocator& allocator = grid.GridAllocator();
    auto custom = grid.Source().MakeNameElement(item, allocator);
    if (!custom || custom.Value()) {
        return custom;
    }

    // Map 원소 이름은 원본이 준 이름(키 글자 — UE Map 원소 행은 키가 이름 칸)이다.
    if (item.kind == PropertyGridItemKind::ArrayElement &&
        item.containerKind != PropertyGridContainerKind::Map) {
        // 원소 이름은 "Index" + 3 + "[" n "]"이다 — "Index"와 괄호는 subdued, 번호는 보통 색(UE
        // SPropertyNameWidget 배열 원소).
        StringBuilder<> index(allocator);
        if (auto written = index.TryAppendFormat("{}", item.arrayIndex); !written) {
            return Result<SharedPtr<Element>>::Failure(written.Error());
        }

        const ColorRef subdued = ColorRef{ColorSource::SubduedForeground};
        auto stack = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        const SharedPtr<TextShaper>& shaper = grid.SharedShaper();
        auto word =
            MakeGridLabel(allocator, shaper, PropertyGridIndexLabel, Typeface::Regular, subdued);
        auto open = MakeGridLabel(allocator, shaper, GridIndexOpen, Typeface::Regular, subdued);
        auto number = MakeGridLabel(allocator, shaper, Text::FromValue(index.View()),
                                    Typeface::Regular, ColorRef::FromTheme(ThemeSlot::Foreground));
        auto close = MakeGridLabel(allocator, shaper, GridIndexClose, Typeface::Regular, subdued);
        if (!stack || !word || !open || !number || !close) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        name_ = word.Value();
        auto built = stack.Value()->TryAddSlot(word.Value(), {.alignment = StackAlignment::Center});
        if (built) {
            built = stack.Value()->TryAddSlot(open.Value(), {.before = grid.Spacing().indexGap,
                                                             .alignment = StackAlignment::Center});
        }

        if (built) {
            built =
                stack.Value()->TryAddSlot(number.Value(), {.alignment = StackAlignment::Center});
        }

        if (built) {
            built = stack.Value()->TryAddSlot(close.Value(), {.alignment = StackAlignment::Center});
        }

        return built ? Result<SharedPtr<Element>>::Success(stack.Value())
                     : Result<SharedPtr<Element>>::Failure(built.Error());
    }

    // 속성 이름은 원본의 Text다(메타데이터 표시 이름 — 언어를 바꾸면 다시 푼다, Docs/Design/
    // Localization 6.2절 "LZ5a3 구현 규칙").
    auto label =
        MakeGridLabel(allocator, grid.SharedShaper(), item.displayName.text, Typeface::Regular,
                      item.subduedName ? ColorRef{ColorSource::SubduedForeground}
                                       : ColorRef::FromTheme(ThemeSlot::Foreground));
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    // 넘치면 끝을 "…"로 줄인다(35.3절 — 이름 칸 폭은 분할선이 정한다).
    label.Value()->SetEllipsisMarker(grid.EllipsisMarker());
    // 이름이 툴팁을 연다(MakeGridLabel의 레이블은 포인터를 받지 않는다). 누름은 행으로 올라간다.
    label.Value()->SetVisibility(Visibility::Visible);
    name_ = label.Value();
    if (!HasGridText(item.nameNote)) {
        return Result<SharedPtr<Element>>::Success(label.Value());
    }

    auto lines = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto note = MakeGridLabel(allocator, grid.SharedShaper(), item.nameNote.text, Typeface::Regular,
                              ColorRef{ColorSource::SubduedForeground});
    if (!lines || !note) {
        return Result<SharedPtr<Element>>::Failure(!lines ? lines.Error() : note.Error());
    }

    note.Value()->SetEllipsisMarker(grid.EllipsisMarker());
    auto built = lines.Value()->TryAddSlot(label.Value(), {});
    if (built) {
        built = lines.Value()->TryAddSlot(note.Value(), {});
    }

    return built ? Result<SharedPtr<Element>>::Success(lines.Value())
                 : Result<SharedPtr<Element>>::Failure(built.Error());
}

Result<SharedPtr<Element>>
PropertyGridPropertyRow::MakeArrayHeaderValue(PropertyGrid& grid,
                                              const PropertyGridItem& item) noexcept {
    Allocator& allocator = grid.GridAllocator();
    // "{n} Array element(s)" — 수의 plural 서식이다(UE SPropertyEditorArray). 값이 갈리면 Multiple
    // Values다.
    const Text text =
        item.undetermined
            ? Text(PropertyGridMultipleValues)
            : ContainerCountFormat(item.containerKind).Format({{"Count", item.arrayCount}});
    auto stack = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto count = MakeGridLabel(allocator, grid.SharedShaper(), text, Typeface::Regular,
                               ColorRef::FromTheme(ThemeSlot::Foreground));
    if (!stack || !count) {
        return Result<SharedPtr<Element>>::Failure(!stack ? stack.Error() : count.Error());
    }

    count.Value()->SetEllipsisMarker(grid.EllipsisMarker());
    auto built = stack.Value()->TryAddSlot(
        count.Value(), {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
    // 고정 길이 컨테이너는 원소 수 글자만이다(35.14 — UE C 배열).
    if (built && !item.fixedCount) {
        built = AddArrayButtons(grid, item, *stack.Value());
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    // 폭은 행의 값 칸 제한 하나가 정한다(배열 머리 기본 170 — 35.17절 5).
    return Result<SharedPtr<Element>>::Success(stack.Value());
}

Result<void> PropertyGridPropertyRow::AddArrayButtons(PropertyGrid& grid,
                                                      const PropertyGridItem& item,
                                                      HorizontalStack& stack) noexcept {
    auto add = MakeIconButton(grid, icons::PlusCircle, PropertyGridAddElementToolTip);
    auto clear = MakeIconButton(grid, icons::Delete, PropertyGridClearElementsToolTip);
    if (!add || !clear) {
        return Result<void>::Failure(!add ? add.Error() : clear.Error());
    }

    arrayAdd_ = add.Value();
    arrayClear_ = clear.Value();
    const uint64 key = item.key;
    PropertyGrid* owner = &grid;
    arrayAdd_->SetOnClicked(Delegate<void()>::CreateLambda([owner, key]() noexcept {
        owner->Source().OnArrayAdd(key);
        owner->ArrayElementAdded(key);
    }));
    arrayClear_->SetOnClicked(Delegate<void()>::CreateLambda([owner, key]() noexcept {
        owner->Source().OnArrayClear(key);
        RefreshStructure(*owner);
    }));
    auto built = stack.TryAddSlot(
        arrayAdd_, {.before = ArrayFirstButtonGap, .alignment = StackAlignment::Center});
    if (built) {
        built = stack.TryAddSlot(arrayClear_,
                                 {.before = ArrayButtonGap, .alignment = StackAlignment::Center});
    }

    return built;
}

Result<SharedPtr<Element>>
PropertyGridPropertyRow::MakeElementMenu(PropertyGrid& grid,
                                         PropertyGridContainerKind container) noexcept {
    Allocator& allocator = grid.GridAllocator();
    auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
    auto image = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!anchor || !image) {
        return Result<SharedPtr<Element>>::Failure(!anchor ? anchor.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(RowIconSize);
    image.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(
        StyleBrush::Svg(icons::WideChevronDown, RowIconSize, ThemeSlot::Foreground));
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    elementMenu_ = anchor.Value();
    MenuAnchor* owner = elementMenu_.Get();
    PropertyGrid* gridPointer = &grid;
    const uint64 key = key_;
    built = elementMenu_->Construct(
        {.content = image.Value(),
         .makeMenu = MenuAnchor::MenuFactory::CreateLambda(
             [owner, gridPointer, key, container]() noexcept -> Result<SharedPtr<Element>> {
                 auto context = MenuContext::ForElement(gridPointer->GridAllocator(), *owner,
                                                        gridPointer->SharedShaper(), *owner);
                 if (!context) {
                     return Result<SharedPtr<Element>>::Failure(context.Error());
                 }

                 PropertyGridSource* source = &gridPointer->Source();
                 MenuBuilder menu(context.Value(), owner);
                 menu.BeginSection();
                 // Insert·Duplicate는 배열만이다(Set·Map은 키가 원소 자리를 정한다 — UE도 배열만).
                 const bool array = container == PropertyGridContainerKind::Array;
                 if (array) {
                     menu.AddEntry(
                         GridElementInsert,
                         {.execute = Delegate<void()>::CreateLambda([gridPointer, key]() noexcept {
                              gridPointer->Source().OnArrayInsert(key);
                              RefreshStructure(*gridPointer);
                          }),
                          .canExecute = Delegate<bool()>::CreateLambda(
                              [source, key]() noexcept { return source->CanArrayInsert(key); })});
                 }

                 menu.AddEntry(GridElementDelete, {.execute = Delegate<void()>::CreateLambda(
                                                       [gridPointer, key]() noexcept {
                                                           gridPointer->Source().OnArrayDelete(key);
                                                           RefreshStructure(*gridPointer);
                                                       })});
                 if (array) {
                     menu.AddEntry(
                         GridElementDuplicate,
                         {.execute = Delegate<void()>::CreateLambda([gridPointer, key]() noexcept {
                              gridPointer->Source().OnArrayDuplicate(key);
                              RefreshStructure(*gridPointer);
                          }),
                          .canExecute = Delegate<bool()>::CreateLambda([source, key]() noexcept {
                              return source->CanArrayDuplicate(key);
                          })});
                 }

                 auto panel = menu.MakePanel();
                 return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                              : Result<SharedPtr<Element>>::Failure(panel.Error());
             })});
    if (built) {
        built = elementMenu_->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (built) {
        built = elementMenu_->SetContentPadding(ElementMenuPadding);
    }

    return built ? Result<SharedPtr<Element>>::Success(elementMenu_)
                 : Result<SharedPtr<Element>>::Failure(built.Error());
}

Result<SharedPtr<Element>>
PropertyGridPropertyRow::MakeValue(PropertyGrid& grid, const PropertyGridItem& item) noexcept {
    Allocator& allocator = grid.GridAllocator();
    SharedPtr<Element> content;
    if (item.kind == PropertyGridItemKind::ArrayHeader) {
        auto made = MakeArrayHeaderValue(grid, item);
        if (!made) {
            return made;
        }

        content = made.Value();
    } else if (item.kind == PropertyGridItemKind::Group) {
        // 묶음 행은 값 칸이 없다(이름만).
        auto empty = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!empty) {
            return Result<SharedPtr<Element>>::Failure(empty.Error());
        }

        if (auto cleared = empty.Value()->SetBrush(TransparentBrush()); !cleared) {
            return Result<SharedPtr<Element>>::Failure(cleared.Error());
        }

        content = empty.Value();
    } else {
        auto made = grid.Source().MakeValueElement(item, allocator);
        if (!made) {
            return made;
        }

        if (!made.Value()) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
        }

        content = made.Value();
    }

    value_ = content;
    auto stack = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto limit = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    auto padded = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!stack || !limit || !padded) {
        return Result<SharedPtr<Element>>::Failure(
            !stack ? stack.Error() : (!limit ? limit.Error() : padded.Error()));
    }

    // 값 부품은 제한 폭을 채우고 원소 메뉴는 그 뒤에 붙는다(UE 값 위젯 칸 + 필수 단추 Auto 칸 —
    // DetailPropertyRow.cpp 1125–1178행).
    auto built = stack.Value()->TryAddSlot(
        content, {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
    if (built && item.kind == PropertyGridItemKind::ArrayElement && !item.fixedCount) {
        auto menu = MakeElementMenu(grid, item.containerKind);
        built =
            menu ? stack.Value()->TryAddSlot(menu.Value(), {.before = grid.Spacing().elementMenuGap,
                                                            .alignment = StackAlignment::Center})
                 : Result<void>::Failure(menu.Error());
    }

    // 원하는 폭은 max(min, 내용 폭)이고 max가 min보다 클 때만 max로 자른다(UE SConstrainedBox —
    // 35.16절). 값 칸은 그 폭으로 왼쪽에 붙고 열이 좁으면 열 폭으로 준다(UE HAlign_Left). 채우는
    // 칸은 최대가 없고 열 폭을 다 쓴다(35.19절).
    const PropertyGridValueWidth width = ResolveValueWidth(item);
    if (built) {
        // 최소·최대는 유한하고 0 이상이어야 한다(NaN 최대가 비교 거짓으로 "제한 없음"이 되지 않게 —
        // 35.17절 6).
        const bool valid = math::IsFinite(width.min) && math::IsFinite(width.max) &&
                           width.min >= 0 && width.max >= 0;
        const float widest =
            !width.fills && width.max > width.min ? width.max : NumericLimits<float>::Max();
        built = valid ? limit.Value()->SetSizeRange({width.min, 0},
                                                    {widest, NumericLimits<float>::Max()})
                      : Result<void>::Failure(ErrorCode::InvalidArgument);
        if (!built) {
            Log::Error(LogToolElements,
                       "The property grid row {Key} has an invalid value width ({Min}, {Max})",
                       item.key, width.min, width.max);
        }
    }

    if (built) {
        built = limit.Value()->TryAddChild(stack.Value());
    }

    if (built) {
        built = padded.Value()->Construct(
            {.content = limit.Value(),
             .brush = TransparentBrush(),
             .padding = grid.Spacing().valuePadding,
             .horizontalAlignment = width.fills ? StackAlignment::Fill : StackAlignment::Start});
    }

    // 값 칸은 자기 칸 밖에 그리지 않는다(UE 값 칸 Clipping OnDemand — 584행).
    padded.Value()->SetClipToBounds(true);

    return built ? Result<SharedPtr<Element>>::Success(padded.Value())
                 : Result<SharedPtr<Element>>::Failure(built.Error());
}

Result<SharedPtr<Splitter>>
PropertyGridPropertyRow::MakeColumns(PropertyGrid& grid, const SharedPtr<Element>& name,
                                     const SharedPtr<Element>& value,
                                     const SharedPtr<Element>& right) noexcept {
    Allocator& allocator = grid.GridAllocator();
    auto split = SharedPtr<Splitter>::TryMake(allocator, allocator);
    if (!split) {
        return split;
    }

    PropertyGridColumns* columns = &grid.Columns();
    Splitter& splitter = *split.Value();
    auto built = splitter.SetStyle(GridSplitterStyle());
    if (built) {
        built = splitter.SetMinimumSlotSize(0);
    }

    // 끌기를 놓으면 격자가 값 열 비율 저장을 알린다(비율이 바뀌었을 때만).
    PropertyGrid* gridPointer = &grid;
    splitter.SetOnFinishedResizing(Delegate<void()>::CreateLambda(
        [gridPointer]() noexcept { gridPointer->ColumnsResizeFinished(); }));
    // 이름 칸은 값 칸의 나머지라 따로 저장하지 않는다(끌기는 값 칸 알림이 비율을 정한다).
    if (built) {
        built = splitter.AddSlot(
            name, {.onResized = Delegate<void(float)>::CreateLambda([](float) noexcept {})});
    }

    if (built) {
        built = splitter.AddSlot(
            value, {.onResized = Delegate<void(float)>::CreateLambda(
                        [columns](float ratio) noexcept { columns->SetValueRatio(ratio); })});
    }

    if (built) {
        built = splitter.AddSlot(
            right, {.sizeRule = SplitterSizeRule::SizeToContent,
                    .minSize = columns->MinRightWidth(),
                    .onResized = Delegate<void(float)>::CreateLambda(
                        [columns](float width) noexcept { columns->SetRightWidth(width); })});
    }

    if (built) {
        built = splitter.SetSlotValueSource(NameSlot,
                                            Delegate<float()>::CreateLambda([columns]() noexcept {
                                                return 1.0f - columns->ValueRatio();
                                            }));
    }

    if (built) {
        built = splitter.SetSlotValueSource(ValueSlot,
                                            Delegate<float()>::CreateLambda([columns]() noexcept {
                                                return columns->ValueRatio();
                                            }));
    }

    if (!built) {
        return Result<SharedPtr<Splitter>>::Failure(built.Error());
    }

    splitter.SetHoveredHandleSource(Delegate<Optional<usize>()>::CreateLambda(
        [columns]() noexcept { return columns->HoveredHandle(); }));
    splitter.SetOnHoveredHandleChanged(Delegate<void(Optional<usize>)>::CreateLambda(
        [columns](Optional<usize> handle) noexcept { columns->SetHoveredHandle(handle); }));
    return split;
}

Result<void> PropertyGridPropertyRow::AddLead(PropertyGrid& grid, const PropertyGridItem& data,
                                              const TableItem& item,
                                              HorizontalStack& target) noexcept {
    Allocator& allocator = grid.GridAllocator();
    auto indent = SharedPtr<PropertyGridRowIndent>::TryMake(allocator, allocator);
    auto arrow = SharedPtr<ExpanderArrow>::TryMake(allocator, allocator);
    if (!indent || !arrow) {
        return Result<void>::Failure(!indent ? indent.Error() : arrow.Error());
    }

    indent_ = indent.Value();
    arrow_ = arrow.Value();
    indent_->SetDepth(item.depth);
    // 들여쓰기는 띠가 맡는다 — 화살표 자체 들여쓰기는 0이다.
    auto built = arrow_->SetIndentAmount(0);
    if (built) {
        arrow_->Bind(item);
        built = target.TryAddSlot(indent_, {});
    }

    if (built) {
        built = target.TryAddSlot(arrow_, {.minSize = PropertyGridExpanderWidth,
                                           .before = grid.Spacing().expanderPadding,
                                           .alignment = StackAlignment::Center});
    }

    if (!built || !data.editConditionToggle) {
        return built;
    }

    auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    editCondition_ = check.Value();
    PropertyGridSource* source = &grid.Source();
    const uint64 key = data.key;
    editCondition_->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([this, source, key](CheckState state) noexcept {
            // 섞임에서 누르면 모두 켠다. CheckBox는 섞임을 끄므로 그 값을 쓰지 않는다(35.12절).
            source->OnEditConditionChanged(key,
                                           editConditionMixed_ || state == CheckState::Checked);
        }));
    if (data.editConditionToolTip != nullptr && !data.editConditionToolTip->IsEmpty()) {
        built = SetTextToolTip(*editCondition_, allocator, grid.SharedShaper(),
                               *data.editConditionToolTip);
        if (!built) {
            return built;
        }
    }

    return target.TryAddSlot(editCondition_, {.before = grid.Spacing().expanderPadding,
                                              .alignment = StackAlignment::Center});
}

float PropertyGridPropertyRow::NameLead(const PropertyGrid& grid) const noexcept {
    // 편집 조건이 없어도 그 칸의 여백은 남는다(UE SEditConditionWidget은 체크 상자만 접고 자기 칸은
    // 지킨다). 그래서 최상위 속성 이름이 범주 이름과 같은 x에서 시작한다.
    const PropertyGridSpacing& spacing = grid.Spacing();
    return editCondition_ ? spacing.namePadding : spacing.expanderPadding + spacing.namePadding;
}

Result<void> PropertyGridPropertyRow::AddWarning(PropertyGrid& grid, const PropertyGridItem& data,
                                                 uint32 depth) noexcept {
    if (!HasGridText(data.nameWarning)) {
        return Result<void>::Success();
    }

    Allocator& allocator = grid.GridAllocator();
    auto warning = SharedPtr<PropertyGridRowWarning>::TryMake(allocator, allocator);
    if (!warning) {
        return Result<void>::Failure(warning.Error());
    }

    auto built = warning.Value()->Initialize(grid, data, depth);
    if (built) {
        built = TryAddChild(warning.Value());
    }

    if (built) {
        warning_ = warning.Value();
    }

    return built;
}

Result<void> PropertyGridPropertyRow::Bind(PropertyGrid& grid, const PropertyGrid::Node& node,
                                           const TableItem& item) noexcept {
    // 가상화로 다시 쓰이는 행이다 — 앞 항목의 부품을 먼저 놓는다.
    Unbind();
    BindCommon(grid, node, item);
    expanded_ = item.expanded;
    hasChildren_ = item.hasChildren;
    Allocator& allocator = grid.GridAllocator();
    const PropertyGridItem& data = node.item;
    accessibleName_ = data.displayName.text.Clone();

    if (!stack_) {
        auto stack = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        if (!stack) {
            return Result<void>::Failure(stack.Error());
        }

        stack_ = stack.Value();
        if (auto added = TryAddChild(stack_); !added) {
            return added;
        }
    }

    auto whole = grid.Source().MakeWholeRowElement(data, allocator);
    if (!whole) {
        return Result<void>::Failure(whole.Error());
    }

    if (whole.Value()) {
        // 한 행 전체: [들여쓰기·화살표·편집 조건][요소] — 열이 없다(UE WholeRowContent).
        value_ = whole.Value();
        auto built = AddLead(grid, data, item, *stack_);
        if (built) {
            built = stack_->TryAddSlot(value_, {.rule = StackSizeRule::Fill,
                                                .before = NameLead(grid),
                                                .alignment = StackAlignment::Center});
        }

        if (built) {
            built = AddWarning(grid, data, item.depth);
        }

        if (built) {
            built = ApplyState(data);
        }

        InvalidateLayout();
        return built;
    }

    // 값 칸을 먼저 만든다(이름 뒤 확장이 값 부품의 일부를 쓸 수 있다 — 변환 배율 잠금).
    auto value = MakeValue(grid, data);
    auto name = value ? MakeName(grid, data) : Result<SharedPtr<Element>>::Failure(value.Error());
    auto extension = name ? grid.Source().MakeNameExtension(data, allocator)
                          : Result<SharedPtr<Element>>::Failure(name.Error());
    auto cell = extension ? SharedPtr<HorizontalStack>::TryMake(allocator, allocator)
                          : Result<SharedPtr<HorizontalStack>>::Failure(extension.Error());
    auto reset =
        cell ? SharedPtr<ResetToDefaultButton>::TryMake(allocator, allocator, grid.SharedShaper())
             : Result<SharedPtr<ResetToDefaultButton>>::Failure(cell.Error());
    auto right = reset ? SharedPtr<Frame>::TryMake(allocator, allocator)
                       : Result<SharedPtr<Frame>>::Failure(reset.Error());
    if (!right) {
        return Result<void>::Failure(right.Error());
    }

    // 이름 칸: [들여쓰기 띠][화살표][편집 조건][이름][이름 뒤 확장] — 모두 분할 막대 첫 칸 안이라
    // 깊이·체크 상자와 상관없이 모든 행의 열 경계가 같은 x다(UE SDetailSingleItemRow
    // NameColumnBox 473–565행). 이름은 행 높이 가운데다(여러 줄 값 행에서도).
    HorizontalStack& nameCell = *cell.Value();
    // 이름 칸도 자기 칸 밖에 그리지 않는다(UE NameColumnBox Clipping OnDemand — 474행).
    nameCell.SetClipToBounds(true);
    auto built = AddLead(grid, data, item, nameCell);
    if (built) {
        // 확장이 있으면 이름은 왼쪽 정렬이다 — 남는 폭으로 늘지 않아(늘림 계수 0) 확장이 이름 바로
        // 뒤에 오고, 좁으면 줄어 말줄임한다(UE NameWidget HAlign_Left, 35.11 27항).
        const bool extended = static_cast<bool>(extension.Value());
        built = nameCell.TryAddSlot(
            name.Value(), {.rule = extended ? StackSizeRule::FillContent : StackSizeRule::Fill,
                           .weight = extended ? 0.0f : 1.0f,
                           .before = NameLead(grid),
                           .alignment = StackAlignment::Center});
    }

    if (built && extension.Value()) {
        built =
            nameCell.TryAddSlot(extension.Value(), {.before = grid.Spacing().nameExtensionPadding,
                                                    .alignment = StackAlignment::Center});
    }

    reset_ = reset.Value();
    if (built) {
        built = reset_->Initialize();
    }

    if (built) {
        reset_->SetKeepSlot(true);
        PropertyGridSource* source = &grid.Source();
        const uint64 key = data.key;
        reset_->SetOnReset(Delegate<void()>::CreateLambda(
            [source, key]() noexcept { source->OnResetToDefault(key); }));
        PropertyGridColumns* columns = &grid.Columns();
        built = right.Value()->Construct(
            {.content = reset_,
             .brush = TransparentBrush(),
             .padding = grid.Spacing().rightPadding,
             .desiredSize = Bindable<Vec2>(Delegate<Vec2()>::CreateLambda(
                 [columns]() noexcept { return Vec2{columns->RightWidth(), 0}; })),
             // 오른쪽 열 내용은 오른쪽 끝이다(UE SDetailSingleItemRow 773–786행 HAlign_Right).
             .horizontalAlignment = StackAlignment::End,
             .verticalAlignment = StackAlignment::Center});
        right.Value()->SetClipToBounds(true);
    }

    highlightName_ = name_ && node.matched && !grid.SearchWords().IsEmpty();
    if (built) {
        built = ApplyNameHighlight(FindUiHostServices());
    }

    if (!built) {
        return built;
    }

    nameElement_ = name.Value();
    auto columns = MakeColumns(grid, cell.Value(), value.Value(), right.Value());
    if (!columns) {
        return Result<void>::Failure(columns.Error());
    }

    columns_ = columns.Value();
    built = stack_->TryAddSlot(columns_, {.rule = StackSizeRule::Fill});
    if (built) {
        built = AddWarning(grid, data, item.depth);
    }

    if (built) {
        built = ApplyState(data);
    }

    InvalidateLayout();
    return built;
}

Result<void> PropertyGridPropertyRow::SetNameToolTip(const PropertyGridItem& data) noexcept {
    if (!grid_) {
        return Result<void>::Success();
    }

    // 값을 따라가는 화면은 프레임마다 상태를 다시 적용한다.
    Text help = RowToolTipText(data);
    if (hasNameToolTip_ && toolTipHelp_.IsIdentical(help) &&
        toolTipName_.IsIdentical(data.displayName.text)) {
        return Result<void>::Success();
    }

    // 실패하면 다음에 다시 단다.
    hasNameToolTip_ = false;
    auto set = ReplaceNameToolTip(*nameElement_, data, help);
    if (set && warning_) {
        // 경고도 그 값의 것이라 같은 툴팁을 연다(35.21절).
        set = ReplaceNameToolTip(*warning_, data, help);
    }

    if (!set) {
        return set;
    }

    toolTipName_ = data.displayName.text.Clone();
    toolTipHelp_ = Move(help);
    hasNameToolTip_ = true;
    return Result<void>::Success();
}

Result<void> PropertyGridPropertyRow::ReplaceNameToolTip(Element& target,
                                                         const PropertyGridItem& data,
                                                         const Text& help) noexcept {
    Allocator& allocator = grid_->GridAllocator();
    const SharedPtr<TextShaper>& shaper = grid_->SharedShaper();
    if (!name_ || !HasGridText(data.displayName)) {
        return SetTextToolTip(target, allocator, shaper, help);
    }

    // 이름 칸 폭은 분할선이 정하므로 잘렸는지는 여는 순간에 본다. 다 보이고 도움말도 없으면 열지
    // 않는다(실패한 factory는 뜨지 않는다). 레이블과 target은 행을 다시 묶을 때 함께 떼인다.
    return target.SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda(
            [&allocator, shaper, label = name_.Get(), help = help.Clone(),
             name = data.displayName.text.Clone()]() noexcept -> Result<SharedPtr<Element>> {
                if (!label->IsTruncated()) {
                    return help.IsEmpty() ? Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound)
                                          : MakeTextToolTip(*label, allocator, shaper, help);
                }

                if (help.IsEmpty()) {
                    return MakeTextToolTip(*label, allocator, shaper, name);
                }

                return MakeTextToolTip(
                    *label, allocator, shaper,
                    Text::Format(PropertyGridNameWithToolTip, {{"Name", name}, {"ToolTip", help}}));
            }),
        help);
}

Result<void> PropertyGridPropertyRow::ApplyState(const PropertyGridItem& data) noexcept {
    // 꺼짐만 이름·값을 막는다(섞임은 편집 가능 — 35.12절).
    const CheckState condition = data.editConditionToggle.ValueOr(CheckState::Checked);
    const bool conditionOn = condition != CheckState::Unchecked;
    const bool active = data.enabled && conditionOn;
    const bool editable = active && !data.readOnly;
    const bool toggleable = !data.readOnly || data.editConditionWhenReadOnly;
    editConditionMixed_ = condition == CheckState::Indeterminate;
    if (editCondition_) {
        // SetState는 OnChanged를 부르지 않는다(사용자 조작만 알린다).
        if (auto state = editCondition_->SetState(condition); !state) {
            return state;
        }

        editCondition_->SetEnabled(data.enabled && toggleable);
    }

    if (reset_) {
        // 읽기 전용 행도 자리는 두되 보이지 않는다(UE 1157–1161행 — 자리 유지 모드라 다르지 않으면
        // 단추가 빈 아이콘·비활성이다). 다를 때도 편집할 수 없으면 끈다.
        const bool differs = toggleable && (data.differsFromDefault || data.customResetVisible);
        reset_->SetDiffers(differs);
        reset_->SetEnabled(differs && active);
    }

    // 이름·값은 편집 조건이 꺼졌거나 비활성이면 흐리게(UE 436–453·548–557행) — 체크 상자만 남는다.
    if (nameElement_) {
        if (auto faded = nameElement_->SetRenderOpacity(active ? 1.0f : DisabledOpacity); !faded) {
            return faded;
        }

        if (auto tip = SetNameToolTip(data); !tip) {
            return tip;
        }
    }

    if (warning_) {
        if (auto faded = warning_->SetContentOpacity(active ? 1.0f : DisabledOpacity); !faded) {
            return faded;
        }
    }

    if (value_) {
        value_->SetEnabled(editable);
    }

    // 원소 메뉴(Insert·Delete·Duplicate)는 값 칸 옆 칸이라 따로 끈다.
    if (elementMenu_) {
        elementMenu_->SetEnabled(editable);
    }

    if (arrayAdd_) {
        arrayAdd_->SetEnabled(editable);
    }

    if (arrayClear_) {
        arrayClear_->SetEnabled(editable);
    }

    return Result<void>::Success();
}

void PropertyGridPropertyRow::Unbind() noexcept {
    if (stack_) {
        ClearStack(*stack_);
    }

    if (warning_) {
        (void)RemoveChild(*warning_);
        warning_.Reset();
    }

    indent_.Reset();
    arrow_.Reset();
    editCondition_.Reset();
    nameElement_.Reset();
    toolTipName_.Reset();
    toolTipHelp_.Reset();
    hasNameToolTip_ = false;
    columns_.Reset();
    reset_.Reset();
    name_.Reset();
    value_.Reset();
    arrayAdd_.Reset();
    arrayClear_.Reset();
    elementMenu_.Reset();
    highlightName_ = false;
    PropertyGridRow::Unbind();
}

void PropertyGridPropertyRow::OnFocusWithinChanged(uint32 user, bool within) noexcept {
    PropertyGridRow::OnFocusWithinChanged(user, within);
    // 반납된 행은 격자가 없다.
    if (!within && grid_ != nullptr) {
        grid_->Source().OnRowFocusLeft(key_);
    }
}

Result<void> PropertyGridPropertyRow::ApplyNameHighlight(const UiHostServices* host) noexcept {
    if (!highlightName_ || !name_ || !grid_) {
        return Result<void>::Success();
    }

    return HighlightNameLabel(*name_, host, grid_->GridAllocator(), grid_->SearchWords());
}

void PropertyGridPropertyRow::ApplyTextContext(const UiHostServices& host) noexcept {
    PropertyGridRow::ApplyTextContext(host);
    if (auto highlighted = ApplyNameHighlight(&host); !highlighted) {
        Log::Error(LogToolElements, "The property grid could not highlight a row name: {Error}",
                   ErrorCodeName(highlighted.Error()));
    }
}

void PropertyGridPropertyRow::ColumnsChanged() noexcept {
    if (columns_) {
        columns_->InvalidateLayout();
    }

    InvalidatePaint();
}

Vec2 PropertyGridPropertyRow::ComputeDesiredSize(float) const noexcept {
    // 내용 아래에 구분선 1 px이 붙는다(Arrange가 그만큼 뺀다).
    const Vec2 content = stack_ ? stack_->GetDesiredSize() : Vec2{};
    if (!warning_) {
        return {content.x, RowHeight(content.y, 0)};
    }

    const Vec2 warning = warning_->GetDesiredSize();
    return {math::Max(content.x, WarningStart() + warning.x), RowHeight(content.y, warning.y)};
}

float PropertyGridPropertyRow::WarningStart() const noexcept {
    // 이름(전체 폭 행은 그 요소)이 시작하는 자리다. 둘 다 행의 왼쪽에서 시작하는 쌓기의 칸이다.
    const Element* first = columns_ ? nameElement_.Get() : value_.Get();
    const auto* stack = first ? ElementCast<StackPanel>(first->Parent()) : nullptr;
    return stack ? SlotStart(*stack, *first) : 0.0f;
}

float PropertyGridPropertyRow::MeasureWarning(float width) noexcept {
    if (!warning_) {
        return 0;
    }

    warning_->SetContentStart(WarningStart());
    return warning_->MeasureForWidth(width).y;
}

Vec2 PropertyGridPropertyRow::MeasureForWidth(float width) noexcept {
    // 열이 있는 행은 열마다 제 폭으로 재고, 경고 줄은 행의 폭으로 잰다.
    Element* measured = columns_ ? static_cast<Element*>(columns_.Get()) : stack_.Get();
    const Vec2 content = measured ? measured->MeasureForWidth(width) : Vec2{};
    return {width, RowHeight(content.y, MeasureWarning(width))};
}

Result<void> PropertyGridPropertyRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float height = math::Max(0.0f, geometry.size.y - PropertyGridRowSeparator);
    // 경고 줄은 행의 맨 아래이고 열은 남는 위쪽을 쓴다.
    const float warningHeight = math::Min(height, MeasureWarning(geometry.size.x));
    const float contentHeight = height - warningHeight;
    auto arranged = stack_ ? stack_->ArrangeIfNeeded(
                                 geometry.MakeChild({geometry.size.x, contentHeight}, {}, {}, {}))
                           : Result<void>::Success();
    if (arranged && warning_) {
        arranged = warning_->ArrangeIfNeeded(geometry.MakeChild(
            {geometry.size.x, warningHeight}, {1, 0, 0, 1, 0, contentHeight}, {}, {}));
    }

    return arranged;
}

AccessibleRole PropertyGridPropertyRow::GetAccessibleRole() const noexcept {
    return AccessibleRole::TreeItem;
}

AccessibleState PropertyGridPropertyRow::GetAccessibleState() const noexcept {
    return hasChildren_ ? AccessibleState{.expanded = expanded_} : AccessibleState{};
}

Text PropertyGridPropertyRow::DefaultAccessibleText() const noexcept {
    return accessibleName_.Clone();
}

} // namespace rocks::ui
