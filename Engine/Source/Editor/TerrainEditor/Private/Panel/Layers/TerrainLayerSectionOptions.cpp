// Target Layers 묶음의 차례, 쓰지 않는 layer, 거르기(Docs/Design/Terrain 8.10.5절).
#include "TerrainLayerSection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerList.h"
#include "../../Layers/TerrainPaintLayerEditing.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../TerrainEditorLog.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerListView.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainTools/World/TerrainTargetLayerOrdering.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral OptionsSortTip =
    Loc("TerrainEditor.Layers.Sort.ToolTip", "Define how to sort the displayed layers.");
constexpr TextLiteral OptionsSortHeading = Loc("TerrainEditor.Layers.Sort.By", "Sort By");
constexpr TextLiteral OptionsTypeHeading = Loc("TerrainEditor.Layers.Sort.Type", "Sort Type");
constexpr TextLiteral OptionsAscending = Loc("TerrainEditor.Layers.Sort.Ascending", "Ascending");
constexpr TextLiteral OptionsAscendingTip =
    Loc("TerrainEditor.Layers.Sort.Ascending.ToolTip", "Sort the items in ascending order.");
constexpr TextLiteral OptionsDescending = Loc("TerrainEditor.Layers.Sort.Descending", "Descending");
constexpr TextLiteral OptionsDescendingTip =
    Loc("TerrainEditor.Layers.Sort.Descending.ToolTip", "Sort the items in descending order.");
constexpr TextLiteral OptionsUnusedTip =
    Loc("TerrainEditor.Layers.Unused.ToolTip", "Define whether to display unused layers.");
constexpr TextLiteral OptionsUnusedHeading =
    Loc("TerrainEditor.Layers.Unused.Heading", "Layer Visibility");
constexpr TextLiteral OptionsShowAll = Loc("TerrainEditor.Layers.Unused.Show", "Show all layers");
constexpr TextLiteral OptionsShowAllTip =
    Loc("TerrainEditor.Layers.Unused.Show.ToolTip", "Show every target layer of the terrain.");
constexpr TextLiteral OptionsHideUnused =
    Loc("TerrainEditor.Layers.Unused.Hide", "Hide unused layers");
constexpr TextLiteral OptionsHideUnusedTip =
    Loc("TerrainEditor.Layers.Unused.Hide.ToolTip",
        "Only show the target layers that are painted on the terrain.");
constexpr TextLiteral OptionsFilterHint =
    Loc("TerrainEditor.Layers.Filter", "Filter Target Layers");

struct OptionsOrderText {
    TerrainTargetLayerOrder order;
    TextLiteral name;
    TextLiteral toolTip;
    // 오름차순과 내림차순의 그림이다.
    StringView icon;
    StringView descendingIcon;
};

// TerrainTargetLayerOrder의 차례다.
constexpr OptionsOrderText OptionsOrders[] = {
    {TerrainTargetLayerOrder::Default, Loc("TerrainEditor.Layers.Sort.Default", "Default"),
     Loc("TerrainEditor.Layers.Sort.Default.ToolTip",
         "Sort using the order in which the layers were added."),
     "Terrain/SortDefaultAscending", "Terrain/SortDefaultDescending"},
    {TerrainTargetLayerOrder::Alphabetical,
     Loc("TerrainEditor.Layers.Sort.Alphabetical", "Alphabetical"),
     Loc("TerrainEditor.Layers.Sort.Alphabetical.ToolTip", "Sort using alphabetical order."),
     "Terrain/SortAlphabeticalAscending", "Terrain/SortAlphabeticalDescending"},
    {TerrainTargetLayerOrder::BlendMethod,
     Loc("TerrainEditor.Layers.Sort.BlendMethod", "By Blend Method"),
     Loc("TerrainEditor.Layers.Sort.BlendMethod.ToolTip", "Sort using the blending method."),
     "Terrain/SortBlendMethodAscending", "Terrain/SortBlendMethodDescending"},
    {TerrainTargetLayerOrder::Custom, Loc("TerrainEditor.Layers.Sort.Custom", "Custom"),
     Loc("TerrainEditor.Layers.Sort.Custom.ToolTip",
         "Sort using your own order. Dragging a layer to another place also selects it."),
     "Terrain/SortCustom", "Terrain/SortCustom"}};

constexpr Vec2 OptionsIconSize{16.0f, 16.0f};
constexpr float OptionsCellGap = 4.0f;
constexpr ui::StackSlot OptionsCentered{.alignment = ui::StackAlignment::Center};
constexpr ui::StackSlot OptionsFill{.rule = ui::StackSizeRule::Fill,
                                    .alignment = ui::StackAlignment::Center};

void OptionsShowIcon(const WeakPtr<ui::Frame>& icon, StringView path) noexcept {
    const SharedPtr<ui::Frame> image = icon.Lock();
    if (!image) {
        return;
    }

    auto shown = image->SetStyleBrush(
        ui::StyleBrush::SvgForeground(ui::VectorImageKey::FromPath(path), OptionsIconSize));
    if (!shown) {
        Log::Warning(LogTerrainEditor, "The icon {Icon} could not be shown: {Error}", path,
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace

// --- 칸

TerrainLayerSection::ElementResult TerrainLayerSection::MakeOptions(Allocator& allocator) noexcept {
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto sort = MakeOptionCombo(allocator, Text(OptionsSortTip), &TerrainLayerSection::MakeSortMenu,
                                sortIcon_);
    auto unused = MakeOptionCombo(allocator, Text(OptionsUnusedTip),
                                  &TerrainLayerSection::MakeUnusedMenu, unusedIcon_);
    auto filter = MakeFilterBox(allocator);
    if (!line || !sort || !unused || !filter) {
        return ElementResult::Failure(!line     ? line.Error()
                                      : !sort   ? sort.Error()
                                      : !unused ? unused.Error()
                                                : filter.Error());
    }

    auto made = line.Value()->SetSpacing(OptionsCellGap);
    if (made) {
        made = line.Value()->TryAddSlot(sort.Value(), OptionsCentered);
    }

    if (made) {
        made = line.Value()->TryAddSlot(unused.Value(), OptionsCentered);
    }

    if (made) {
        made = line.Value()->TryAddSlot(filter.Value(), OptionsFill);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    SyncOptions();
    return ElementResult::Success(line.Value());
}

TerrainLayerSection::ElementResult
TerrainLayerSection::MakeOptionCombo(Allocator& allocator, const Text& toolTip, MenuMaker makeMenu,
                                     WeakPtr<ui::Frame>& icon) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    if (!image || !combo) {
        return ElementResult::Failure(!image ? image.Error() : combo.Error());
    }

    image.Value()->SetDesiredSize(OptionsIconSize);
    const WeakPtr<TerrainLayerSection> weak = WeakFromThis();
    auto made =
        combo.Value()->Construct({.content = image.Value(),
                                  .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                                      [weak, makeMenu, raw = combo.Value().Get()]() noexcept {
                                          const SharedPtr<TerrainLayerSection> self = weak.Lock();
                                          return self && self->mode_ != nullptr
                                                     ? (self.Get()->*makeMenu)(*raw)
                                                     : ElementResult::Failure(ErrorCode::NotReady);
                                      })});
    if (made) {
        made = combo.Value()->SetThemeComboStyle(ui::SimpleComboBoxStyleName,
                                                 ui::DefaultSimpleComboBoxStyle);
    }

    if (made) {
        made = ui::SetTextToolTip(*combo.Value(), allocator, commands_->RowUi().shaper, toolTip);
    }

    if (made) {
        made = combo.Value()->BindEnabled(Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<TerrainLayerSection> self = weak.Lock();
            return self && self->HasLayers();
        }));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    icon = image.Value();
    return ElementResult::Success(combo.Value());
}

TerrainLayerSection::ElementResult
TerrainLayerSection::MakeFilterBox(Allocator& allocator) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto box = SharedPtr<ui::SearchBox>::TryMake(allocator, allocator, ui.shaper, ui.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    const WeakPtr<TerrainLayerSection> weak = WeakFromThis();
    auto made = box.Value()->Initialize(
        {.hint = Text(OptionsFilterHint),
         .text = mode_->LayerList().Filter(),
         .fontSize = ui.fontSize,
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([weak](StringView text) noexcept {
                 if (const SharedPtr<TerrainLayerSection> self = weak.Lock()) {
                     self->ChooseFilter(text);
                 }
             })});
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    filter_ = box.Value();
    return ElementResult::Success(box.Value());
}

void TerrainLayerSection::SyncOptions() noexcept {
    const TerrainTargetLayerOrdering& ordering = mode_->LayerList().Ordering();
    const OptionsOrderText& order = OptionsOrders[static_cast<usize>(ordering.order)];
    OptionsShowIcon(sortIcon_, ordering.isDescending ? order.descendingIcon : order.icon);
    OptionsShowIcon(unusedIcon_,
                    ShowsUnused() ? StringView("Common/Visible") : StringView("Common/Hidden"));
    if (const SharedPtr<ui::SearchBox> box = filter_.Lock()) {
        // 자리는 남겨 앞의 두 단추가 움직이지 않는다.
        box->SetVisibility(HasLayers() ? ui::Visibility::Visible : ui::Visibility::Hidden);
    }
}

bool TerrainLayerSection::ShowsUnused() const noexcept {
    bool shows = true;
    auto borrow = mode_->Settings().Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (settings) {
        shows = settings.Value()->showsUnusedLayers;
    } else {
        Log::Error(LogTerrainEditor, "The terrain panel could not read the tool settings: {Error}",
                   ErrorCodeName(settings.Error()));
    }

    return shows;
}

// --- 메뉴

TerrainLayerSection::ElementResult TerrainLayerSection::MakeMenu(
    ui::ComboButton& combo, void (TerrainLayerSection::*fill)(ui::MenuBuilder&) noexcept) noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, combo, commands_->RowUi().shaper, combo);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &combo);
    (this->*fill)(menu);
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

