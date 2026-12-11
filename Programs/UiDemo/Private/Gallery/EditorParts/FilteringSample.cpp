#include "FilteringSample.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Filtering/TextFilterCompare.h>
#include <ToolElements/Filtering/TextFilterTarget.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::ui::gallery {

namespace {

// 견본 자산이다(이름·형식·크기 KB).
struct FilteringAsset {
    StringView name;
    StringView type;
    uint32 sizeKb;
};

constexpr FilteringAsset FilteringAssets[FilteringAssetCount] = {
    {"SM_Rock_01", "Mesh", 512},
    {"SM_Rock_02", "Mesh", 640},
    {"SM_Tree_Oak", "Mesh", 2048},
    {"SM_Tree_Pine", "Mesh", 1792},
    {"SM_Crate", "Mesh", 96},
    {"SM_Barrel", "Mesh", 128},
    {"T_Rock_Albedo", "Texture", 4096},
    {"T_Rock_Normal", "Texture", 4096},
    {"T_Grass_Albedo", "Texture", 2048},
    {"T_Grass_Mask", "Texture", 512},
    {"T_Sky_HDR", "Texture", 16384},
    {"T_Crate_Albedo", "Texture", 1024},
    {"M_Rock", "Material", 24},
    {"M_Grass", "Material", 32},
    {"M_Water", "Material", 48},
    {"MI_Rock_Wet", "Material", 8},
    {"MI_Grass_Dry", "Material", 8},
    {"M_Sky", "Material", 16},
    {"S_Footstep_Grass", "Sound", 180},
    {"S_Footstep_Rock", "Sound", 160},
    {"S_Wind_Loop", "Sound", 2400},
    {"S_Water_Stream", "Sound", 3100},
    {"S_Crate_Break", "Sound", 220},
    {"S_Ambient_Forest", "Sound", 5200},
    {"BP_Door", "Blueprint", 64},
    {"BP_Crate", "Blueprint", 72},
    {"BP_WaterVolume", "Blueprint", 88},
    {"BP_Sky", "Blueprint", 120},
    {"BP_Spawner", "Blueprint", 56},
    {"BP_RockSlide", "Blueprint", 140},
};

// 필터 막대 칩이다(Type 범주 — type은 거를 자산 형식, Size 범주 — 1 MB 넘음). 막대에 넘길 때
// FilterBarItem(Text)으로 만든다.
struct FilteringChip {
    TextLiteral name;
    TextLiteral category;
    ThemeSlot color;
    StringView type;
};

constexpr TextLiteral FilteringTypeCategory = Loc("Gallery.Filtering.Type", "Type");
constexpr FilteringChip FilteringChips[] = {
    {Loc("Gallery.Filtering.Mesh", "Mesh"), FilteringTypeCategory, ThemeSlot::AccentBlue, "Mesh"},
    {Loc("Gallery.Filtering.Texture", "Texture"), FilteringTypeCategory, ThemeSlot::AccentRed,
     "Texture"},
    {Loc("Gallery.Filtering.Material", "Material"), FilteringTypeCategory, ThemeSlot::AccentGreen,
     "Material"},
    {Loc("Gallery.Filtering.Sound", "Sound"), FilteringTypeCategory, ThemeSlot::AccentYellow,
     "Sound"},
    {Loc("Gallery.Filtering.Blueprint", "Blueprint"), FilteringTypeCategory,
     ThemeSlot::AccentPurple, "Blueprint"},
    {Loc("Gallery.Filtering.Large", "Large (> 1 MB)"),
     Loc("Gallery.Filtering.Size", "Size"),
     ThemeSlot::AccentOrange,
     {}},
};
static_assert(FilteringLargeChip + 1 == sizeof(FilteringChips) / sizeof(FilteringChips[0]),
              "The large-size chip must be the last filter chip");
constexpr uint32 FilteringLargeKb = 1024;

// 콤보 항목은 재질 12 × 채널 5다(60개).
constexpr StringView FilteringSurfaces[] = {"Rock",  "Grass",  "Sand",    "Snow",
                                            "Water", "Metal",  "Wood",    "Brick",
                                            "Glass", "Fabric", "Leather", "Marble"};
constexpr StringView FilteringChannels[] = {"Albedo", "Normal", "Roughness", "Mask", "Emissive"};
static_assert(sizeof(FilteringSurfaces) / sizeof(FilteringSurfaces[0]) *
                      (sizeof(FilteringChannels) / sizeof(FilteringChannels[0])) ==
                  FilteringComboCount,
              "The combo sample must have FilteringComboCount options");

// 견본 목록 크기다(행 30개 중 일부가 보이는 높이).
constexpr Vec2 FilteringListSize{320.0f, 180.0f};
constexpr float FilteringSearchWidth = 320.0f;
constexpr float FilteringComboWidth = 220.0f;
constexpr float FilteringRowGap = 4.0f;
// 검색 문법 예다(문법 낱말은 번역하지 않는다).
constexpr TextLiteral FilteringSearchHint = Invariant("rock OR type=sound size>1024");

// 자산 하나를 식에 보인다(키: name·type·size — 크기는 KB 수라 < > 비교가 된다).
class FilteringTarget final : public TextFilterTarget {
public:
    FilteringTarget(const FilteringAsset& asset, StringView size) noexcept
        : asset_(asset), size_(size) {
    }

