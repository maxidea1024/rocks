#include "FoliagePaletteViews.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Mode/FoliageEditorMode.h"
#include "FoliagePaletteCommands.h"
#include "FoliagePaletteEntry.h"
#include "FoliagePaletteRow.h"
#include "FoliagePaletteText.h"
#include "FoliagePaletteTile.h"
#include "FoliagePanelLink.h"
#include "FoliagePanelText.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/AssetKindDesc.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral CheckColumnName = Loc("Foliage.Palette.Column.Check", "Active");
constexpr TextLiteral AllCheckToolTip =
    Loc("Foliage.Palette.Column.CheckToolTip", "Activate or deactivate all foliage types shown");
constexpr TextLiteral NameColumnName = Loc("Foliage.Palette.Column.Name", "Foliage Type");
constexpr TextLiteral CountColumnName = Loc("Foliage.Palette.Column.Count", "Count");
constexpr TextLiteral CountColumnToolTip =
    Loc("Foliage.Palette.Column.CountToolTip", "The number of placed instances in the level");
constexpr TextLiteral SaveColumnName = ui::CommonText::Save;

constexpr float ToggleColumnWidth = 26.0f;
constexpr float NameColumnWeight = 0.7f;
constexpr float CountColumnWeight = 0.3f;

} // namespace

FoliagePaletteViews::FoliagePaletteViews(Allocator& allocator, Args&& args) noexcept
    : ui::Element(allocator), allocator_(allocator), args_(Move(args)),
      rows_(*this, FoliagePaletteRowSource::Shape::Row),
      tileRows_(*this, FoliagePaletteRowSource::Shape::Tile) {
}

FoliagePaletteViews::~FoliagePaletteViews() noexcept {
    if (args_.commands) {
        args_.commands->SetOwner(nullptr, nullptr);
    }

    if (header_) {
        header_->SetOnColumnsChanged({});
        header_->SetOnSort({});
    }

    if (allCheck_) {
        allCheck_->BindState({});
        allCheck_->SetOnChanged({});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

// --- 만들기

Result<void> FoliagePaletteViews::Initialize() noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto built = BuildHeader();
    built = built ? BuildViews() : Move(built);
    built = built ? BuildContextMenu() : Move(built);
    built = built ? MapCommands() : Move(built);
    if (built) {
        args_.commands->SetOwner(this, contextMenu_.Get());
        built = ShowActive();
    }

    return built;
}

Result<void> FoliagePaletteViews::BuildAllCheck() noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    allCheck_ = Move(check.Value());
    allCheck_->BindState(Delegate<ui::CheckState()>::CreateLambda([this]() noexcept {
        usize enabled = 0;
        const Span<const FoliagePaletteItem> items = items_.Shown();
        for (const FoliagePaletteItem& item : items) {
            enabled += item.isEnabled ? 1 : 0;
        }

        return enabled == 0              ? ui::CheckState::Unchecked
               : enabled == items.Size() ? ui::CheckState::Checked
                                         : ui::CheckState::Indeterminate;
    }));
    allCheck_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState state) noexcept {
            SetAllEnabled(state == ui::CheckState::Checked);
        }));
    return ui::SetTextToolTip(*allCheck_, allocator_, Shaper(), Text(AllCheckToolTip));
}

