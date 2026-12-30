#include "CurveInfoPanel.h"

#include "../EditorMeshLog.h"
#include "CurveInfoList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace curve_info_panel_file {

namespace {

constexpr TextLiteral AddText = Loc("AnimCurves.Add", "Add Curve");
constexpr TextLiteral AddToolTip = Loc("AnimCurves.AddToolTip", "Add a new curve metadata entry");
constexpr TextLiteral FindText = Loc("AnimCurves.FindReplace", "Find/Replace Curves...");
constexpr TextLiteral FindToolTip =
    Loc("AnimCurves.FindReplaceToolTip", "Find and replace curves across multiple assets");
constexpr TextLiteral SearchHint = Loc("AnimCurves.SearchHint", "Search...");
constexpr TextLiteral FiltersHeading = Loc("AnimCurves.Filter.Heading", "Curve Filters");
constexpr TextLiteral FiltersToolTip =
    Loc("AnimCurves.Filter.ToolTip", "Filter what kind of curves can be displayed.");
constexpr TextLiteral MorphFilterText = Loc("AnimCurves.Filter.MorphTarget", "Morph Target");
constexpr TextLiteral MorphFilterToolTip =
    Loc("AnimCurves.Filter.MorphTargetToolTip", "Show morph target curves");
constexpr TextLiteral MaterialFilterText = Loc("AnimCurves.Filter.Material", "Material");
constexpr TextLiteral MaterialFilterToolTip =
    Loc("AnimCurves.Filter.MaterialToolTip", "Show material curves");

constexpr float PartGap = 4.0f;

void WarnPanel(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The curve filters could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace curve_info_panel_file

using namespace curve_info_panel_file;

CurveInfoPanel::CurveInfoPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

CurveInfoPanel::~CurveInfoPanel() noexcept {
    if (add_) {
        add_->DisconnectMenu();
    }

    if (filter_) {
        filter_->DisconnectMenu();
    }
}

Result<void> CurveInfoPanel::Initialize(Args&& args) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.edits || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = args.shaper;
    state_ = args.state;
    findUses_ = Move(args.findUses);
    const ui::Platform platform = args.platform;
    auto ready = BuildList(Move(args));
    if (ready) {
        ready = BuildAddButton();
    }

    if (ready && findUses_.IsBound()) {
        ready = BuildFindButton();
    }

    if (ready) {
        ready = BuildFilterButton();
    }

    if (ready) {
        ready = BuildSearch(platform);
    }

    return ready ? BuildColumn() : Move(ready);
}

Result<void> CurveInfoPanel::BuildList(Args&& args) noexcept {
    Delegate<void(Name)> findUses;
    if (findUses_.IsBound()) {
        findUses = Delegate<void(Name)>::CreateRaw(this, &CurveInfoPanel::FindUses);
    }

    auto list = SharedPtr<CurveInfoList>::TryMake(
        allocator_, allocator_,
        CurveInfoList::Args{.state = Move(args.state),
                            .edits = Move(args.edits),
                            .commands = args.commands,
                            .shaper = Move(args.shaper),
                            .platform = args.platform,
                            .clearFilters =
                                Delegate<void()>::CreateRaw(this, &CurveInfoPanel::ClearFilters),
                            .findUses = Move(findUses)});
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = Move(list.Value());
    return list_->Initialize();
}

Result<void> CurveInfoPanel::BuildAddButton() noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    add_ = Move(button.Value());
    auto ready =
        add_->Initialize({.kind = ui::ActionButtonKind::Positive,
                          .text = Text(AddText),
                          .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda([this]() noexcept {
                              return list_->MakeAddMenu(SharedPtr<ui::MenuAnchor>(add_));
                          })});
    if (ready) {
        ready = ui::SetTextToolTip(*add_, allocator_, shaper_, Text(AddToolTip));
    }

    if (ready) {
        // 연 칸에 바로 친다.
        add_->SetFocusMenuOnOpen(true);
        ready = add_->BindEnabled(
            Delegate<bool()>::CreateLambda([this]() noexcept { return list_->Edits().CanEdit(); }));
    }

    return ready;
}

Result<void> CurveInfoPanel::BuildFindButton() noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    find_ = Move(button.Value());
    auto ready = find_->Initialize(
        {.text = Text(FindText),
         .onClicked = Delegate<void()>::CreateRaw(this, &CurveInfoPanel::FindSelectedUses)});
    return ready ? ui::SetTextToolTip(*find_, allocator_, shaper_, Text(FindToolTip)) : Move(ready);
}

void CurveInfoPanel::FindUses(Name curve) noexcept {
    if (findUses_.IsBound()) {
        findUses_.Execute(curve);
    }
}