    bool TestText(StringView value, TextFilterTextMode mode) const noexcept override {
        return TextFilterCompareText(asset_.name, value, mode);
    }

    bool TestKey(StringView key, StringView value, TextFilterComparison comparison,
                 TextFilterTextMode mode) const noexcept override {
        if (EqualsIgnoringAsciiCase(key, "name")) {
            return TextFilterCompareValue(asset_.name, value, comparison, mode);
        }

        if (EqualsIgnoringAsciiCase(key, "type")) {
            return TextFilterCompareValue(asset_.type, value, comparison, mode);
        }

        return EqualsIgnoringAsciiCase(key, "size") &&
               TextFilterCompareValue(size_, value, comparison, mode);
    }

private:
    const FilteringAsset& asset_;
    StringView size_;
};

} // namespace

FilteringSample::FilteringSample(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), expression_(allocator), rows_(allocator),
      comboNames_(allocator) {
}

Result<void> FilteringSample::Build(GalleryGrid& grid, Platform platform) noexcept {
    if (search_ || !shaper_) {
        return Result<void>::Failure(search_ ? ErrorCode::AlreadyExists : ErrorCode::NotReady);
    }

    auto search = BuildSearchRow(platform);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    auto combo = BuildComboRow(platform);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    grid.AddRow("Filter Search", "SearchBox + TextFilterExpression + FilterBar", search.Value());
    grid.AddRow("Searchable Combo", "SearchableComboBox (type, Up/Down, Enter)", combo.Value());
    Refresh();
    return Result<void>::Success();
}

