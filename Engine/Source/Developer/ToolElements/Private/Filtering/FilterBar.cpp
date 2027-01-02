#include <ToolElements/Filtering/FilterBar.h>

#include "FilterChip.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <Localization/TextSort.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 칩 색 띠 폭, 꺼진 칩 불투명도다(UE SFilter 색 상자·흐린 꺼짐). 칩·줄 사이, 띠·글자 사이, 칩
// 안 여백은 테마 키다(MetricStyles.h "FilterBar.*" — 칩 버튼 스타일 여백은 0).
constexpr float FilterChipStripWidth = 4.0f;
constexpr float FilterChipDisabledOpacity = 0.45f;
// 배치 전 첫 측정의 줄 폭 한도다(사실상 한 줄 — 배치 뒤에는 받은 폭).
constexpr float FilterBarFirstMeasureExtent = 1.0e6f;

// 메뉴 글자·툴팁이다(UE 5.8 SBasicFilterBar 609–655·1615–1622행 영어 원문).
constexpr TextLiteral FilterAddToolTip =
    Loc("ToolElements.FilterBar.AddToolTip", "Open the Add Filter Menu to add or manage filters.");
constexpr TextLiteral FilterResetLabel = Loc("ToolElements.FilterBar.Reset", "Reset Filters");
constexpr TextLiteral FilterResetToolTip =
    Loc("ToolElements.FilterBar.ResetToolTip", "Resets current filter selection");
// 하위 메뉴 모양의 제목과 설명이다(UE SAssetFilterBar 1050·1148행, SBasicFilterBar 1655행,
// AssetFilterBar.cpp 51행).
constexpr TextLiteral FilterTypeHeading =
    Loc("ToolElements.FilterBar.TypeFilters", "Type Filters",
        {.note = "Menu heading above the categories of type filters."});
constexpr TextLiteral FilterOtherHeading =
    Loc("ToolElements.FilterBar.OtherFilters", "Other Filters",
        {.note = "Menu heading above the remaining filter categories."});
constexpr TextLiteral FilterCategoryHeading =
    Loc("ToolElements.FilterBar.CategoryFilters", "{Category} Filters",
        {.note = "Menu heading and entry for all filters of a category, for example Basic."});
constexpr TextLiteral FilterTypeToolTip =
    Loc("ToolElements.FilterBar.TypeToolTip", "Filter by {Filter}",
        {.note = "Filter is a type name, for example Static Mesh."});
constexpr TextLiteral FilterOptionsHeading =
    Loc("ToolElements.FilterBar.Options", "Filter Options");
// 칩 이름이 든 항목은 서식이다(UE "Remove: {0}" 등 — Filter는 필터 이름 Text).
constexpr TextLiteral FilterRemoveFormat =
    Loc("ToolElements.FilterBar.Remove", "Remove: {Filter}", {.note = "Filter is a filter name."});
constexpr TextLiteral FilterRemoveToolTip =
    Loc("ToolElements.FilterBar.RemoveToolTip",
        "Remove this filter from the list. It can be added again in the filters menu.");
constexpr TextLiteral FilterEnableOnlyFormat =
    Loc("ToolElements.FilterBar.EnableOnly", "Enable Only This: {Filter}",
        {.note = "Filter is a filter name."});
constexpr TextLiteral FilterEnableOnlyToolTip =
    Loc("ToolElements.FilterBar.EnableOnlyToolTip", "Enable only this filter from the list.");
constexpr TextLiteral FilterBulkHeading =
    Loc("ToolElements.FilterBar.BulkOptions", "Bulk Filter Options");
constexpr TextLiteral FilterEnableAllLabel =
    Loc("ToolElements.FilterBar.EnableAll", "Enable All Filters");
constexpr TextLiteral FilterEnableAllToolTip =
    Loc("ToolElements.FilterBar.EnableAllToolTip", "Enables all filters.");
constexpr TextLiteral FilterDisableAllLabel =
    Loc("ToolElements.FilterBar.DisableAll", "Disable All Filters");
constexpr TextLiteral FilterDisableAllToolTip =
    Loc("ToolElements.FilterBar.DisableAllToolTip", "Disables all active filters.");
constexpr TextLiteral FilterRemoveAllLabel =
    Loc("ToolElements.FilterBar.RemoveAll", "Remove All Filters");
constexpr TextLiteral FilterRemoveAllToolTip =
    Loc("ToolElements.FilterBar.RemoveAllToolTip", "Removes all filters from the list.");
constexpr TextLiteral FilterRemoveAllButFormat =
    Loc("ToolElements.FilterBar.RemoveAllBut", "Remove All But This: {Filter}",
        {.note = "Filter is a filter name."});
constexpr TextLiteral FilterRemoveAllButToolTip =
    Loc("ToolElements.FilterBar.RemoveAllButToolTip",
        "Remove all other filters except this one from the list.");

// 같은 범주인지다(Text::IsIdentical — 빈 범주 두 형태는 같은 "없음").
bool SameFilterCategory(const Text& a, const Text& b) noexcept {
    return (a.IsEmpty() && b.IsEmpty()) || a.IsIdentical(b);
}

} // namespace

FilterBar::FilterBar(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), entries_(allocator),
      categories_(allocator), spacing_(DefaultMetricValue(FilterBarSpacingMetric)),
      chipLabelGap_(DefaultMetricValue(FilterBarChipLabelGapMetric)),
      chipPadding_(DefaultMetricValue(FilterBarChipPaddingMetric)) {
}

FilterBar::~FilterBar() noexcept {
    // 단추는 다른 부모가 쥐고 더 오래 살 수 있다. 메뉴 함수가 이 막대를 가리키므로 끊는다.
    if (isAddButtonDetached_ && addButton_) {
        addButton_->DisconnectMenu();
    }
}

Result<void> FilterBar::Construct(Args&& args) noexcept {
    if (row_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : NormalFontSize;
    spacing_ = FindMetric(FilterBarSpacingMetric);
    chipLabelGap_ = FindMetric(FilterBarChipLabelGapMetric);
    chipPadding_ = FindMetric(FilterBarChipPaddingMetric);
    changed_ = Move(args.onChanged);
    for (const FilterBarItem& item : args.filters) {
        if (item.name.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const FilterBarItem& item : args.filters) {
        Entry entry;
        entry.name = item.name.Clone();
        entry.category = item.category.Clone();
        entry.color = item.color;
        entry.icon = item.icon;
        entry.toolTip = item.toolTip.IsEmpty() && item.isType
                            ? FilterTypeToolTip.Format({{"Filter", item.name}})
                            : item.toolTip.Clone();
        const usize index = entries_.Size();
        auto copied = entries_.TryPushBack(Move(entry));
        if (copied) {
            copied = AddToCategory(item.category, item.isType, index, args.categories);
        }

        for (const Text& extra : item.extraCategories) {
            if (copied) {
                copied = AddToCategory(extra, item.isType, index, args.categories);
            }
        }

        if (!copied) {
            return copied;
        }
    }

    menuLayout_ = args.menuLayout;
    expandedCategory_ = Move(args.expandedCategory);

    auto row = SharedPtr<WrapStack>::TryMake(allocator_, allocator_);
    auto add = SharedPtr<ActionButton>::TryMake(allocator_, allocator_, shaper_);
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    if (!row || !add || !menu) {
        return Result<void>::Failure(!menu ? menu.Error() : ErrorCode::OutOfMemory);
    }

    row_ = row.Value();
    addButton_ = add.Value();
    isAddButtonDetached_ = args.detachAddButton;
    chipMenu_ = menu.Value();
    // 추가 단추는 깔때기 아이콘 콤보다(UE MakeAddFilterButton — SimpleComboButtonWithIcon·툴팁).
    auto built = add.Value()->Initialize(
        {.kind = ActionButtonKind::Simple,
         .icon = icons::Filter,
         .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, &FilterBar::MakeAddMenu),
         .fontSize = fontSize_});
    if (built) {
        built = SetTextToolTip(*addButton_, allocator_, shaper_, FilterAddToolTip);
    }

    if (built) {
        chipMenu_->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateRaw(this, &FilterBar::MakeChipMenu));
        built = row_->SetSpacing({spacing_, spacing_});
        // 칩 줄은 받은 폭에서 줄바꿈한다(UE SBasicFilterBar의 SWrapBox UseAllottedSize). 배치 전 첫
        // 측정은 한 줄이다(한도 0이면 칩마다 줄을 바꿔 첫 프레임이 높다).
        row_->SetUseAllottedSize(true);
    }

    if (built) {
        built = row_->SetPreferredExtent(FilterBarFirstMeasureExtent);
    }

    if (built && !isAddButtonDetached_) {
        built = row_->TryAddChild(addButton_);
    }

    if (built) {
        built = TryAddChild(row_);
    }

    if (built) {
        built = TryAddChild(chipMenu_);
    }

    return built;
}

void FilterBar::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const float spacing = host.Metric(FilterBarSpacingMetric);
    const float labelGap = host.Metric(FilterBarChipLabelGapMetric);
    const Vec4 chipPadding = host.Metric(FilterBarChipPaddingMetric);
    if (spacing == spacing_ && labelGap == chipLabelGap_ && chipPadding == chipPadding_) {
        return;
    }

    auto applied = row_ ? row_->SetSpacing({spacing, spacing}) : Result<void>::Success();
    for (Entry& entry : entries_) {
        if (!applied || !entry.chip) {
            continue;
        }

        auto* content =
            entry.label ? StaticElementCast<StackPanel>(entry.label->Parent()) : nullptr;
        applied = content ? content->SetSlotBefore(*entry.label, labelGap)
                          : Result<void>::Failure(ErrorCode::NotFound);
        if (applied) {
            applied = entry.chip->SetContentPadding(chipPadding);
        }
    }

    if (!applied) {
        Log::Warning(LogToolElements, "The filter bar theme spacing could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
        return;
    }

    spacing_ = spacing;
    chipLabelGap_ = labelGap;
    chipPadding_ = chipPadding;
}

usize FilterBar::FilterCount() const noexcept {
    return entries_.Size();
}

Result<SharedPtr<FilterChip>> FilterBar::MakeChip(usize index) noexcept {
    Entry& entry = entries_[index];
    auto chip = SharedPtr<FilterChip>::TryMake(allocator_, allocator_);
    auto content = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto strip = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    // 칩 글자는 이름 Text에 묶는다 — 창 언어를 따른다.
    auto label = MakePlainLabel(allocator_, shaper_, entry.name, fontSize_);
    if (!chip || !content || !strip || !label) {
        return Result<SharedPtr<FilterChip>>::Failure(!label ? label.Error()
                                                             : ErrorCode::OutOfMemory);
    }

    strip.Value()->SetDesiredSize({FilterChipStripWidth, 0});
    strip.Value()->SetVisibility(Visibility::HitTestInvisible);
    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = strip.Value()->SetStyleBrush(StyleBrush::Color(entry.color));

    if (built) {
        built = content.Value()->TryAddSlot(strip.Value(), {});
    }

    if (built) {
        built = content.Value()->TryAddSlot(
            label.Value(), {.before = chipLabelGap_, .alignment = StackAlignment::Center});
    }

    if (built) {
        built =
            chip.Value()->Construct({.content = content.Value(), .contentPadding = chipPadding_});
    }

    if (built) {
        // 칩 바탕은 활성 "Button" 모양이고 여백은 칩 여백만이다(UE 칩 바탕 SBorder Padding 1).
        built = chip.Value()->SetThemeStyle(ButtonStyleName, DefaultButtonStyle,
                                            ButtonThemePadding::Zero);
    }

    if (!built) {
        return Result<SharedPtr<FilterChip>>::Failure(built.Error());
    }

    FilterBar* self = this;
    entry.label = label.Value();
    chip.Value()->SetOnRequest(FilterChip::RequestHandler::CreateLambda(
        [self, index](FilterChip::Request request) noexcept {
            Result<void> done = Result<void>::Success();
            switch (request) {
            case FilterChip::Request::Toggle:
                done = self->SetFilterEnabled(index, !self->IsEnabled(index));
                break;
            case FilterChip::Request::EnableAll:
                self->EnableAll();
                break;
            case FilterChip::Request::DisableAll:
                self->DisableAll();
                break;
            case FilterChip::Request::EnableOnly:
                done = self->EnableOnly(index);
                break;
            case FilterChip::Request::Remove:
                done = self->RemoveFilter(index);
                break;
            }

            if (!done) {
                Log::Warning(LogToolElements, "A filter chip action failed: {Error}",
                             ErrorCodeName(done.Error()));
            }
        }));
    chip.Value()->SetOnContextRequest(FilterChip::ContextRequest::CreateLambda(
        [self, index](Vec2 local, uint32 user, FocusCause cause) noexcept {
            self->OpenChipMenu(index, local, user, cause);
        }));
    return Result<SharedPtr<FilterChip>>::Success(chip.Value());
}

void FilterBar::OpenChipMenu(usize index, Vec2 chipLocal, uint32 user, FocusCause cause) noexcept {
    FilterChip* target = index < entries_.Size() ? entries_[index].chip.Get() : nullptr;
    AffineTransform2D inverse;
    if (!target || !GetGeometry().render.TryInverse(inverse)) {
        Log::Warning(LogToolElements,
                     "The filter chip menu could not open: the chip or bar is not arranged");
        return;
    }

    // 칩 로컬 지점을 막대 로컬(문맥 메뉴 자리 — 막대 원점)로 옮긴다.
    const Vec2 point = inverse.Apply(target->GetGeometry().render.Apply(chipLocal));
    menuChip_ = index;
    if (auto opened = chipMenu_->OpenAt(point, user, cause); !opened) {
        Log::Warning(LogToolElements, "The filter chip menu could not open: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

void FilterBar::ApplyChipLook(Entry& entry) noexcept {
    if (!entry.chip) {
        return;
    }

    entry.chip->SetFilterEnabled(entry.enabled);
    if (auto set = entry.chip->SetRenderOpacity(entry.enabled ? 1.0f : FilterChipDisabledOpacity);
        !set) {
        Log::Warning(LogToolElements, "A filter chip could not dim: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

void FilterBar::Changed() noexcept {
    InvalidateLayout();
    changed_.ExecuteIfBound();
}

bool FilterBar::DetachChip(Entry& entry) noexcept {
    if (!row_->RemoveChild(*entry.chip)) {
        Log::Error(LogToolElements, "The filter chip '{Name}' could not be removed from the bar",
                   entry.name.SourcePattern());
        return false;
    }

    entry.chip.Reset();
    entry.label.Reset();
    entry.enabled = false;
    return true;
}

Result<void> FilterBar::AddFilter(usize index, bool enabled) noexcept {
    if (index >= entries_.Size() || !row_) {
        return Result<void>::Failure(index >= entries_.Size() ? ErrorCode::InvalidArgument
                                                              : ErrorCode::NotReady);
    }

    if (entries_[index].chip) {
        return SetFilterEnabled(index, enabled);
    }

    auto attached = AttachChip(index, enabled);
    if (attached) {
        Changed();
    }

    return attached;
}

Result<void> FilterBar::AttachChip(usize index, bool enabled) noexcept {
    Entry& entry = entries_[index];
    auto chip = MakeChip(index);
    if (!chip) {
        return Result<void>::Failure(chip.Error());
    }

    auto added = row_->TryAddChild(chip.Value());
    if (!added) {
        return added;
    }

    entry.chip = chip.Value();
    entry.enabled = enabled;
    ApplyChipLook(entry);
    return Result<void>::Success();
}

Result<void> FilterBar::RemoveFilter(usize index) noexcept {
    if (index >= entries_.Size() || !entries_[index].chip) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!DetachChip(entries_[index])) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Changed();
    return Result<void>::Success();
}

Result<void> FilterBar::SetFilterEnabled(usize index, bool enabled) noexcept {
    if (index >= entries_.Size() || !entries_[index].chip) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Entry& entry = entries_[index];
    if (entry.enabled == enabled) {
        return Result<void>::Success();
    }

    entry.enabled = enabled;
    ApplyChipLook(entry);
    Changed();
    return Result<void>::Success();
}

Result<void> FilterBar::EnableOnly(usize index) noexcept {
    if (index >= entries_.Size() || !entries_[index].chip) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    bool changed = false;
    for (usize i = 0; i < entries_.Size(); ++i) {
        Entry& entry = entries_[i];
        const bool next = i == index;
        if (entry.chip && entry.enabled != next) {
            entry.enabled = next;
            ApplyChipLook(entry);
            changed = true;
        }
    }

    if (changed) {
        Changed();
    }

    return Result<void>::Success();
}

bool FilterBar::SetAllEnabled(bool enabled) noexcept {
    bool changed = false;
    for (Entry& entry : entries_) {
        if (entry.chip && entry.enabled != enabled) {
            entry.enabled = enabled;
            ApplyChipLook(entry);
            changed = true;
        }
    }

    return changed;
}

void FilterBar::EnableAll() noexcept {
    if (SetAllEnabled(true)) {
        Changed();
    }
}

void FilterBar::DisableAll() noexcept {
    if (SetAllEnabled(false)) {
        Changed();
    }
}

void FilterBar::RemoveAll() noexcept {
    bool changed = false;
    for (Entry& entry : entries_) {
        if (entry.chip && DetachChip(entry)) {
            changed = true;
        }
    }

    if (changed) {
        Changed();
    }
}

Result<void> FilterBar::RemoveAllBut(usize index) noexcept {
    if (index >= entries_.Size() || !entries_[index].chip) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    bool changed = false;
    for (usize i = 0; i < entries_.Size(); ++i) {
        if (i != index && entries_[i].chip && DetachChip(entries_[i])) {
            changed = true;
        }
    }

    if (changed) {
        Changed();
    }

    return Result<void>::Success();
}

bool FilterBar::HasAnyFilters() const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.chip) {
            return true;
        }
    }

    return false;
}

bool FilterBar::IsAdded(usize index) const noexcept {
    return index < entries_.Size() && static_cast<bool>(entries_[index].chip);
}

bool FilterBar::IsEnabled(usize index) const noexcept {
    return index < entries_.Size() && entries_[index].chip && entries_[index].enabled;
}

SharedPtr<MenuAnchor> FilterBar::DetachedAddButton() const noexcept {
    return isAddButtonDetached_ ? addButton_ : SharedPtr<MenuAnchor>();
}

MenuAnchor* FilterBar::AddButton() const noexcept {
    return addButton_.Get();
}

Button* FilterBar::Chip(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index].chip.Get() : nullptr;
}

MenuAnchor* FilterBar::ChipMenu() const noexcept {
    return chipMenu_.Get();
}

Result<void> FilterBar::AddToCategory(const Text& name, bool isType, usize item,
                                      Span<const FilterBarCategory> details) noexcept {
    for (Category& category : categories_) {
        if (category.isType == isType && SameFilterCategory(category.name, name)) {
            return category.items.Contains(item) ? Result<void>::Success()
                                                 : category.items.TryPushBack(item);
        }
    }

    Category category(allocator_);
    category.name = name.Clone();
    category.isType = isType;
    for (const FilterBarCategory& detail : details) {
        if (SameFilterCategory(detail.name, name)) {
            category.toolTip = detail.toolTip.Clone();
            category.icon = detail.icon;
        }
    }

    auto added = category.items.TryPushBack(item);
    return added ? categories_.TryPushBack(Move(category)) : Move(added);
}

TextContextSnapshot FilterBar::MenuTextContext() const noexcept {
    const UiHostServices* host = FindUiHostServices();
    return host && host->TextContext().IsValid() ? host->TextContext()
                                                 : TextContextSnapshot::Source();
}

usize FilterBar::AddedCount(const Category& category) const noexcept {
    usize count = 0;
    for (const usize index : category.items) {
        count += IsAdded(index) ? 1 : 0;
    }

    return count;
}

Result<void> FilterBar::ToggleCategory(usize category) noexcept {
    // 알림이 막대를 바꿀 수 있으므로 모두 마친 뒤 한 번 알린다.
    const Category& target = categories_[category];
    const usize added = AddedCount(target);
    // 일부만 더해졌으면 타입 범주는 지우고 나머지 범주는 마저 더한다(UE IsTypeCategoryInUse는
    // 하나라도, IsFrontendFilterCategoryInUse는 모두 쓰일 때 참이다).
    const bool removes = target.isType ? added > 0 : added == target.items.Size();
    Result<void> done = Result<void>::Success();
    bool changed = false;
    for (const usize index : target.items) {
        if (!done || IsAdded(index) != removes) {
            continue;
        }

        done = !removes                      ? AttachChip(index, true)
               : DetachChip(entries_[index]) ? Result<void>::Success()
                                             : Result<void>::Failure(ErrorCode::NotFound);
        changed = changed || static_cast<bool>(done);
    }

    if (changed) {
        Changed();
    }

    return done;
}

void FilterBar::AddFilterRow(MenuBuilder& menu, usize index) noexcept {
    FilterBar* self = this;
    menu.AddEntry(entries_[index].name,
                  {.execute = Delegate<void()>::CreateLambda([self, index]() noexcept {
                       auto toggled = self->IsAdded(index) ? self->RemoveFilter(index)
                                                           : self->AddFilter(index);
                       if (!toggled) {
                           Log::Warning(LogToolElements,
                                        "A filter could not be added or removed: {Error}",
                                        ErrorCodeName(toggled.Error()));
                       }
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [self, index]() noexcept { return self->IsAdded(index); }),
                   .check = MenuCheckKind::Check,
                   .icon = entries_[index].icon,
                   .toolTip = entries_[index].toolTip.Clone()});
}

MenuAction FilterBar::MakeCategoryAction(usize category) noexcept {
    FilterBar* self = this;
    return {.execute = Delegate<void()>::CreateLambda([self, category]() noexcept {
                if (auto toggled = self->ToggleCategory(category); !toggled) {
                    Log::Warning(LogToolElements,
                                 "A filter category could not be added or removed: {Error}",
                                 ErrorCodeName(toggled.Error()));
                }
            }),
            .isChecked = Delegate<bool()>::CreateLambda([self, category]() noexcept {
                const Category& target = self->categories_[category];
                return self->AddedCount(target) == target.items.Size();
            }),
            .isUndetermined = Delegate<bool()>::CreateLambda([self, category]() noexcept {
                const Category& target = self->categories_[category];
                const usize added = self->AddedCount(target);
                return added > 0 && added < target.items.Size();
            }),
            .check = MenuCheckKind::Check,
            .toolTip = categories_[category].toolTip.Clone()};
}

void FilterBar::AddCategorySubMenu(MenuBuilder& menu, usize category) noexcept {
    FilterBar* self = this;
    menu.AddSubMenu(
        categories_[category].name,
        MenuFill::CreateLambda([self, category](MenuBuilder& sub) noexcept -> Result<void> {
            const Category& source = self->categories_[category];
            Array<usize> order(self->allocator_);
            if (auto copied = order.TryAppend(source.items.View()); !copied) {
                return copied;
            }

            // 타입은 이름순, 나머지는 더한 순서다(UE).
            if (source.isType) {
                auto sorted = SortByShownText(order.View(), self->MenuTextContext(),
                                              [self](usize index, ShownTextKey& key) noexcept {
                                                  return key.Append(self->entries_[index].name);
                                              });
                if (!sorted) {
                    return sorted;
                }
            }

            for (const usize index : order) {
                self->AddFilterRow(sub, index);
            }

            return Result<void>::Success();
        }),
        MakeCategoryAction(category));
}

Result<void> FilterBar::AddSubMenuSections(MenuBuilder& menu) noexcept {
    Array<usize> types(allocator_);
    for (usize i = 0; i < categories_.Size(); ++i) {
        const Category& category = categories_[i];
        if (!category.isType) {
            continue;
        }

        if (expandedCategory_.IsEmpty() || !SameFilterCategory(category.name, expandedCategory_)) {
            if (auto added = types.TryPushBack(i); !added) {
                return added;
            }

            continue;
        }

        const Text heading = FilterCategoryHeading.Format({{"Category", category.name}});
        menu.BeginSection(heading);
        MenuAction all = MakeCategoryAction(i);
        all.icon = category.icon;
        menu.AddEntry(heading, Move(all));
        menu.AddSeparator();
        for (const usize index : category.items) {
            AddFilterRow(menu, index);
        }
    }

    auto sorted = SortByShownText(types.View(), MenuTextContext(),
                                  [this](usize index, ShownTextKey& key) noexcept {
                                      return key.Append(categories_[index].name);
                                  });
    if (!sorted) {
        return sorted;
    }

    menu.BeginSection(FilterTypeHeading);
    for (const usize index : types) {
        AddCategorySubMenu(menu, index);
    }

    menu.BeginSection(FilterOtherHeading);
    for (usize i = 0; i < categories_.Size(); ++i) {
        if (!categories_[i].isType) {
            AddCategorySubMenu(menu, i);
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<Element>> FilterBar::MakeAddMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *addButton_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    FilterBar* self = this;
    MenuBuilder menu(context.Value(), addButton_.Get());
    // 맨 위는 Reset Filters다(UE PopulateCommonFilterSections — 칩이 없으면 쓸 수 없다).
    menu.BeginSection();
    menu.AddEntry(
        FilterResetLabel,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RemoveAll(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->HasAnyFilters(); }),
         .icon = icons::ResetToDefault,
         .toolTip = FilterResetToolTip});
    if (menuLayout_ == FilterBarMenuLayout::SubMenus) {
        if (auto added = AddSubMenuSections(menu); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    } else {
        // 범주마다 묶음이다(처음 나온 순서). 체크는 칩이 있는지다.
        for (const Category& category : categories_) {
            menu.BeginSection(category.name);
            for (const usize index : category.items) {
                AddFilterRow(menu, index);
            }
        }
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

Result<SharedPtr<Element>> FilterBar::MakeChipMenu() noexcept {
    if (menuChip_ >= entries_.Size()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *chipMenu_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    // 이름이 든 항목 글자다(UE "Remove: {0}" 등 — 이름 Text를 넣은 서식).
    const Text& name = entries_[menuChip_].name;

    FilterBar* self = this;
    const usize index = menuChip_;
    const auto warn = [](const Result<void>& result) noexcept {
        if (!result) {
            Log::Warning(LogToolElements, "A filter menu action failed: {Error}",
                         ErrorCodeName(result.Error()));
        }
    };
    MenuBuilder menu(context.Value(), chipMenu_.Get());
    menu.BeginSection(FilterOptionsHeading);
    menu.AddEntry(FilterRemoveFormat.Format({{"Filter", name}}),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, index, warn]() noexcept { warn(self->RemoveFilter(index)); }),
                   .toolTip = FilterRemoveToolTip});
    menu.AddEntry(FilterEnableOnlyFormat.Format({{"Filter", name}}),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, index, warn]() noexcept { warn(self->EnableOnly(index)); }),
                   .toolTip = FilterEnableOnlyToolTip});
    menu.BeginSection(FilterBulkHeading);
    menu.AddEntry(FilterEnableAllLabel, {.execute = Delegate<void()>::CreateLambda(
                                             [self]() noexcept { self->EnableAll(); }),
                                         .toolTip = FilterEnableAllToolTip});
    menu.AddEntry(FilterDisableAllLabel, {.execute = Delegate<void()>::CreateLambda(
                                              [self]() noexcept { self->DisableAll(); }),
                                          .toolTip = FilterDisableAllToolTip});
    menu.AddEntry(FilterRemoveAllLabel, {.execute = Delegate<void()>::CreateLambda(
                                             [self]() noexcept { self->RemoveAll(); }),
                                         .toolTip = FilterRemoveAllToolTip});
    menu.AddEntry(FilterRemoveAllButFormat.Format({{"Filter", name}}),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, index, warn]() noexcept { warn(self->RemoveAllBut(index)); }),
                   .toolTip = FilterRemoveAllButToolTip});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

Vec2 FilterBar::ComputeDesiredSize(float) const noexcept {
    return row_ ? row_->GetDesiredSize() : Vec2{};
}

Result<void> FilterBar::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!row_) {
        return Result<void>::Success();
    }

    auto arranged = row_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    // 문맥 메뉴 자리는 원점에 크기 0이다(지점은 OpenAt이 준다 — 26.9절).
    if (arranged) {
        arranged = chipMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui
