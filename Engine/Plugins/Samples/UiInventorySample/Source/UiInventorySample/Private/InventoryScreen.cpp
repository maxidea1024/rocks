#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <UiInventorySample/InventoryItemViewModel.generated.h>
#include <UiInventorySample/InventorySampleNames.h>
#include <UiInventorySample/InventoryScreen.generated.h>
#include <UiInventorySample/InventoryScreen.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/WidgetSwitcherWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>

namespace rocks::inventory_sample {

namespace {

constexpr LogCategory LogInventorySample{"InventorySample"};

// 로그에 쓰는 보기 이름이다(목록 Widget 이름과 같다).
StringView ViewName(uint32 view) noexcept {
    return view == InventoryTilesIndex ? InventoryTilesName : InventoryRowsName;
}

} // namespace

InventoryScreen::InventoryScreen(Allocator& allocator) noexcept : ui::Screen(allocator) {
}

Result<void> InventoryScreen::OnInitializeTree(ObjectRegistry& objects) noexcept {
    objects_ = &objects;
    SetDisplayBackInActionBar(true);
    if (auto mapped =
            SetInputMapping(AssetId{InventoryInputContextId}, InventoryInputContextPriority);
        !mapped) {
        return mapped;
    }

    if (const ObjectHandle list = ListOf(ActiveView()); list != ObjectHandle{}) {
        if (auto target = SetFocusTarget(objects, list); !target) {
            return target;
        }
    }

    return ui::Screen::OnInitializeTree(objects);
}

void InventoryScreen::OnInitialized() noexcept {
    ui::Screen::OnInitialized();
    // 동작 표시줄에 보이는 두 동작이다(이름은 액션 설명 — UE FBindUIActionArgs 기본).
    if (auto bound =
            BindAction(InventoryUseActionId,
                       Delegate<bool()>::CreateLambda([this]() noexcept { return UseSelected(); }));
        !bound) {
        Log::Error(LogInventorySample, "Could not bind the use action ({Error})", bound.Error());
    }

    if (auto bound =
            BindAction(InventoryViewActionId,
                       Delegate<bool()>::CreateLambda([this]() noexcept { return ToggleView(); }));
        !bound) {
        Log::Error(LogInventorySample, "Could not bind the view action ({Error})", bound.Error());
    }
}

void InventoryScreen::OnActivated() noexcept {
    ui::Screen::OnActivated();
    SelectFirstItem();
    Log::Info(LogInventorySample, "Inventory opened (view {View})", ViewName(ActiveView()));
}

void InventoryScreen::OnDeactivated() noexcept {
    ui::Screen::OnDeactivated();
    LogEntries(ActiveView());
    Log::Info(LogInventorySample, "Inventory closed");
}

void InventoryScreen::LogEntries(uint32 view) const noexcept {
    const ObjectHandle handle = ListOf(view);
    if (handle == ObjectHandle{}) {
        return;
    }

    Array<ObjectHandle> entries(objects_->ObjectAllocator());
    auto list = objects_->Resolve<ui::ListViewWidget>(objects_->OwnerAccess(), handle);
    auto read = list ? list.Value().Get().Value()->DisplayedEntryWidgets(entries)
                     : Result<void>::Failure(list.Error());
    if (!read) {
        Log::Error(LogInventorySample, "The entries of {View} could not be read ({Error})",
                   ViewName(view), read.Error());
        return;
    }

    Log::Info(LogInventorySample, "{View} uses {Entries} entries for {Items} items", ViewName(view),
              entries.Size(), list.Value().Get().Value()->Items().Size());
}

void InventoryScreen::SelectFirstItem() noexcept {
    const ObjectHandle handle = ListOf(ActiveView());
    if (handle == ObjectHandle{}) {
        return;
    }

    auto list = objects_->ResolveForWrite<ui::ListViewWidget>(objects_->OwnerAccess(), handle);
    if (!list) {
        Log::Error(LogInventorySample, "The inventory list could not be written ({Error})",
                   list.Error());
        return;
    }

    ui::ListViewWidget& value = *list.Value().Get().Value();
    if (value.Items().IsEmpty() || value.FindItem(value.SelectedItem())) {
        return;
    }

    if (auto picked = value.SetSelectedItem(value.Items()[0]); !picked) {
        Log::Warning(LogInventorySample, "The first item was not selected ({Error})",
                     picked.Error());
    }
}

ObjectHandle InventoryScreen::FindNamed(StringView name) const noexcept {
    if (objects_ == nullptr) {
        return {};
    }

    auto tree = objects_->Resolve<ui::WidgetTree>(objects_->OwnerAccess(), Tree());
    if (!tree) {
        return {};
    }

    auto found = tree.Value().Get().Value()->FindWidget(*objects_, name);
    return found ? found.Value() : ObjectHandle{};
}

ObjectHandle InventoryScreen::ListOf(uint32 view) const noexcept {
    return FindNamed(view == InventoryRowsIndex ? InventoryRowsName : InventoryTilesName);
}

uint32 InventoryScreen::ActiveView() const noexcept {
    const ObjectHandle views = FindNamed(InventoryViewsName);
    if (views == ObjectHandle{}) {
        return InventoryTilesIndex;
    }

    auto switcher = objects_->Resolve<ui::WidgetSwitcherWidget>(objects_->OwnerAccess(), views);
    return switcher ? switcher.Value().Get().Value()->ActiveIndex() : InventoryTilesIndex;
}

bool InventoryScreen::UseSelected() noexcept {
    const uint32 view = ActiveView();
    const ObjectHandle listHandle = ListOf(view);
    if (listHandle == ObjectHandle{}) {
        Log::Error(LogInventorySample, "The inventory screen has no list for view {View}", view);
        return false;
    }

    const ObjectAccessContext access = objects_->OwnerAccess();
    ObjectHandle selected{};
    uint32 index = 0;
    {
        auto list = objects_->Resolve<ui::ListViewWidget>(access, listHandle);
        if (!list) {
            Log::Error(LogInventorySample, "The inventory list could not be read ({Error})",
                       list.Error());
            return false;
        }

        // 배열에서 빠진 항목을 고른 상태는 고른 것이 없는 것과 같다(다음 새로 고침이 지운다).
        const ui::ListViewWidget& value = *list.Value().Get().Value();
        if (const Optional<uint32> found = value.FindItem(value.SelectedItem()); found) {
            selected = value.SelectedItem();
            index = *found;
        }
    }

    if (selected == ObjectHandle{}) {
        Log::Info(LogInventorySample, "No item is selected to use");
        return true;
    }

    auto item = objects_->ResolveForWrite<InventoryItemViewModel>(access, selected);
    if (!item) {
        Log::Error(LogInventorySample, "Item {Index} is not an inventory item ({Error})", index,
                   item.Error());
        return false;
    }

    InventoryItemViewModel& value = *item.Value().Get().Value();
    const int32 before = value.Quantity();
    auto used = value.Use();
    if (!used) {
        Log::Error(LogInventorySample, "Item {Index} could not be used ({Error})", index,
                   used.Error());
        return false;
    }

    if (!used.Value()) {
        Log::Info(LogInventorySample, "Item {Index} has no quantity left to use", index);
        return true;
    }

    Log::Info(LogInventorySample, "Used item {Index}: quantity {Before} -> {After}", index, before,
              value.Quantity());
    return true;
}

bool InventoryScreen::ToggleView() noexcept {
    const ObjectHandle views = FindNamed(InventoryViewsName);
    if (views == ObjectHandle{}) {
        Log::Error(LogInventorySample, "The inventory screen has no view switcher '{Name}'",
                   InventoryViewsName);
        return false;
    }

    const uint32 from = ActiveView();
    const uint32 to = from == InventoryTilesIndex ? InventoryRowsIndex : InventoryTilesIndex;
    const ObjectHandle fromList = ListOf(from);
    const ObjectHandle toList = ListOf(to);
    if (fromList == ObjectHandle{} || toList == ObjectHandle{}) {
        Log::Error(LogInventorySample, "The inventory screen is missing a list view");
        return false;
    }

    LogEntries(from);
    const ObjectAccessContext access = objects_->OwnerAccess();
    ObjectHandle selected{};
    if (auto list = objects_->Resolve<ui::ListViewWidget>(access, fromList); list) {
        selected = list.Value().Get().Value()->SelectedItem();
    }

    {
        auto switcher = objects_->ResolveForWrite<ui::WidgetSwitcherWidget>(access, views);
        if (!switcher) {
            Log::Error(LogInventorySample, "The view switcher could not be written ({Error})",
                       switcher.Error());
            return false;
        }

        if (auto set = switcher.Value().Get().Value()->SetActiveIndex(to); !set) {
            Log::Error(LogInventorySample, "The view could not be switched ({Error})", set.Error());
            return false;
        }
    }

    if (auto target = SetFocusTarget(*objects_, toList); !target) {
        Log::Warning(LogInventorySample, "The focus target was not changed ({Error})",
                     target.Error());
    }

    MoveFocusTo(toList, selected);
    Log::Info(LogInventorySample, "Inventory view {View}", ViewName(to));
    return true;
}

void InventoryScreen::MoveFocusTo(ObjectHandle toList, ObjectHandle selected) noexcept {
    ui::ScreenContainer* const container = Container();
    const uint32 user = container != nullptr ? container->UserId() : 0;
    {
        auto list = objects_->ResolveForWrite<ui::ListViewWidget>(objects_->OwnerAccess(), toList);
        if (!list) {
            Log::Error(LogInventorySample, "The new view could not be written ({Error})",
                       list.Error());
            return;
        }

        ui::ListViewWidget& value = *list.Value().Get().Value();
        if (!value.Items().IsEmpty()) {
            // 고른 항목을 새 목록에서도 고르고 그 행으로 navigation한다(UE NavigateToItem — 초점이
            // 따른다). 고른 것이 없으면 첫 행이다(숨은 목록에 초점이 남지 않게).
            const Optional<uint32> index = value.FindItem(selected);
            if (index) {
                if (auto picked = value.SetSelectedItem(selected); !picked) {
                    Log::Warning(LogInventorySample, "The selection was not carried over ({Error})",
                                 picked.Error());
                }
            }

            if (auto moved = value.NavigateToIndex(index ? *index : 0, user); !moved) {
                Log::Warning(LogInventorySample, "The new view could not take focus ({Error})",
                             moved.Error());
            }

            return;
        }
    }

    // 빈 목록에는 갈 행이 없다. 화면의 초점 대상으로 되돌린다.
    if (container != nullptr) {
        (void)container->FocusDesiredTarget();
    }
}

} // namespace rocks::inventory_sample