Result<SharedPtr<Element>> FilteringSample::BuildSearchRow(Platform platform) noexcept {
    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, platform);
    auto bar = SharedPtr<FilterBar>::TryMake(allocator_, allocator_, shaper_);
    auto rows = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
    auto listBox = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto searchBox = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto count = MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), SmallFontSize);
    if (!search || !bar || !rows || !scroll || !listBox || !searchBox || !column || !count) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    FilteringSample* self = this;
    auto built = search.Value()->Initialize(
        {.hint = FilteringSearchHint,
         .fontSize = NormalFontSize,
         .delayChanges = false,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->ApplySearch(text); })});
    if (built) {
        constexpr usize chipCount = sizeof(FilteringChips) / sizeof(FilteringChips[0]);
        FilterBarItem chips[chipCount];
        for (usize i = 0; i < chipCount; ++i) {
            chips[i] = {FilteringChips[i].name, FilteringChips[i].category,
                        FilteringChips[i].color};
        }

        built = bar.Value()->Construct(
            {.filters = chips,
             .fontSize = SmallFontSize,
             .onChanged = Delegate<void()>::CreateLambda([self]() noexcept { self->Refresh(); })});
    }

    // 처음에는 꺼진 칩 둘을 보인다(꺼진 칩은 거르지 않는다 — 누르면 켜진다).
    if (built) {
        built = bar.Value()->AddFilter(FilteringMeshChip, false);
    }

    if (built) {
        built = bar.Value()->AddFilter(FilteringSoundChip, false);
    }

    for (usize i = 0; built && i < FilteringAssetCount; ++i) {
        const FilteringAsset& asset = FilteringAssets[i];
        auto text = TryFormat(allocator_, "{}  ({}, {} KB)", asset.name, asset.type, asset.sizeKb);
        auto label = text ? MakePlainLabel(allocator_, shaper_,
                                           Text::FromValue(text.Value().View()), NormalFontSize)
                          : Result<SharedPtr<TextLabel>>::Failure(text.Error());
        built = label ? rows.Value()->TryAddSlot(label.Value(), {})
                      : Result<void>::Failure(label.Error());
        if (built) {
            built = rows_.TryPushBack(label.Value());
        }
    }

    if (built) {
        built = scroll.Value()->TryAddChild(rows.Value());
    }

    if (built) {
        built = listBox.Value()->SetWidthOverride(FilteringListSize.x);
    }

    if (built) {
        built = listBox.Value()->SetHeightOverride(FilteringListSize.y);
    }

    if (built) {
        built = listBox.Value()->TryAddChild(scroll.Value());
    }

    if (built) {
        built = searchBox.Value()->SetWidthOverride(FilteringSearchWidth);
    }

    if (built) {
        built = searchBox.Value()->TryAddChild(search.Value());
    }

    StackPanel::SlotArgs slots[] = {
        {.align = StackAlignment::Start, .content = searchBox.Value()},
        {.padding = FilteringRowGap, .align = StackAlignment::Fill, .content = bar.Value()},
        {.padding = FilteringRowGap, .align = StackAlignment::Start, .content = count.Value()},
        {.align = StackAlignment::Start, .content = listBox.Value()}};
    if (built) {
        built = column.Value()->Construct({.slots = slots});
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    count.Value()->SetColor(LabelColor);
    search_ = search.Value();
    bar_ = bar.Value();
    count_ = count.Value();
    return Result<SharedPtr<Element>>::Success(column.Value());
}

Result<SharedPtr<Element>> FilteringSample::BuildComboRow(Platform platform) noexcept {
    StringView names[FilteringComboCount];
    usize next = 0;
    for (const StringView surface : FilteringSurfaces) {
        for (const StringView channel : FilteringChannels) {
            auto name = TryFormat(allocator_, "T_{}_{}", surface, channel);
            if (!name) {
                return Result<SharedPtr<Element>>::Failure(name.Error());
            }

            if (auto kept = comboNames_.TryPushBack(Move(name.Value())); !kept) {
                return Result<SharedPtr<Element>>::Failure(kept.Error());
            }
        }
    }

    for (const String& name : comboNames_) {
        names[next++] = name.View();
    }

    auto combo = SharedPtr<SearchableComboBox>::TryMake(allocator_, allocator_, shaper_, platform);
    auto box = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto status = MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), SmallFontSize);
    if (!combo || !box || !column || !status) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    FilteringSample* self = this;
    TextLabel* label = status.Value().Get();
    const auto show = [self, label](int32 index) noexcept {
        self->comboSelection_ = index;
        auto text = TryFormat(self->allocator_, "Selected: {} (option {})",
                              self->comboNames_[static_cast<usize>(index)].View(), index);
        auto shaped = text ? BindPlainLabel(*label, self->shaper_,
                                            Text::FromValue(text.Value().View()), SmallFontSize)
                           : Result<void>::Failure(text.Error());
        if (!shaped) {
            Log::Warning(LogUiDemo, "The searchable combo status could not be updated: {Error}",
                         ErrorCodeName(shaped.Error()));
        }
    };
    auto built = combo.Value()->Construct(
        {.options = Span<const StringView>(names, FilteringComboCount),
         .selected = comboSelection_,
         .fontSize = NormalFontSize,
         .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
             [show](int32 index, SelectionCause) noexcept {
                 if (index >= 0) {
                     show(index);
                 }
             })});
    if (built) {
        built = box.Value()->SetWidthOverride(FilteringComboWidth);
    }

    if (built) {
        built = box.Value()->TryAddChild(combo.Value());
    }

    StackPanel::SlotArgs slots[] = {
        {.align = StackAlignment::Start, .content = box.Value()},
        {.padding = FilteringRowGap, .align = StackAlignment::Start, .content = status.Value()}};
    if (built) {
        built = column.Value()->Construct({.slots = slots});
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    status.Value()->SetColor(LabelColor);
    combo_ = combo.Value();
    comboStatus_ = status.Value();
    show(comboSelection_);
    return Result<SharedPtr<Element>>::Success(column.Value());
}

void FilteringSample::ApplySearch(StringView text) noexcept {
    auto parsed = expression_.Parse(text);
    EditableTextBox* box = search_ ? search_->Box() : nullptr;
    Result<void> shown = Result<void>::Success();
    if (parsed) {
        if (box && box->HasError()) {
            shown = box->SetError(Text{});
        }
    } else if (parsed.Error() == ErrorCode::InvalidArgument) {
        // 해석 오류는 글자 번호와 함께 상자에 보인다(UE SSearchBox 오류 글자 — 실패한 식은 아무것도
        // 맞지 않는다). 자리는 byte라 앞부분 글자 수로 바꾼다.
        auto before = text.TryLeftBytes(expression_.ErrorPosition());
        auto counted =
            before ? before.Value().TryCountCodePoints() : Result<usize>::Failure(before.Error());
        auto message =
            counted ? TryFormat(allocator_, "Invalid filter near character {}", counted.Value() + 1)
                    : Result<String>::Failure(counted.Error());
        shown = !message ? Result<void>::Failure(message.Error())
                : box    ? box->SetError(Text::FromValue(message.Value().View()))
                         : Result<void>::Success();
    } else {
        Log::Warning(LogUiDemo, "The filter expression could not be parsed: {Error}",
                     ErrorCodeName(parsed.Error()));
    }

    if (!shown) {
        Log::Warning(LogUiDemo, "The filter error text could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    Refresh();
}

bool FilteringSample::PassesChips(usize asset) const noexcept {
    if (!bar_) {
        return true;
    }

    // 같은 범주는 OR, 다른 범주는 AND다(UE FFilterCategory). 켜진 칩이 없는 범주는 거르지 않는다.
    bool typeActive = false;
    bool typeMatch = false;
    for (usize chip = 0; chip < FilteringLargeChip; ++chip) {
        if (bar_->IsEnabled(chip)) {
            typeActive = true;
            typeMatch = typeMatch || FilteringChips[chip].type == FilteringAssets[asset].type;
        }
    }

    if (typeActive && !typeMatch) {
        return false;
    }

    return !bar_->IsEnabled(FilteringLargeChip) || FilteringAssets[asset].sizeKb > FilteringLargeKb;
}

void FilteringSample::Refresh() noexcept {
    usize visible = 0;
    for (usize i = 0; i < rows_.Size(); ++i) {
        const FilteringAsset& asset = FilteringAssets[i];
        StringBuilder<16> size(allocator_);
        const bool sized = static_cast<bool>(size.TryAppendFormat("{}", asset.sizeKb));
        const FilteringTarget target(asset, sized ? size.View() : StringView{});
        const bool shown = PassesChips(i) && expression_.Matches(target);
        rows_[i]->SetVisibility(shown ? Visibility::HitTestInvisible : Visibility::Collapsed);
        visible += shown ? 1 : 0;
    }

    if (!count_) {
        return;
    }

    auto text = TryFormat(allocator_, "{} of {} assets", visible, FilteringAssetCount);
    auto shaped =
        text ? BindPlainLabel(*count_, shaper_, Text::FromValue(text.Value().View()), SmallFontSize)
             : Result<void>::Failure(text.Error());
    if (!shaped) {
        Log::Warning(LogUiDemo, "The filter result count could not be updated: {Error}",
                     ErrorCodeName(shaped.Error()));
    }
}

usize FilteringSample::VisibleCount() const noexcept {
    usize visible = 0;
    for (const SharedPtr<TextLabel>& row : rows_) {
        visible += row->GetVisibility() != Visibility::Collapsed ? 1 : 0;
    }

    return visible;
}

bool FilteringSample::IsAssetVisible(usize index) const noexcept {
    return index < rows_.Size() && rows_[index]->GetVisibility() != Visibility::Collapsed;
}

SearchBox* FilteringSample::Search() const noexcept {
    return search_.Get();
}

FilterBar* FilteringSample::Bar() const noexcept {
    return bar_.Get();
}

SearchableComboBox* FilteringSample::Combo() const noexcept {
    return combo_.Get();
}

int32 FilteringSample::ComboSelection() const noexcept {
    return comboSelection_;
}

} // namespace rocks::ui::gallery