Result<void> FoliagePaletteViews::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, Shaper());
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    header_ = Move(header.Value());
    auto built = BuildAllCheck();
    built = built ? header_->Initialize(ui::NormalFontSize) : Move(built);
    const auto add = [&](const ui::HeaderColumnArgs& column) noexcept {
        if (built) {
            const auto added = header_->AddColumn(column);
            built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    };
    add({.id = "Check",
         .label = Text(CheckColumnName),
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = ToggleColumnWidth,
         .sortable = false,
         .hideable = false,
         .content = allCheck_});
    add({.id = "Name",
         .label = Text(NameColumnName),
         .width = NameColumnWeight,
         .sortMode = ui::ColumnSortMode::Ascending,
         .hideable = false});
    add({.id = "Count",
         .label = Text(CountColumnName),
         .toolTip = Text(CountColumnToolTip),
         .width = CountColumnWeight,
         .sortable = false,
         .hideable = false});
    // 이름이 필요 없는 칸이다. 줄의 단추에 툴팁이 있다.
    add({.id = "Save",
         .toolTip = Text(SaveColumnName),
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = ToggleColumnWidth,
         .sortable = false,
         .hideable = false});
    if (built) {
        header_->SetOnSort(ui::HeaderRow::SortRequest::CreateLambda(
            [this](usize, ui::ColumnSortMode mode) noexcept {
                HandleSort(mode == ui::ColumnSortMode::Descending);
            }));
        header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([this]() noexcept {
            ForEachEntry(
                [](FoliagePaletteEntry& entry) noexcept { entry.InvalidateArrangement(); });
        }));
        built = TryAddChild(header_);
    }

    return built;
}

Result<void> FoliagePaletteViews::BuildViews() noexcept {
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(rows_));
    auto tiles = SharedPtr<ui::TileView>::TryMake(allocator_, allocator_,
                                                  static_cast<ui::TableRowSource&>(tileRows_));
    if (!list || !tiles) {
        return Result<void>::Failure(!list ? list.Error() : tiles.Error());
    }

    auto built = list.Value()->SetRowHeight(FoliagePaletteRow::Height);
    // 스크롤 막대의 칸만큼 머리줄의 오른쪽을 비운다.
    list.Value()->SetHeaderRow(header_);
    // 타일은 바탕을 스스로 칠한다.
    tiles.Value()->SetRowPainting(ui::ListRowPainting::TextColor);
    tiles.Value()->SetWrapHorizontalNavigation(true);
    for (ui::ListView* view :
         {list.Value().Get(), static_cast<ui::ListView*>(tiles.Value().Get())}) {
        view->SetSelectionMode(ui::ListSelectionMode::Multi);
        view->SetSelectOnSpace(true);
        view->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
            [this, view](ui::SelectionCause) noexcept {
                if (tiles_ && view == &Active()) {
                    SyncChosen();
                }
            }));
        view->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda(
            [this](uint64 key) noexcept { HandleDoubleClick(key); }));
    }

    built = built ? TryAddChild(list.Value()) : Move(built);
    built = built ? TryAddChild(tiles.Value()) : Move(built);
    if (built) {
        list_ = Move(list.Value());
        tiles_ = Move(tiles.Value());
    }

    return built;
}

Result<void> FoliagePaletteViews::BuildContextMenu() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &FoliagePaletteViews::MakeContextMenu));
    auto built = TryAddChild(menu.Value());
    if (built) {
        contextMenu_ = Move(menu.Value());
    }

    return built;
}

Result<void> FoliagePaletteViews::MapCommands() noexcept {
    const editor::EditorCommands* const shell = args_.services.commands;
    const ui::CommandSet* const generic =
        shell != nullptr ? shell->FindSet(editor::GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        // 셸 밖이다. 메뉴로는 그대로 뺄 수 있다.
        return Result<void>::Success();
    }

    auto commands =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, shell->Bindings());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    const SharedPtr<FoliagePaletteCommands>& palette = args_.commands;
    auto mapped = commands.Value()->Map(
        editor::GenericDeleteCommand,
        {.execute = Delegate<void()>::CreateWeak(palette, &FoliagePaletteCommands::Remove),
         .canExecute = Delegate<bool()>::CreateWeak(palette, &FoliagePaletteCommands::CanRemove)});
    if (mapped) {
        commandList_ = Move(commands.Value());
    }

    return mapped;
}

Result<SharedPtr<ui::Element>> FoliagePaletteViews::MakeContextMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, Shaper(), *contextMenu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    const ui::KeyChord removeKey =
        commandList_ ? editor::CommandShortcut(*commandList_, editor::GenericDeleteCommand)
                     : ui::KeyChord{};
    if (auto filled = args_.commands->FillMenu(menu, removeKey); !filled) {
        return Made::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

// --- 맞추기

ui::ListView& FoliagePaletteViews::Active() const noexcept {
    return look_.showsList ? *list_ : static_cast<ui::ListView&>(*tiles_);
}

template <class Work>
void FoliagePaletteViews::ForEachEntry(const Work& work) const noexcept {
    if (!tiles_) {
        return;
    }

    const ui::ListView& view = Active();
    for (usize index = 0; index < view.RowCount(); ++index) {
        if (auto* const entry = ui::ElementCast<FoliagePaletteEntry>(view.ChildAt(index));
            entry != nullptr) {
            work(*entry);
        }
    }
}

Result<void> FoliagePaletteViews::Refresh() noexcept {
    FoliageEditorMode* const mode = args_.link->mode;
    if (!tiles_ || mode == nullptr) {
        return Result<void>::Success();
    }

    Array<uint64> before(FoliageAllocator());
    for (const FoliagePaletteItem& item : items_.Shown()) {
        if (auto kept = before.TryPushBack(item.key); !kept) {
            return kept;
        }
    }

    if (auto updated = items_.Update(mode->Session().Types(), args_.services.assets); !updated) {
        return updated;
    }

    const Span<const FoliagePaletteItem> items = items_.Shown();
    bool isSame = before.Size() == items.Size();
    for (usize index = 0; isSame && index < items.Size(); ++index) {
        isSame = before[index] == items[index].key;
    }

    auto shown = ApplyLook(mode->PaletteLook());
    if (!isSame) {
        Active().Refresh();
    } else if (!Active().IsRefreshPending()) {
        ForEachEntry([&](FoliagePaletteEntry& entry) noexcept {
            shown = shown ? entry.Bind(entry.Item()) : Move(shown);
        });
    }

    shown = shown ? ApplyWanted() : Move(shown);
    SyncChosen();
    return shown;
}

Result<void> FoliagePaletteViews::ApplyLook(const FoliagePaletteLook& look) noexcept {
    if (look == look_) {
        return Result<void>::Success();
    }

    const bool isSwitched = look.showsList != look_.showsList;
    // 앞 보기에서 고른 것이다. 모드가 놓은 뒤에도 남아 있는 값이라 먼저 떠 둔다.
    Array<uint64> chosen(FoliageAllocator());
    if (isSwitched) {
        if (auto kept = chosen.TryAppend(Active().SelectedKeys()); !kept) {
            return kept;
        }
    }

    look_ = look;
    hovered_ = 0;
    auto applied = ShowActive();
    if (!isSwitched) {
        return applied;
    }

    ui::ListView& view = Active();
    view.Refresh();
    view.ClearSelection();
    bool isFirst = true;
    for (const uint64 key : chosen) {
        const Optional<uint32> index = rows_.FindRootIndex(key);
        if (!applied || !index) {
            continue;
        }

        applied = view.SetItemSelection(key, true);
        if (applied && isFirst) {
            applied = view.ScrollIndexIntoView(*index);
        }

        isFirst = false;
    }

    return applied;
}

Result<void> FoliagePaletteViews::ShowActive() noexcept {
    const auto shownIf = [](bool isShown) noexcept {
        return isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    };
    header_->SetVisibility(shownIf(look_.showsList));
    list_->SetVisibility(shownIf(look_.showsList));
    tiles_->SetVisibility(shownIf(!look_.showsList));
    const float side = look_.ThumbnailSide() + FoliagePaletteTile::Padding * 2.0f;
    auto sized = tiles_->SetTileWidth(side, false);
    sized = sized ? tiles_->SetRowHeight(side) : Move(sized);
    InvalidateLayout();
    return sized;
}

// --- 고르기

void FoliagePaletteViews::ChooseTypes(Span<const AssetId> types) noexcept {
    wanted_.Clear();
    if (auto kept = wanted_.TryAppend(types); !kept) {
        Log::Warning(LogFoliageEditor, "The foliage types could not be selected: {Error}",
                     ErrorCodeName(kept.Error()));
        return;
    }

    isWaiting_ = true;
    if (args_.link->mode != nullptr) {
        args_.link->mode->RequestUpdate();
    }
}

Result<void> FoliagePaletteViews::ApplyWanted() noexcept {
    if (!isWaiting_) {
        return Result<void>::Success();
    }

    const FoliageToolTypes& known = args_.link->mode->Session().Types();
    for (const AssetId& type : wanted_) {
        if (known.Find(type) == nullptr) {
            // 목록이 아직 따라오지 않았다.
            return Result<void>::Success();
        }
    }

    isWaiting_ = false;
    ui::ListView& view = Active();
    view.ClearSelection();
    auto chosen = Result<void>::Success();
    bool isFirst = true;
    for (const AssetId& type : wanted_) {
        const FoliagePaletteItem* const item = items_.Find(type);
        // 이름으로 걸러 보이지 않는 것은 고르지 않는다.
        if (!chosen || item == nullptr) {
            continue;
        }

        chosen = view.SetItemSelection(item->key, true);
        if (chosen && isFirst) {
            chosen = view.ScrollIndexIntoView(rows_.FindRootIndex(item->key).Value());
        }

        isFirst = false;
    }

    return chosen;
}

void FoliagePaletteViews::SyncChosen() noexcept {
    Array<AssetId> chosen(FoliageAllocator());
    auto collected = Result<void>::Success();
    for (const FoliagePaletteItem& item : items_.Shown()) {
        if (collected && Active().IsSelected(item.key)) {
            collected = chosen.TryPushBack(item.type);
        }
    }

    const Span<const AssetId> before = args_.commands->Chosen();
    bool isSame = collected && before.Size() == chosen.Size();
    for (usize index = 0; isSame && index < chosen.Size(); ++index) {
        isSame = before[index] == chosen[index];
    }

    if (isSame) {
        return;
    }

    if (collected) {
        collected = args_.commands->SetChosen(static_cast<const Array<AssetId>&>(chosen).View());
    }

    if (!collected) {
        Log::Warning(LogFoliageEditor, "The selected foliage types could not be read: {Error}",
                     ErrorCodeName(collected.Error()));
    }

    onChosenChanged_.ExecuteIfBound();
}

// --- 줄과 타일이 하는 일

FoliageItemPicture FoliagePaletteViews::PictureOf(const FoliagePaletteItem& item) const noexcept {
    const editor::AssetKindDesc* const kind =
        args_.services.kinds != nullptr ? args_.services.kinds->Find(FoliageItemClass(item))
                                        : nullptr;
    return kind != nullptr ? FoliageItemPicture{.icon = kind->icon, .tint = kind->tint}
                           : FoliageItemPicture{.icon = LookOf(FoliageToolKind::Paint).icon};
}

void FoliagePaletteViews::SetEnabled(uint64 key, bool isEnabled) noexcept {
    const FoliagePaletteItem* const item = items_.Find(key);
    if (item == nullptr || args_.link->mode == nullptr) {
        return;
    }

    if (Active().IsSelected(key)) {
        args_.commands->SetEnabled(isEnabled);
    } else {
        args_.link->mode->SetTypesEnabled(Span<const AssetId>(&item->type, 1), isEnabled);
    }
}

void FoliagePaletteViews::HandleDoubleClick(uint64 key) noexcept {
    if (const FoliagePaletteItem* const item = items_.Find(key); item != nullptr) {
        SetEnabled(key, !item->isEnabled);
    }
}

void FoliagePaletteViews::SetAllEnabled(bool isEnabled) noexcept {
    Array<AssetId> types(FoliageAllocator());
    for (const FoliagePaletteItem& item : items_.Shown()) {
        if (auto kept = types.TryPushBack(item.type); !kept) {
            Log::Warning(LogFoliageEditor, "The foliage types could not be changed: {Error}",
                         ErrorCodeName(kept.Error()));
            return;
        }
    }

    if (args_.link->mode != nullptr) {
        args_.link->mode->SetTypesEnabled(static_cast<const Array<AssetId>&>(types).View(),
                                          isEnabled);
    }
}

void FoliagePaletteViews::Save(uint64 key) noexcept {
    if (const FoliagePaletteItem* const item = items_.Find(key); item == nullptr) {
        return;
    } else if (Active().IsSelected(key)) {
        args_.commands->Save();
    } else {
        const AssetId type = item->type;
        args_.commands->SaveTypes(Span<const AssetId>(&type, 1));
    }
}

void FoliagePaletteViews::SetHovered(uint64 key, bool isHovered) noexcept {
    const uint64 next = isHovered ? key : (hovered_ == key ? 0 : hovered_);
    if (next != hovered_) {
        hovered_ = next;
        ForEachEntry([](FoliagePaletteEntry& entry) noexcept { entry.SyncHover(); });
    }
}

bool FoliagePaletteViews::ShowsTileCheck(uint64 key) const noexcept {
    return hovered_ != 0 && tiles_ &&
           (hovered_ == key || (tiles_->IsSelected(key) && tiles_->IsSelected(hovered_)));
}

void FoliagePaletteViews::HandleSort(bool isDescending) noexcept {
    items_.SetDescending(isDescending);
    if (auto marked =
            header_->SetSortMode(NameColumn, isDescending ? ui::ColumnSortMode::Descending
                                                          : ui::ColumnSortMode::Ascending);
        !marked) {
        Log::Warning(LogFoliageEditor, "The foliage list could not show its order: {Error}",
                     ErrorCodeName(marked.Error()));
    }

    if (args_.link->mode != nullptr) {
        args_.link->mode->RequestUpdate();
    }
}

// --- 입력과 배치

ui::KeyReply FoliagePaletteViews::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (commandList_ && key.input.type == input::InputEventType::KeyDown &&
        commandList_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply FoliagePaletteViews::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!tiles_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        return {.handled = true};
    }

    // 고르지 않은 줄이면 그것만 고른다. 고른 줄이면 여럿을 그대로 둔다.
    ui::ListView& view = Active();
    uint64 hit = 0;
    ForEachEntry([&](const FoliagePaletteEntry& entry) noexcept {
        if (entry.GetGeometry().Contains(event.position)) {
            hit = entry.Item().key;
        }
    });
    auto opened = Result<void>::Success();
    if (hit != 0 && !view.IsSelected(hit)) {
        view.ClearSelection();
        opened = view.SetItemSelection(hit, true);
    }

    ui::AffineTransform2D inverse;
    if (opened && !args_.commands->Chosen().IsEmpty() && GetGeometry().render.TryInverse(inverse)) {
        opened = contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                      ui::FocusCause::Pointer);
    }

    if (!opened) {
        Log::Warning(LogFoliageEditor, "The foliage palette could not open its menu: {Error}",
                     ErrorCodeName(opened.Error()));
    }

    return {.handled = true};
}

Vec2 FoliagePaletteViews::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> FoliagePaletteViews::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!contextMenu_) {
        return Result<void>::Success();
    }

    // 메뉴의 자리는 열 때 준 점이다.
    auto placed = contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    float top = 0.0f;
    if (placed && look_.showsList) {
        // 칸의 자리는 머리줄을 놓은 뒤에 정해지므로 줄보다 먼저 놓는다.
        top = math::Min(header_->GetDesiredSize().y, geometry.size.y);
        placed = header_->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return placed ? Active().ArrangeIfNeeded(geometry.MakeChild(
                        {geometry.size.x, geometry.size.y - top}, {1, 0, 0, 1, 0, top}, {}, {}))
                  : Move(placed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