void CurveInfoPanel::FindSelectedUses() noexcept {
    const Span<const Name> selected = state_->Selected();
    FindUses(selected.IsEmpty() ? Name() : selected[0]);
}

Result<void> CurveInfoPanel::BuildFilterButton() noexcept {
    auto button = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!button || !icon) {
        return Result<void>::Failure(!button ? button.Error() : icon.Error());
    }

    filter_ = Move(button.Value());
    filterIcon_ = Move(icon.Value());
    filterIcon_->SetDesiredSize(ui::icons::Icon16);
    filterIcon_->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = filter_->Construct({.content = filterIcon_,
                                     .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                         this, &CurveInfoPanel::MakeFilterMenu)});
    if (ready) {
        ready = filter_->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*filter_, allocator_, shaper_, Text(FiltersToolTip));
    }

    return ready ? SyncFilterButton() : Move(ready);
}

Result<void> CurveInfoPanel::BuildSearch(const ui::Platform& platform) noexcept {
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    search_ = Move(search.Value());
    return search_->Initialize({.hint = Text(SearchHint),
                                .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                    [this](StringView text) noexcept {
                                        WarnPanel(list_->SetSearchText(text), "search");
                                    })});
}

Result<void> CurveInfoPanel::BuildColumn() noexcept {
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto top =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto buttons =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!column || !top || !buttons) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = top.Value()->TryAddSlot(
        filter_, {.before = PartGap, .alignment = ui::StackAlignment::Center});
    if (ready) {
        ready = top.Value()->TryAddSlot(search_, {.rule = ui::StackSizeRule::Fill,
                                                  .before = PartGap,
                                                  .after = PartGap,
                                                  .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = buttons.Value()->TryAddSlot(add_, {.after = PartGap});
    }

    if (ready && find_) {
        ready = buttons.Value()->TryAddSlot(find_, {});
    }

    if (ready) {
        ready =
            column.Value()->TryAddSlot(buttons.Value(), {.before = PartGap,
                                                         .after = PartGap,
                                                         .crossBefore = PartGap,
                                                         .alignment = ui::StackAlignment::Start});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(top.Value(), {.after = PartGap});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(list_, {.rule = ui::StackSizeRule::Fill});
    }

    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

void CurveInfoPanel::Disconnect() noexcept {
    findUses_.Unbind();
    if (list_) {
        list_->Disconnect();
    }
}

// ---- 거르기 ----

Result<void> CurveInfoPanel::SyncFilterButton() noexcept {
    const bool on = list_->IsFlagFiltered(CurveInfoFlag::MorphTarget) ||
                    list_->IsFlagFiltered(CurveInfoFlag::Material);
    return filterIcon_->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Filter, ui::icons::Icon16,
                            on ? ui::ThemeSlot::Primary : ui::ThemeSlot::Foreground));
}

void CurveInfoPanel::ToggleFilter(CurveInfoFlag flag) noexcept {
    list_->SetFlagFilter(flag, !list_->IsFlagFiltered(flag));
    WarnPanel(SyncFilterButton(), "be shown");
}

void CurveInfoPanel::ClearFilters() noexcept {
    list_->ClearFlagFilters();
    auto cleared = search_->SetText({});
    if (cleared) {
        cleared = list_->SetSearchText({});
    }

    if (cleared) {
        cleared = SyncFilterButton();
    }

    WarnPanel(cleared, "be cleared");
}

Result<SharedPtr<ui::Element>> CurveInfoPanel::MakeFilterMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *filter_, shaper_, *filter_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), filter_.Get());
    const auto add = [this, &menu](CurveInfoFlag flag, const TextLiteral& label,
                                   const TextLiteral& toolTip) noexcept {
        menu.AddEntry(Text(label),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, flag]() noexcept { ToggleFilter(flag); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [this, flag]() noexcept { return list_->IsFlagFiltered(flag); }),
                       .check = ui::MenuCheckKind::Check,
                       .toolTip = Text(toolTip)});
    };
    menu.BeginSection(Text(FiltersHeading));
    add(CurveInfoFlag::MorphTarget, MorphFilterText, MorphFilterToolTip);
    add(CurveInfoFlag::Material, MaterialFilterText, MaterialFilterToolTip);
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

// ---- 배치 ----

CurveInfoList* CurveInfoPanel::List() const noexcept {
    return list_.Get();
}

ui::ActionButton* CurveInfoPanel::AddButton() const noexcept {
    return add_.Get();
}

ui::ActionButton* CurveInfoPanel::FindButton() const noexcept {
    return find_.Get();
}

ui::MenuAnchor* CurveInfoPanel::FilterButton() const noexcept {
    return filter_.Get();
}

ui::SearchBox* CurveInfoPanel::Search() const noexcept {
    return search_.Get();
}

Vec2 CurveInfoPanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> CurveInfoPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor
