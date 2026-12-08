#include <ToolElements/Filtering/FilterBar.h>

#include "FilterChip.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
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
constexpr StringView FilterAddToolTip = "Open the Add Filter Menu to add or manage filters.";
constexpr StringView FilterResetLabel = "Reset Filters";
constexpr StringView FilterResetToolTip = "Resets current filter selection";
constexpr StringView FilterOptionsHeading = "Filter Options";
constexpr StringView FilterRemovePrefix = "Remove: ";
constexpr StringView FilterRemoveToolTip =
    "Remove this filter from the list. It can be added again in the filters menu.";
constexpr StringView FilterEnableOnlyPrefix = "Enable Only This: ";
constexpr StringView FilterEnableOnlyToolTip = "Enable only this filter from the list.";
constexpr StringView FilterBulkHeading = "Bulk Filter Options";
constexpr StringView FilterEnableAllLabel = "Enable All Filters";
constexpr StringView FilterEnableAllToolTip = "Enables all filters.";
constexpr StringView FilterDisableAllLabel = "Disable All Filters";
constexpr StringView FilterDisableAllToolTip = "Disables all active filters.";
constexpr StringView FilterRemoveAllLabel = "Remove All Filters";
constexpr StringView FilterRemoveAllToolTip = "Removes all filters from the list.";
constexpr StringView FilterRemoveAllButPrefix = "Remove All But This: ";
constexpr StringView FilterRemoveAllButToolTip =
    "Remove all other filters except this one from the list.";

} // namespace

FilterBar::FilterBar(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), entries_(allocator),
      spacing_(DefaultMetricValue(FilterBarSpacingMetric)),
      chipLabelGap_(DefaultMetricValue(FilterBarChipLabelGapMetric)),
      chipPadding_(DefaultMetricValue(FilterBarChipPaddingMetric)) {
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
        Entry entry(allocator_);
        auto copied = entry.name.TryAssign(item.name);
        if (copied) {
            copied = entry.category.TryAssign(item.category);
        }

        entry.color = item.color;
        if (copied) {
            copied = entries_.TryPushBack(Move(entry));
        }

        if (!copied) {
            return copied;
        }
    }

    auto row = SharedPtr<WrapStack>::TryMake(allocator_, allocator_);
    auto add = SharedPtr<ActionButton>::TryMake(allocator_, allocator_, shaper_);
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    if (!row || !add || !menu) {
        return Result<void>::Failure(!menu ? menu.Error() : ErrorCode::OutOfMemory);
    }

    row_ = row.Value();
    addButton_ = add.Value();
    chipMenu_ = menu.Value();
    // 추가 단추는 깔때기 아이콘 콤보다(UE MakeAddFilterButton — SimpleComboButtonWithIcon·툴팁).
    auto built = add.Value()->Initialize(
        {.kind = ActionButtonKind::Simple,
         .icon = icons::Filter,
         .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, &FilterBar::MakeAddMenu),
         .fontSize = fontSize_});
    if (built) {
        built = SetTextToolTip(*addButton_, allocator_, shaper_, Text::FromValue(FilterAddToolTip));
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

    if (built) {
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

        auto* content = entry.label ? static_cast<StackPanel*>(entry.label->Parent()) : nullptr;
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
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!chip || !content || !strip || !label) {
        return Result<SharedPtr<FilterChip>>::Failure(ErrorCode::OutOfMemory);
    }

    strip.Value()->SetDesiredSize({FilterChipStripWidth, 0});
    strip.Value()->SetVisibility(Visibility::HitTestInvisible);
    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = strip.Value()->SetStyleBrush(StyleBrush::Color(entry.color));
    if (built) {
        built = shaper_->Shape(*label.Value(), Text::FromValue(entry.name.View()), fontSize_);
    }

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
                   entry.name.View());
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

    Entry& entry = entries_[index];
    if (entry.chip) {
        return SetFilterEnabled(index, enabled);
    }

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
    Changed();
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

MenuAnchor* FilterBar::AddButton() const noexcept {
    return addButton_.Get();
}

Button* FilterBar::Chip(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index].chip.Get() : nullptr;
}

MenuAnchor* FilterBar::ChipMenu() const noexcept {
    return chipMenu_.Get();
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
        Text::FromValue(FilterResetLabel),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RemoveAll(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->HasAnyFilters(); }),
         .toolTip = Text::FromValue(FilterResetToolTip)});
    // 범주마다 묶음이다(처음 나온 순서). 체크는 칩이 있는지다.
    for (usize first = 0; first < entries_.Size(); ++first) {
        bool seen = false;
        for (usize before = 0; before < first && !seen; ++before) {
            seen = entries_[before].category.View() == entries_[first].category.View();
        }

        if (seen) {
            continue;
        }

        menu.BeginSection(Text::FromValue(entries_[first].category.View()));
        for (usize i = first; i < entries_.Size(); ++i) {
            if (entries_[i].category.View() != entries_[first].category.View()) {
                continue;
            }

            menu.AddEntry(Text::FromValue(entries_[i].name.View()),
                          {.execute = Delegate<void()>::CreateLambda([self, i]() noexcept {
                               auto toggled =
                                   self->IsAdded(i) ? self->RemoveFilter(i) : self->AddFilter(i);
                               if (!toggled) {
                                   Log::Warning(LogToolElements,
                                                "A filter could not be added or removed: {Error}",
                                                ErrorCodeName(toggled.Error()));
                               }
                           }),
                           .isChecked = Delegate<bool()>::CreateLambda(
                               [self, i]() noexcept { return self->IsAdded(i); }),
                           .check = MenuCheckKind::Check});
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

    // 이름이 든 항목 글자다(UE "Remove: {0}" 등 — 메뉴를 만드는 동안만 쓴다).
    const StringView name = entries_[menuChip_].name.View();
    auto remove = TryFormat(allocator_, "{}{}", FilterRemovePrefix, name);
    auto only = TryFormat(allocator_, "{}{}", FilterEnableOnlyPrefix, name);
    auto allBut = TryFormat(allocator_, "{}{}", FilterRemoveAllButPrefix, name);
    if (!remove || !only || !allBut) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    FilterBar* self = this;
    const usize index = menuChip_;
    const auto warn = [](const Result<void>& result) noexcept {
        if (!result) {
            Log::Warning(LogToolElements, "A filter menu action failed: {Error}",
                         ErrorCodeName(result.Error()));
        }
    };
    MenuBuilder menu(context.Value(), chipMenu_.Get());
    menu.BeginSection(Text::FromValue(FilterOptionsHeading));
    menu.AddEntry(Text::FromValue(remove.Value().View()),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, index, warn]() noexcept { warn(self->RemoveFilter(index)); }),
                   .toolTip = Text::FromValue(FilterRemoveToolTip)});
    menu.AddEntry(Text::FromValue(only.Value().View()),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, index, warn]() noexcept { warn(self->EnableOnly(index)); }),
                   .toolTip = Text::FromValue(FilterEnableOnlyToolTip)});
    menu.BeginSection(Text::FromValue(FilterBulkHeading));
    menu.AddEntry(
        Text::FromValue(FilterEnableAllLabel),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->EnableAll(); }),
         .toolTip = Text::FromValue(FilterEnableAllToolTip)});
    menu.AddEntry(
        Text::FromValue(FilterDisableAllLabel),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->DisableAll(); }),
         .toolTip = Text::FromValue(FilterDisableAllToolTip)});
    menu.AddEntry(
        Text::FromValue(FilterRemoveAllLabel),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->RemoveAll(); }),
         .toolTip = Text::FromValue(FilterRemoveAllToolTip)});
    menu.AddEntry(Text::FromValue(allBut.Value().View()),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, index, warn]() noexcept { warn(self->RemoveAllBut(index)); }),
                   .toolTip = Text::FromValue(FilterRemoveAllButToolTip)});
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
