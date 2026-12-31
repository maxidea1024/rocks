#include "FoliagePaletteCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Mode/FoliageEditText.h"
#include "../Mode/FoliageEditorMode.h"
#include "FoliageAssetPicker.h"
#include "FoliagePanelLink.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks {

namespace {

constexpr TextLiteral TypeHeading = Loc("Foliage.Palette.Menu.Type", "Foliage Type");
constexpr TextLiteral SaveMenuToolTip =
    Loc("Foliage.Palette.Menu.SaveToolTip", "Save the selected foliage types");
constexpr TextLiteral ActivateName = Loc("Foliage.Palette.Menu.Activate", "Activate");
constexpr TextLiteral ActivateToolTip =
    Loc("Foliage.Palette.Menu.ActivateToolTip",
        "Activate the selected foliage types. The brush uses only active types.");
constexpr TextLiteral DeactivateName = Loc("Foliage.Palette.Menu.Deactivate", "Deactivate");
constexpr TextLiteral DeactivateToolTip =
    Loc("Foliage.Palette.Menu.DeactivateToolTip",
        "Deactivate the selected foliage types. The brush uses only active types.");
constexpr TextLiteral RemoveTypeName = Loc("Foliage.Palette.Menu.Remove", "Remove");
constexpr TextLiteral RemoveTypeToolTip =
    Loc("Foliage.Palette.Menu.RemoveToolTip",
        "Remove the selected foliage types and all of their instances from the level");
constexpr TextLiteral ReplaceName = Loc("Foliage.Palette.Menu.Replace", "Replace With");
constexpr TextLiteral ReplaceToolTip =
    Loc("Foliage.Palette.Menu.ReplaceToolTip",
        "Replace the selected foliage types and all of their instances with another foliage type");
constexpr TextLiteral ShowName = Loc("Foliage.Palette.Menu.Show", "Show in Asset Browser");
constexpr TextLiteral ShowToolTip =
    Loc("Foliage.Palette.Menu.ShowToolTip", "Show the selected foliage types in the Asset Browser");
constexpr TextLiteral IncludeName = Loc("Foliage.Palette.Menu.Include", "Include Actors");
constexpr TextLiteral IncludeToolTip =
    Loc("Foliage.Palette.Menu.IncludeToolTip",
        "Turn all actors of the same class in the level into foliage");
constexpr TextLiteral ExcludeName = Loc("Foliage.Palette.Menu.Exclude", "Exclude Actors");
constexpr TextLiteral ExcludeToolTip =
    Loc("Foliage.Palette.Menu.ExcludeToolTip",
        "Turn all instances of the selected foliage types into regular actors");
constexpr TextLiteral UpdateName =
    Loc("Foliage.Palette.Menu.UpdateActors", "Update Foliage Actors");
constexpr TextLiteral UpdateToolTip =
    Loc("Foliage.Palette.Menu.UpdateActorsToolTip",
        "Recreate the placed actors that no longer match their foliage type");

constexpr TextLiteral MenuSelectionHeading = Loc("Foliage.Palette.Menu.Selection", "Selection");
constexpr TextLiteral SelectAllName = Loc("Foliage.Palette.Menu.SelectAll", "Select All Instances");
constexpr TextLiteral SelectAllToolTip =
    Loc("Foliage.Palette.Menu.SelectAllToolTip",
        "Add all instances of the selected foliage types to the selection");
constexpr TextLiteral DeselectAllName =
    Loc("Foliage.Palette.Menu.DeselectAll", "Deselect All Instances");
constexpr TextLiteral DeselectAllToolTip =
    Loc("Foliage.Palette.Menu.DeselectAllToolTip",
        "Remove all instances of the selected foliage types from the selection");
constexpr TextLiteral SelectInvalidName =
    Loc("Foliage.Palette.Menu.SelectInvalid", "Select Invalid Instances");
constexpr TextLiteral SelectInvalidToolTip =
    Loc("Foliage.Palette.Menu.SelectInvalidToolTip",
        "Add the instances of the selected foliage types that are not on a valid surface to the "
        "selection");

Delegate<bool()> AllowsItem(bool isAllowed) noexcept {
    return Delegate<bool()>::CreateLambda([isAllowed]() noexcept { return isAllowed; });
}

} // namespace

FoliagePaletteCommands::FoliagePaletteCommands(Allocator& allocator,
                                               const FoliagePaletteServices& services,
                                               SharedPtr<FoliagePanelLink> link) noexcept
    : allocator_(allocator), services_(services), link_(Move(link)) {
}

FoliageEditorMode* FoliagePaletteCommands::Mode() const noexcept {
    return link_->mode;
}

bool FoliagePaletteCommands::CanEditLevel() const noexcept {
    return Mode() != nullptr && Mode()->CanUse(FoliageToolKind::Paint);
}

Result<void> FoliagePaletteCommands::SetChosen(Span<const AssetId> types) noexcept {
    chosen_.Clear();
    return chosen_.TryAppend(types);
}

bool FoliagePaletteCommands::IsChosen(const AssetId& type) const noexcept {
    for (const AssetId& each : chosen_) {
        if (each == type) {
            return true;
        }
    }

    return false;
}

template <class Test>
bool FoliagePaletteCommands::AnyChosen(const Test& test) const noexcept {
    for (const AssetId& type : chosen_) {
        const FoliageToolType* const entry =
            Mode() != nullptr ? Mode()->Session().Types().Find(type) : nullptr;
        if (entry != nullptr && test(*entry)) {
            return true;
        }
    }

    return false;
}

template <class Work>
void FoliagePaletteCommands::Run(const Work& work) noexcept {
    FoliageEditorMode* const mode = Mode();
    if (mode == nullptr || chosen_.IsEmpty()) {
        return;
    }

    mode->Session().EndPress();
    work(mode->Session().Palette());
    mode->RequestUpdate();
}

// --- 저장과 켜기

bool FoliagePaletteCommands::CanSave() const noexcept {
    if (services_.saving == nullptr || services_.assets == nullptr || !services_.assets->IsOpen()) {
        return false;
    }

    for (const AssetId& type : chosen_) {
        const EditorPackageInfo* const package = services_.assets->Packages().Find(type);
        if (package != nullptr && package->dirty) {
            return true;
        }
    }

    return false;
}

void FoliagePaletteCommands::Save() noexcept {
    if (CanSave()) {
        SaveTypes(Chosen());
    }
}

void FoliagePaletteCommands::SaveTypes(Span<const AssetId> types) noexcept {
    if (services_.saving == nullptr) {
        return;
    }

    // 실패는 이 안에서 창으로 알린다.
    (void)services_.saving->SaveAssets(types);
    if (Mode() != nullptr) {
        Mode()->RequestUpdate();
    }
}

void FoliagePaletteCommands::SetEnabled(bool isEnabled) noexcept {
    if (Mode() != nullptr) {
        Mode()->SetTypesEnabled(Chosen(), isEnabled);
    }
}

// --- 빼기와 바꾸기

bool FoliagePaletteCommands::CanRemove() const noexcept {
    return CanEditLevel() && !chosen_.IsEmpty();
}

void FoliagePaletteCommands::Remove() noexcept {
    if (!CanRemove()) {
        return;
    }

    removing_.Clear();
    if (auto kept = removing_.TryAppend(Chosen()); !kept) {
        Log::Warning(LogFoliageEditor, "The foliage types could not be removed: {Error}",
                     ErrorCodeName(kept.Error()));
        return;
    }

    usize placed = 0;
    for (const AssetId& type : removing_) {
        const FoliageToolType* const entry = Mode()->Session().Types().Find(type);
        placed += entry != nullptr ? entry->placed : 0;
    }

    if (placed == 0) {
        RemovePending();
    } else if (owner_ != nullptr) {
        Mode()->Ask(
            *owner_, FoliageRemoveQuestion(placed),
            Delegate<void()>::CreateWeak(SharedFromThis(), &FoliagePaletteCommands::RemovePending));
    }
}

void FoliagePaletteCommands::RemovePending() noexcept {
    // 묻는 사이에 Tryout이 시작했으면 버린다.
    if (CanEditLevel()) {
        Mode()->Session().EndPress();
        Mode()->Session().Palette().Remove(static_cast<const Array<AssetId>&>(removing_).View());
        Mode()->RequestUpdate();
    }

    removing_.Clear();
}

Result<void> FoliagePaletteCommands::FillReplace(ui::MenuBuilder& menu) noexcept {
    if (services_.browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const TypeId types[] = {ObjectTypeIdOf<FoliageTypeStaticMesh>(),
                            ObjectTypeIdOf<FoliageTypeActor>()};
    const WeakPtr<FoliagePaletteCommands> weak = WeakFromThis();
    return AddFoliageAssetPicker(
        menu, allocator_, *services_.browsing, types,
        editor::AssetPickerFilter::CreateLambda([weak](AssetId type) noexcept {
            const SharedPtr<FoliagePaletteCommands> self = weak.Lock();
            return self && !self->IsChosen(type);
        }),
        Delegate<void(AssetId)>::CreateLambda([weak](AssetId type) noexcept {
            if (const SharedPtr<FoliagePaletteCommands> self = weak.Lock()) {
                self->ReplaceWith(type);
            }
        }));
}

void FoliagePaletteCommands::ReplaceWith(const AssetId& type) noexcept {
    if (menu_ != nullptr) {
        menu_->Close();
    }

    if (!CanEditLevel()) {
        return;
    }

    SoftObjectRef<FoliageType> to(FoliageAllocator());
    if (auto kept = to.TryAssign(type, StringView()); !kept) {
        Log::Warning(LogFoliageEditor, "The foliage types could not be replaced: {Error}",
                     ErrorCodeName(kept.Error()));
        return;
    }

    Run([&](FoliagePaletteActions& actions) noexcept { actions.Replace(Chosen(), to); });
}

bool FoliagePaletteCommands::CanShowInBrowser() const noexcept {
    return services_.browsing != nullptr && !chosen_.IsEmpty();
}

void FoliagePaletteCommands::ShowInBrowser() noexcept {
    if (!CanShowInBrowser()) {
        return;
    }

    if (auto shown = services_.browsing->ShowAssets(Chosen()); !shown) {
        Log::Warning(LogFoliageEditor,
                     "The foliage types could not be shown in the Asset Browser: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

// --- 액터 타입과 고르기

bool FoliagePaletteCommands::CanEditActors() const noexcept {
    return CanEditLevel() &&
           AnyChosen([](const FoliageToolType& type) noexcept { return type.isActor; });
}

void FoliagePaletteCommands::UpdateStaleActors() noexcept {
    if (!CanEditLevel()) {
        return;
    }

    const FoliageToolTypes& types = Mode()->Session().Types();
    Array<AssetId> stale(FoliageAllocator());
    for (usize index = 0; index < types.Count(); ++index) {
        const FoliageToolType& type = types.At(index);
        if (type.staleActors == 0) {
            continue;
        }

        if (auto kept = stale.TryPushBack(type.type.asset); !kept) {
            Log::Warning(LogFoliageEditor, "The foliage actors could not be updated: {Error}",
                         ErrorCodeName(kept.Error()));
            return;
        }
    }

    Mode()->Session().EndPress();
    Mode()->Session().Palette().UpdateActors(static_cast<const Array<AssetId>&>(stale).View());
    Mode()->RequestUpdate();
}

bool FoliagePaletteCommands::CanSelectInstances() const noexcept {
    return Mode() != nullptr && IsFoliageSelectionTool(Mode()->Session().Tool()) &&
           Mode()->CanUse(FoliageToolKind::Select) && !chosen_.IsEmpty();
}

void FoliagePaletteCommands::SelectInstances(bool isSelected) noexcept {
    if (CanSelectInstances()) {
        Run([&](FoliagePaletteActions& actions) noexcept {
            actions.SelectInstances(Chosen(), isSelected);
        });
    }
}

void FoliagePaletteCommands::SelectInvalid() noexcept {
    if (CanSelectInstances()) {
        Mode()->Session().EndPress();
        Mode()->Session().Actions().FindInvalid(Chosen());
        Mode()->RequestUpdate();
    }
}

// --- 메뉴

Result<void> FoliagePaletteCommands::FillMenu(ui::MenuBuilder& menu,
                                              ui::KeyChord removeKey) noexcept {
    menu.BeginSection(Text(TypeHeading));
    AddTypeItems(menu, removeKey);
    AddActorItems(menu);
    menu.BeginSection(Text(MenuSelectionHeading));
    AddSelectionItems(menu);
    return Result<void>::Success();
}

void FoliagePaletteCommands::AddTypeItems(ui::MenuBuilder& menu, ui::KeyChord removeKey) noexcept {
    const SharedPtr<FoliagePaletteCommands> self = SharedFromThis();
    using This = FoliagePaletteCommands;
    menu.AddEntry(Text(ui::CommonText::Save),
                  {.execute = Delegate<void()>::CreateWeak(self, &This::Save),
                   .canExecute = Delegate<bool()>::CreateWeak(self, &This::CanSave),
                   .icon = ui::icons::Save,
                   .toolTip = Text(SaveMenuToolTip)});
    const auto addEnabling = [&](const TextLiteral& name, const TextLiteral& toolTip,
                                 bool isEnabled) noexcept {
        if (AnyChosen([isEnabled](const FoliageToolType& type) noexcept {
                return type.isEnabled != isEnabled;
            })) {
            menu.AddEntry(Text(name),
                          {.execute = Delegate<void()>::CreateWeakLambda(
                               self, [this, isEnabled]() noexcept { SetEnabled(isEnabled); }),
                           .toolTip = Text(toolTip)});
        }
    };
    addEnabling(ActivateName, ActivateToolTip, true);
    addEnabling(DeactivateName, DeactivateToolTip, false);
    menu.AddEntry(Text(RemoveTypeName),
                  {.execute = Delegate<void()>::CreateWeak(self, &This::Remove),
                   .canExecute = Delegate<bool()>::CreateWeak(self, &This::CanRemove),
                   .icon = ui::icons::Delete,
                   .toolTip = Text(RemoveTypeToolTip)},
                  removeKey);
    menu.AddSubMenu(
        Text(ReplaceName),
        ui::MenuFill::CreateLambda([weak = WeakFromThis()](ui::MenuBuilder& sub) noexcept {
            const SharedPtr<FoliagePaletteCommands> commands = weak.Lock();
            return commands ? commands->FillReplace(sub) : Result<void>::Success();
        }),
        {.canExecute = AllowsItem(CanRemove() && services_.browsing != nullptr &&
                                  services_.browsing->CanMakeAssetPicker()),
         .toolTip = Text(ReplaceToolTip)});
    menu.AddEntry(Text(ShowName),
                  {.execute = Delegate<void()>::CreateWeak(self, &This::ShowInBrowser),
                   .canExecute = Delegate<bool()>::CreateWeak(self, &This::CanShowInBrowser),
                   .icon = ui::icons::BrowseContent,
                   .toolTip = Text(ShowToolTip)});
}

void FoliagePaletteCommands::AddActorItems(ui::MenuBuilder& menu) noexcept {
    if (!AnyChosen([](const FoliageToolType& type) noexcept { return type.isActor; })) {
        return;
    }

    const SharedPtr<FoliagePaletteCommands> self = SharedFromThis();
    using This = FoliagePaletteCommands;
    const auto add = [&](const TextLiteral& name, const TextLiteral& toolTip,
                         void (FoliagePaletteActions::*work)(Span<const AssetId>) noexcept) {
        menu.AddEntry(Text(name),
                      {.execute = Delegate<void()>::CreateWeakLambda(
                           self,
                           [this, work]() noexcept {
                               Run([&](FoliagePaletteActions& actions) noexcept {
                                   (actions.*work)(Chosen());
                               });
                           }),
                       .canExecute = Delegate<bool()>::CreateWeak(self, &This::CanEditActors),
                       .toolTip = Text(toolTip)});
    };
    menu.AddSeparator();
    add(IncludeName, IncludeToolTip, &FoliagePaletteActions::IncludeActors);
    add(ExcludeName, ExcludeToolTip, &FoliagePaletteActions::ExcludeActors);
    if (AnyChosen([](const FoliageToolType& type) noexcept { return type.staleActors > 0; })) {
        add(UpdateName, UpdateToolTip, &FoliagePaletteActions::UpdateActors);
    }
}

void FoliagePaletteCommands::AddSelectionItems(ui::MenuBuilder& menu) noexcept {
    const SharedPtr<FoliagePaletteCommands> self = SharedFromThis();
    using This = FoliagePaletteCommands;
    const auto add = [&](const TextLiteral& name, const TextLiteral& toolTip,
                         Delegate<void()>&& execute) noexcept {
        menu.AddEntry(Text(name),
                      {.execute = Move(execute),
                       .canExecute = Delegate<bool()>::CreateWeak(self, &This::CanSelectInstances),
                       .toolTip = Text(toolTip)});
    };
    add(SelectAllName, SelectAllToolTip,
        Delegate<void()>::CreateWeakLambda(self, [this]() noexcept { SelectInstances(true); }));
    add(DeselectAllName, DeselectAllToolTip,
        Delegate<void()>::CreateWeakLambda(self, [this]() noexcept { SelectInstances(false); }));
    add(SelectInvalidName, SelectInvalidToolTip,
        Delegate<void()>::CreateWeak(self, &This::SelectInvalid));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
