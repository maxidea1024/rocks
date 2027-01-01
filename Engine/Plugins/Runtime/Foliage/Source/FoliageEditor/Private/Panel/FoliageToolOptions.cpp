#include "FoliageToolOptions.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/FoliageEditorMode.h"
#include "../Tools/FoliageToolKind.h"
#include "FoliagePanelLink.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr TextLiteral BrushTitle = Loc("Foliage.Brush.Title", "Brush Options");
constexpr TextLiteral BrushSizeName = Loc("Foliage.Brush.Size", "Brush Size");
constexpr TextLiteral BrushSizeToolTip =
    Loc("Foliage.Brush.Size.ToolTip", "The radius of the foliage brush");
constexpr TextLiteral PaintDensityName = Loc("Foliage.Brush.PaintDensity", "Paint Density");
constexpr TextLiteral PaintDensityToolTip =
    Loc("Foliage.Brush.PaintDensity.ToolTip",
        "The density of foliage to paint. This is multiplied by the density of each foliage type.");
constexpr TextLiteral EraseDensityName = Loc("Foliage.Brush.EraseDensity", "Erase Density");
constexpr TextLiteral EraseDensityToolTip =
    Loc("Foliage.Brush.EraseDensity.ToolTip",
        "The density of foliage to leave behind when erasing. 0 removes all foliage.");
constexpr TextLiteral PlacesOneName = Loc("Foliage.Brush.PlacesOne", "Single Instance Mode");
constexpr TextLiteral PlacesOneToolTip =
    Loc("Foliage.Brush.PlacesOne.ToolTip",
        "Place one instance at the pointer for each click. You can also hold I while clicking.");
constexpr TextLiteral PlacementName = Loc("Foliage.Brush.Placement", "Placement Mode");
constexpr TextLiteral PlacementToolTip =
    Loc("Foliage.Brush.Placement.ToolTip",
        "Which of the active foliage types a click places when placing single instances");
constexpr TextLiteral PlacesAllName = Loc("Foliage.Brush.Placement.All", "All Selected");
constexpr TextLiteral PlacesInTurnName =
    Loc("Foliage.Brush.Placement.Cycle", "Cycle Through Selected");

constexpr TextLiteral FiltersTitle = Loc("Foliage.Filters.Title", "Filters");
constexpr TextLiteral TerrainName = Loc("Foliage.Filters.Terrain", "Terrain");
constexpr TextLiteral TerrainToolTip =
    Loc("Foliage.Filters.Terrain.ToolTip", "Allow foliage to be placed on terrain");
constexpr TextLiteral StaticMeshesName = Loc("Foliage.Filters.StaticMeshes", "Static Meshes");
constexpr TextLiteral StaticMeshesToolTip =
    Loc("Foliage.Filters.StaticMeshes.ToolTip", "Allow foliage to be placed on static meshes");
constexpr TextLiteral FoliageName = Loc("Foliage.Filters.Foliage", "Foliage");
constexpr TextLiteral FoliageToolTip =
    Loc("Foliage.Filters.Foliage.ToolTip", "Allow foliage to be placed on other foliage");
constexpr TextLiteral TranslucentName = Loc("Foliage.Filters.Translucent", "Translucent");
constexpr TextLiteral TranslucentToolTip =
    Loc("Foliage.Filters.Translucent.ToolTip",
        "Allow foliage to be placed on meshes with a translucent material");

// 칸을 구분하는 이름이다. 화면의 글은 labelFor가 준다. 차례는 FoliageToolValues::cyclesTypes다.
constexpr StringView PlacementKeys[] = {"All", "Cycle"};

// 작은 붓을 세밀하게 고르게 한다(UE와 같다).
constexpr float BrushSizeSliderExponent = 3.0f;
// 필터 상자 사이의 틈이다(UE와 같다).
constexpr Vec2 FilterGap{6.0f, 5.0f};
constexpr float FilterMargin = 4.0f;
// 폭을 받기 전의 첫 측정에 쓴다.
constexpr float FilterFirstExtent = 300.0f;

ui::Visibility ShownIf(bool isShown) noexcept {
    return isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
}

ui::CheckState CheckOf(bool isChecked) noexcept {
    return isChecked ? ui::CheckState::Checked : ui::CheckState::Unchecked;
}

// 누를 때 하나씩 놓는 설정인지다. 잠시 누른 키(I, Shift)는 보지 않는다.
bool PlacesOneByOne(FoliageToolKind tool, const FoliageToolValues& values) noexcept {
    return tool == FoliageToolKind::Single || (tool == FoliageToolKind::Paint && values.placesOne);
}

// 밖에서 바뀐 값을 보인다. 같으면 치던 글자를 건드리지 않는다.
Result<void> ShowNumber(ui::NumericEntryBox& entry, float value) noexcept {
    const double next = static_cast<double>(value);
    if (const Optional<double> shown = entry.Value(); shown && *shown == next) {
        return Result<void>::Success();
    }

    auto set = entry.SetValue(next);
    return set ? entry.RevertText() : Move(set);
}

} // namespace

FoliageToolOptions::FoliageToolOptions(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                       SharedPtr<FoliagePanelLink> link) noexcept
    : ui::StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      shaper_(Move(shaper)), link_(Move(link)) {
}

Result<void> FoliageToolOptions::Initialize() noexcept {
    if (brush_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto brush = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!brush) {
        return Result<void>::Failure(brush.Error());
    }

    brush_ = Move(brush.Value());
    auto built = BuildBrush();
    if (built) {
        built = BuildPlacing();
    }

    if (built) {
        built = AddArea(BrushTitle, brush_, brushArea_);
    }

    return built ? BuildFilters() : Move(built);
}

// --- 만들기

Result<void> FoliageToolOptions::BuildBrush() noexcept {
    auto built = AddNumber(BrushSizeName, BrushSizeToolTip, &FoliageToolValues::brushSize,
                           brushSize_, brushSizeLine_);
    if (built) {
        built = brushSize_->SetValueRange(static_cast<double>(FoliageToolValues::MinBrushSize),
                                          static_cast<double>(FoliageToolValues::MaxBrushSize));
    }

    if (built) {
        built = brushSize_->SetUnits({.underlying = ui::NumericUnit::Centimeters});
    }

    if (built) {
        built = brushSize_->Spin()->SetSliderExponent(BrushSizeSliderExponent);
    }

    if (built) {
        built = AddNumber(PaintDensityName, PaintDensityToolTip, &FoliageToolValues::paintDensity,
                          paintDensity_, paintDensityLine_);
    }

    if (built) {
        built = AddNumber(EraseDensityName, EraseDensityToolTip, &FoliageToolValues::eraseDensity,
                          eraseDensity_, eraseDensityLine_);
    }

    for (const SharedPtr<ui::NumericEntryBox>* density : {&paintDensity_, &eraseDensity_}) {
        if (built) {
            built = (*density)->SetValueRange(0.0, 1.0);
        }
    }

    return built;
}

Result<void> FoliageToolOptions::AddNumber(const TextLiteral& name, const TextLiteral& toolTip,
                                           float FoliageToolValues::* target,
                                           SharedPtr<ui::NumericEntryBox>& entry,
                                           Element& line) noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto made = SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, clipboard);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    entry = Move(made.Value());
    auto built = entry->Initialize(ui::PropertyGridFontSize, true);
    if (built) {
        built = entry->SetNumericKind(ui::NumericKind::Float);
    }

    if (!built) {
        return built;
    }

    // 끄는 동안에도 붓이 따라온다. 확정할 때도 온다.
    const auto write = [link = link_, target](double value) noexcept {
        if (link->mode != nullptr) {
            FoliageToolValues values = link->mode->Session().Values();
            values.*target = static_cast<float>(value);
            link->mode->SetValues(values);
        }
    };
    entry->SetOnValueChanged(Delegate<void(double)>::CreateLambda(write));
    entry->SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [write](double value, ui::SpinCommitReason) noexcept { write(value); }));
    return AddLine(name, toolTip, entry, line);
}

Result<void> FoliageToolOptions::BuildPlacing() noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!check || !combo) {
        return Result<void>::Failure(!check ? check.Error() : combo.Error());
    }

    placesOne_ = Move(check.Value());
    placesOne_->BindState(Delegate<ui::CheckState()>::CreateLambda([link = link_]() noexcept {
        return CheckOf(link->mode != nullptr && PlacesOneByOne(link->mode->Session().Tool(),
                                                               link->mode->Session().Values()));
    }));
    placesOne_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([link = link_](ui::CheckState state) noexcept {
            FoliageEditorMode* const mode = link->mode;
            if (mode == nullptr) {
                return;
            }

            FoliageToolValues values = mode->Session().Values();
            values.placesOne = state == ui::CheckState::Checked;
            mode->SetValues(values);
            // Single은 이것을 켠 Paint와 같다. 끄면 Paint가 된다(UE와 같다).
            if (!values.placesOne && mode->Session().Tool() == FoliageToolKind::Single) {
                mode->SetTool(FoliageToolKind::Paint);
            }
        }));
    auto built = AddLine(PlacesOneName, PlacesOneToolTip, placesOne_, placesOneLine_);
    if (!built) {
        return built;
    }

    placement_ = Move(combo.Value());
    built = placement_->Initialize(
        {.options = Span<const StringView>(PlacementKeys),
         .selected = 0,
         .fontSize = ui::PropertyGridFontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [link = link_](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 if (link->mode != nullptr && index >= 0 && cause != ui::SelectionCause::Direct) {
                     FoliageToolValues values = link->mode->Session().Values();
                     values.cyclesTypes = index == 1;
                     link->mode->SetValues(values);
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([](usize index) noexcept {
             return Text(index == 1 ? PlacesInTurnName : PlacesAllName);
         })});
    return built ? AddLine(PlacementName, PlacementToolTip, placement_, placementLine_)
                 : Move(built);
}

Result<void> FoliageToolOptions::AddLine(const TextLiteral& name, const TextLiteral& toolTip,
                                         const Element& value, Element& line) noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(name), ui::PropertyGridFontSize);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!label || !row || !box) {
        return Result<void>::Failure(!label ? label.Error() : !row ? row.Error() : box.Error());
    }

    const Vec4 padding = FindMetric(ui::PropertyGridValuePaddingMetric);
    auto built = ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::PropertyGridFontSize);
    if (built) {
        built = row.Value()->TryAddSlot(
            label.Value(), {.rule = ui::StackSizeRule::Fill,
                            .weight = 1.0f - ui::PropertyGridValueColumnRatio,
                            .before = FindMetric(ui::PropertyGridExpanderPaddingMetric) +
                                      FindMetric(ui::PropertyGridNamePaddingMetric),
                            .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(value, {.rule = ui::StackSizeRule::Fill,
                                                .weight = ui::PropertyGridValueColumnRatio,
                                                .before = padding.x,
                                                .after = padding.z,
                                                .crossBefore = padding.y,
                                                .crossAfter = padding.w,
                                                .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = ui::SetTextToolTip(*row.Value(), allocator_, shaper_, Text(toolTip));
    }

    if (built) {
        constexpr float Unlimited = NumericLimits<float>::Max();
        built =
            box.Value()->SetSizeRange({0.0f, ui::PropertyGridRowMinHeight}, {Unlimited, Unlimited});
    }

    if (built) {
        built = box.Value()->TryAddChild(row.Value());
    }

    if (built) {
        built = brush_->TryAddSlot(box.Value(), {});
    }

    if (built) {
        line = box.Value();
    }

    return built;
}

Result<void> FoliageToolOptions::BuildFilters() noexcept {
    auto wrap = SharedPtr<ui::WrapStack>::TryMake(allocator_, allocator_);
    if (!wrap) {
        return Result<void>::Failure(wrap.Error());
    }

    wrap.Value()->SetUseAllottedSize(true);
    auto built = wrap.Value()->SetPreferredExtent(FilterFirstExtent);
    if (built) {
        built = wrap.Value()->SetSpacing(FilterGap);
    }

    const auto add = [&](const TextLiteral& name, const TextLiteral& toolTip,
                         bool FoliageSurfaceFilter::* target) noexcept -> SharedPtr<ui::CheckBox> {
        if (!built) {
            return {};
        }

        auto check = MakeFilter(name, toolTip, target);
        built = check ? wrap.Value()->TryAddSlot(check.Value(), {.shrinksToLine = true})
                      : Result<void>::Failure(check.Error());
        return check ? check.Value() : SharedPtr<ui::CheckBox>{};
    };
    terrainFilter_ = add(TerrainName, TerrainToolTip, &FoliageSurfaceFilter::terrain);
    (void)add(StaticMeshesName, StaticMeshesToolTip, &FoliageSurfaceFilter::staticMeshes);
    (void)add(FoliageName, FoliageToolTip, &FoliageSurfaceFilter::foliage);
    (void)add(TranslucentName, TranslucentToolTip, &FoliageSurfaceFilter::translucent);
    auto body = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (built && !body) {
        built = Result<void>::Failure(body.Error());
    }

    if (built) {
        built = body.Value()->TryAddSlot(
            wrap.Value(), {.before = FilterMargin,
                           .after = FilterMargin,
                           .crossBefore = FindMetric(ui::PropertyGridExpanderPaddingMetric) +
                                          FindMetric(ui::PropertyGridNamePaddingMetric),
                           .crossAfter = FilterMargin});
    }

    return built ? AddArea(FiltersTitle, body.Value(), filterArea_) : Move(built);
}

Result<SharedPtr<ui::CheckBox>>
FoliageToolOptions::MakeFilter(const TextLiteral& name, const TextLiteral& toolTip,
                               bool FoliageSurfaceFilter::* target) noexcept {
    using Made = Result<SharedPtr<ui::CheckBox>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(name), ui::PropertyGridFontSize);
    if (!check || !label) {
        return Made::Failure(!check ? check.Error() : label.Error());
    }

    check.Value()->BindState(
        Delegate<ui::CheckState()>::CreateLambda([link = link_, target]() noexcept {
            return CheckOf(link->mode != nullptr && link->mode->Session().Values().filter.*target);
        }));
    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [link = link_, target](ui::CheckState state) noexcept {
            if (link->mode != nullptr) {
                FoliageToolValues values = link->mode->Session().Values();
                values.filter.*target = state == ui::CheckState::Checked;
                link->mode->SetValues(values);
            }
        }));
    auto built = check.Value()->AddLabel(label.Value());
    if (built) {
        built = ui::SetTextToolTip(*check.Value(), allocator_, shaper_, Text(toolTip));
    }

    return built ? Move(check) : Made::Failure(built.Error());
}

Result<void> FoliageToolOptions::AddArea(const TextLiteral& title, const Element& body,
                                         SharedPtr<ui::ExpandableArea>& area) noexcept {
    auto made = SharedPtr<ui::ExpandableArea>::TryMake(allocator_, allocator_, shaper_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    area = Move(made.Value());
    auto built = area->Initialize({.title = Text(title), .body = body});
    return built ? TryAddSlot(area, {}) : Move(built);
}

// --- 맞추기

Result<void> FoliageToolOptions::Refresh() noexcept {
    const FoliageEditorMode* const mode = link_->mode;
    if (mode == nullptr) {
        return Result<void>::Success();
    }

    const FoliageToolKind tool = mode->Session().Tool();
    const FoliageToolValues& values = mode->Session().Values();
    const bool usesSize = IsFoliageBrushTool(tool);
    const bool usesDensity = tool == FoliageToolKind::Paint || tool == FoliageToolKind::Single ||
                             tool == FoliageToolKind::Erase;
    const bool canPlaceOne = tool == FoliageToolKind::Paint || tool == FoliageToolKind::Single;
    const bool isOneByOne = PlacesOneByOne(tool, values);
    brushArea_->SetVisibility(ShownIf(usesSize));
    brushSizeLine_->SetVisibility(ShownIf(usesSize));
    paintDensityLine_->SetVisibility(ShownIf(usesDensity));
    eraseDensityLine_->SetVisibility(ShownIf(usesDensity));
    placesOneLine_->SetVisibility(ShownIf(canPlaceOne));
    placementLine_->SetVisibility(ShownIf(canPlaceOne));
    brushSize_->SetEnabled(!isOneByOne);
    paintDensity_->SetEnabled(!isOneByOne);
    eraseDensity_->SetEnabled(!isOneByOne);
    placement_->SetEnabled(isOneByOne);

    // Select는 면을 가리지 않고, 지형은 채울 수 없다.
    filterArea_->SetVisibility(ShownIf(tool != FoliageToolKind::Select));
    terrainFilter_->SetVisibility(ShownIf(tool != FoliageToolKind::Fill));

    auto shown = ShowNumber(*brushSize_, values.brushSize);
    if (shown) {
        shown = ShowNumber(*paintDensity_, values.paintDensity);
    }

    if (shown) {
        shown = ShowNumber(*eraseDensity_, values.eraseDensity);
    }

    const int32 placement = values.cyclesTypes ? 1 : 0;
    return shown && placement_->SelectedIndex() != placement ? placement_->Select(placement)
                                                             : Move(shown);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