TerrainLayerSection::ElementResult
TerrainLayerSection::MakeSortMenu(ui::ComboButton& combo) noexcept {
    return MakeMenu(combo, &TerrainLayerSection::FillSortMenu);
}

TerrainLayerSection::ElementResult
TerrainLayerSection::MakeUnusedMenu(ui::ComboButton& combo) noexcept {
    return MakeMenu(combo, &TerrainLayerSection::FillUnusedMenu);
}

void TerrainLayerSection::FillSortMenu(ui::MenuBuilder& menu) noexcept {
    const WeakPtr<TerrainLayerSection> weak = WeakFromThis();
    const TerrainTargetLayerOrdering& ordering = mode_->LayerList().Ordering();
    menu.BeginSection(Text(OptionsSortHeading));
    for (const OptionsOrderText& entry : OptionsOrders) {
        menu.AddEntry(
            Text(entry.name),
            {.execute = Delegate<void()>::CreateLambda([weak, order = entry.order]() noexcept {
                 if (const SharedPtr<TerrainLayerSection> self = weak.Lock()) {
                     self->ChooseOrder(order);
                 }
             }),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [isChecked = ordering.order == entry.order]() noexcept { return isChecked; }),
             .check = ui::MenuCheckKind::Radio,
             .toolTip = Text(entry.toolTip)});
    }

    menu.BeginSection(Text(OptionsTypeHeading));
    // 사용자 차례에는 방향이 없다.
    const bool isCustom = ordering.order == TerrainTargetLayerOrder::Custom;
    const bool directions[] = {false, true};
    for (const bool isDescending : directions) {
        menu.AddEntry(
            Text(isDescending ? OptionsDescending : OptionsAscending),
            {.execute = Delegate<void()>::CreateLambda([weak, isDescending]() noexcept {
                 if (const SharedPtr<TerrainLayerSection> self = weak.Lock()) {
                     self->ChooseDirection(isDescending);
                 }
             }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([isCustom]() noexcept { return !isCustom; }),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [isChecked = !isCustom && ordering.isDescending == isDescending]() noexcept {
                     return isChecked;
                 }),
             .check = ui::MenuCheckKind::Radio,
             .toolTip = Text(isDescending ? OptionsDescendingTip : OptionsAscendingTip)});
    }
}

void TerrainLayerSection::FillUnusedMenu(ui::MenuBuilder& menu) noexcept {
    const WeakPtr<TerrainLayerSection> weak = WeakFromThis();
    const bool now = ShowsUnused();
    menu.BeginSection(Text(OptionsUnusedHeading));
    const bool choices[] = {true, false};
    for (const bool shows : choices) {
        menu.AddEntry(Text(shows ? OptionsShowAll : OptionsHideUnused),
                      {.execute = Delegate<void()>::CreateLambda([weak, shows]() noexcept {
                           if (const SharedPtr<TerrainLayerSection> self = weak.Lock()) {
                               self->ChooseUnused(shows);
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [isChecked = now == shows]() noexcept { return isChecked; }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = Text(shows ? OptionsShowAllTip : OptionsHideUnusedTip)});
    }
}

// --- 고르기

void TerrainLayerSection::ChooseOrder(TerrainTargetLayerOrder order) noexcept {
    if (mode_ != nullptr) {
        const TerrainLayerList& layers = mode_->LayerList();
        (void)mode_->PaintLayers().SetOrder(order, layers.Ordering().isDescending, layers.Order());
    }
}

void TerrainLayerSection::ChooseDirection(bool isDescending) noexcept {
    if (mode_ != nullptr) {
        const TerrainLayerList& layers = mode_->LayerList();
        (void)mode_->PaintLayers().SetOrder(layers.Ordering().order, isDescending, layers.Order());
    }
}

void TerrainLayerSection::ChooseUnused(bool shows) noexcept {
    if (mode_ != nullptr) {
        // 실패는 문서가 로그로 남긴다. 문서가 바뀌면 패널이 다시 맞춘다.
        (void)mode_->Settings().SetShowsUnusedLayers(shows);
    }
}

void TerrainLayerSection::ChooseFilter(StringView text) noexcept {
    if (mode_ == nullptr) {
        return;
    }

    if (auto set = mode_->LayerList().SetFilter(text); !set) {
        Log::Error(LogTerrainEditor, "The terrain layers could not be filtered: {Error}",
                   ErrorCodeName(set.Error()));
        return;
    }

    Refresh();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
