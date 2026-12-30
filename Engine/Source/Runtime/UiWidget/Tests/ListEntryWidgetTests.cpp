#include "WarningCapture.h"

#include <Core/Memory/SystemAllocator.h>
#include <Input/InputEvent.h>
#include <TestSupport/Test.h>
#include <UiFramework/Lists/ListView.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Lists/TileViewWidget.generated.h>
#include <UiWidget/Lists/TreeViewWidget.generated.h>
#include <UiWidgetTestFixtures/ListEntryFixtureWidget.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureItem.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>

namespace rocks::ui {

using ui_widget_fixture::ListEntryFixtureWidget;
using ui_widget_fixture::ViewModelFixtureItem;

namespace {

constexpr float EntryRowHeight = 10;
constexpr float EntryAreaWidth = 100;
// 다섯 줄이 보인다.
constexpr float EntryAreaHeight = 50;
constexpr uint32 EntryManyItems = 10000;
constexpr uint32 EntryFewItems = 20;
// 알림 숫자(ListEntryFixtureWidget): 항목 설정 1, 선택 2, 반납 4.
constexpr int64 EntryItemSetMark = 1;
constexpr int64 EntrySelectedMark = 2;
constexpr int64 EntryReleasedMark = 4;
constexpr int64 EntryDigit = 10;

// 엔트리 목록 하나를 Application에 붙이는 재료다. 항목은 SpacerWidget 객체다.
struct EntryListBench {
    EntryListBench() noexcept : types(allocator), registration(types, allocator), app(allocator) {
    }

    bool Build(uint32 seed) noexcept {
        if (!RegisterWidgetTypes(registration) ||
            !generated::UiWidgetTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x554957, seed});
        if (!made) {
            return false;
        }

        objects = Move(made.Value());
        return true;
    }

    // type 목록 Widget을 만들고 엔트리 클래스(entryClass가 비면 정하지 않는다)와 줄 높이를 준다.
    template <class ListType>
    ObjectHandle MakeList(ClassRef<UserWidget> entryClass) noexcept {
        const auto access = objects->OwnerAccess();
        auto created = objects->NewObject<ListType>(access, GeneratedType<ListType>::Id());
        if (!created) {
            return {};
        }

        auto list = objects->ResolveForWrite<ListType>(access, created.Value().Handle());
        if (!list || !list.Value().Get().Value()->SetRowHeight(EntryRowHeight)) {
            return {};
        }

        if (entryClass.Id() != TypeId{} &&
            !list.Value().Get().Value()->SetEntryWidgetClass(entryClass)) {
            return {};
        }

        auto pinned = objects->TryPin<Object>(access, created.Value().Handle());
        if (!pinned || !roots.TryPushBack(Move(pinned.Value()))) {
            return {};
        }

        return roots.Last().Handle();
    }

    // count개 항목을 list에 더한다.
    bool AddItems(ObjectHandle list, uint32 count) noexcept {
        const auto access = objects->OwnerAccess();
        auto borrowed = objects->ResolveForWrite<ListViewWidget>(access, list);
        if (!borrowed) {
            return false;
        }

        for (uint32 i = 0; i < count; ++i) {
            auto item = objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
            if (!item ||
                !borrowed.Value().Get().Value()->AddItem(*objects, item.Value().Handle())) {
                return false;
            }

            if (!items.TryPushBack(item.Value().Handle())) {
                return false;
            }
        }

        return true;
    }

    // list의 Element를 Application root로 붙이고 한 번 배치한다.
    bool Attach(ObjectHandle list, Vec2 size = {EntryAreaWidth, EntryAreaHeight}) noexcept {
        const auto access = objects->OwnerAccess();
        auto borrowed = objects->ResolveForWrite<ListViewWidget>(access, list);
        if (!borrowed) {
            return false;
        }

        auto view = borrowed.Value().Get().Value()->TakeElement(*objects);
        if (!view) {
            return false;
        }

        area = size;
        app.SetRoot(view.Value());
        return Update();
    }

    bool Update() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(area, {}), 1));
    }

    ListEntryFixtureWidget* Entry(ObjectHandle entry) noexcept {
        auto borrowed =
            objects->ResolveForWrite<ListEntryFixtureWidget>(objects->OwnerAccess(), entry);
        return borrowed ? borrowed.Value().Get().Value() : nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    UniquePtr<ObjectRegistry> objects;
    Application app;
    Array<RootRef<Object>> roots{allocator};
    Array<ObjectHandle> items{allocator};
    Vec2 area{EntryAreaWidth, EntryAreaHeight};
};

ClassRef<UserWidget> FixtureEntryClass() noexcept {
    return ClassRef<UserWidget>::Of<ListEntryFixtureWidget>();
}

// 붙은 목록 Element(Application root)다.
ListView& EntryRootView(EntryListBench& bench) noexcept {
    return StaticElementCast<ListView>(*bench.app.GetRoot());
}

// 패드 단추 하나를 눌렀다 떼고 한 번 배치한다(Application::RouteGamepadState — D-pad는 초점
// 요소에서 navigation이 된다, UiToolkit 20.8절). 라우팅·배치가 성공했는지 돌려준다. 목록이 방향을
// 처리했는지는 여기서 알 수 없다: 초점 요소의 navigation은 대상을 찾지 못해도 처리된 키다(UE
// FReply::SetNavigation) — 경계는 EntryListTakesNavigation으로 본다.
bool PressEntryPad(EntryListBench& bench, input::GamepadButton button) noexcept {
    input::GamepadSnapshot pad;
    pad.connected = true;
    pad.buttons = uint32{1} << static_cast<uint32>(button);
    const auto pressed = bench.app.RouteGamepadState(0, 0, pad);
    const auto released =
        bench.app.RouteGamepadState(0, 0, input::GamepadSnapshot{.connected = true});
    return pressed && released && bench.Update();
}

// 목록이 direction을 처리하는지다(ListView::OnNavigation — 경계면 거짓이라 초점이 목록 밖으로
// 나간다). 처리하면 선택이 옮겨지므로 배치까지 한다.
bool EntryListTakesNavigation(EntryListBench& bench, FocusDirection direction) noexcept {
    const bool handled = EntryRootView(bench).OnNavigation(0, direction).handled;
    return bench.Update() && handled;
}

} // namespace

// 엔트리 클래스 목록은 보이는 줄만큼만 엔트리를 만든다(만 개 항목). 엔트리는 항목을 먼저 받고(1)
// 그 뒤 생성 사건이 오며, 선택 알림은 그 다음이고 바뀔 때만 온다. 스크롤로 행이 반납되면 반납
// 알림(4)·반납 사건이 짝으로 오고 엔트리 객체는 다시 쓰인다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.1절 — UE UListView·IUserObjectListEntry).
TEST(UiWidget_ListEntryWidgetsVirtualizeAndNotifyInOrder) {
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    EntryListBench bench;
    REQUIRE(bench.Build(4201));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle listId = bench.MakeList<ListViewWidget>(FixtureEntryClass());
    REQUIRE(!listId.IsNull());
    REQUIRE(bench.AddItems(listId, EntryManyItems));
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    int32 generated = 0;
    int32 released = 0;
    int32 orderFaults = 0;
    REQUIRE(list.OnEntryWidgetGenerated().TryAddLambda(
        [&](WeakObjectRef<UserWidget> entryRef) noexcept {
            const ObjectHandle entry = entryRef.Handle();
            ++generated;
            // 생성 사건 때 엔트리는 이미 항목을 받았고 선택 알림은 아직이다.
            ListEntryFixtureWidget* widget = bench.Entry(entry);
            if (widget == nullptr || widget->trace % EntryDigit != EntryItemSetMark) {
                ++orderFaults;
            }
        }));
    REQUIRE(list.OnEntryWidgetReleased().TryAddLambda(
        [&released](WeakObjectRef<UserWidget>) noexcept { ++released; }));
    REQUIRE(bench.Attach(listId));

    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() >= 5 && shown.Size() <= 6);
    CHECK(generated == static_cast<int32>(shown.Size()) && released == 0 && orderFaults == 0);
    for (const ObjectHandle entry : shown) {
        ListEntryFixtureWidget* widget = bench.Entry(entry);
        REQUIRE(widget != nullptr);
        const ObjectHandle item = list.ItemFromEntryWidget(entry);
        CHECK(!item.IsNull() && widget->item == item && list.EntryWidgetFromItem(item) == entry);
        CHECK(widget->itemSets == 1 && widget->selectionChanges == 0);
    }

    // 첫 항목을 고른다: 그 엔트리만 선택 알림(2)을 한 번 받는다. 같은 선택은 알림이 없다.
    const ObjectHandle first = bench.items[0];
    const ObjectHandle firstEntry = list.EntryWidgetFromItem(first);
    REQUIRE(!firstEntry.IsNull());
    REQUIRE(list.SetSelectedItem(first));
    REQUIRE(bench.Update());
    CHECK(list.IsItemSelected(first) && !list.IsItemSelected(bench.items[1]));
    CHECK(bench.Entry(firstEntry)->trace == EntryItemSetMark * EntryDigit + EntrySelectedMark);
    REQUIRE(list.SetSelectedItem(first));
    REQUIRE(bench.Update());
    CHECK(bench.Entry(firstEntry)->selectionChanges == 1);
    CHECK(bench.Entry(list.EntryWidgetFromItem(bench.items[1]))->selectionChanges == 0);

    // 멀리 스크롤한다: 보이던 행은 모두 반납되고(사건 짝) 엔트리 객체는 새 항목에 다시 쓰인다.
    const int32 before = generated;
    REQUIRE(list.SetScrollOffset(EntryRowHeight * (EntryManyItems / 2)));
    REQUIRE(bench.Update());
    Array<ObjectHandle> far(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(far));
    CHECK(released == before && generated - released == static_cast<int32>(far.Size()));
    CHECK(orderFaults == 0 && list.EntryWidgetFromItem(first).IsNull());
    ListEntryFixtureWidget* reused = bench.Entry(firstEntry);
    REQUIRE(reused != nullptr);
    // 반납(4) 뒤 새 항목(1)을 받았다. 새 항목은 고르지 않았으므로 선택 해제 알림은 없다.
    CHECK(reused->releases == 1 && reused->itemSets == 2 && !reused->selected);
    CHECK(reused->trace % (EntryDigit * EntryDigit) ==
          EntryReleasedMark * EntryDigit + EntryItemSetMark);

    // 처음으로 돌아오면 고른 첫 항목의 엔트리는 다시 선택 알림을 받는다.
    REQUIRE(list.SetScrollOffset(0));
    REQUIRE(bench.Update());
    const ObjectHandle back = list.EntryWidgetFromItem(first);
    REQUIRE(!back.IsNull());
    CHECK(bench.Entry(back)->selected && bench.Entry(back)->item == first);
    CHECK(bench.Entry(back)->trace % (EntryDigit * EntryDigit) ==
          EntryItemSetMark * EntryDigit + EntrySelectedMark);
    CHECK(orderFaults == 0 && generated - released == static_cast<int32>(shown.Size()));
    list.ReleaseElements();
    bench.app.SetRoot({});
    CHECK(released == generated);
    CHECK(warnings.UiWarnings() == 0);
}

// 고를 수 있는지는 두 층이다(53.7.1절 8항): 항목 층(SetIsItemSelectable — UE
// OnIsItemSelectableOrNavigable)은 선택 요청을 막고, 엔트리 층(IsListItemSelectable)은 그 행의
// 누름을 막고 행이 다시 붙을 때 선택을 푼다.
TEST(UiWidget_ListEntrySelectableLayers) {
    EntryListBench bench;
    REQUIRE(bench.Build(4202));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle listId = bench.MakeList<ListViewWidget>(FixtureEntryClass());
    REQUIRE(!listId.IsNull());
    REQUIRE(bench.AddItems(listId, EntryFewItems));
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    const ObjectHandle blockedItem = bench.items[1];
    list.SetIsItemSelectable(Delegate<bool(ObjectHandle)>::CreateLambda(
        [blockedItem](ObjectHandle item) noexcept { return item != blockedItem; }));
    REQUIRE(bench.Attach(listId));

    // 항목 층: 둘째 항목은 고를 수 없다.
    REQUIRE(list.SetSelectedItem(blockedItem));
    REQUIRE(bench.Update());
    CHECK(!list.IsItemSelected(blockedItem) && list.SelectedKeys().IsEmpty());

    // 엔트리 층: 셋째 행의 엔트리가 거절하면 누름이 고르지 않는다.
    const ObjectHandle third = bench.items[2];
    ListEntryFixtureWidget* thirdEntry = bench.Entry(list.EntryWidgetFromItem(third));
    REQUIRE(thirdEntry != nullptr);
    thirdEntry->selectable = false;
    const float thirdRowY = EntryRowHeight * 2 + EntryRowHeight / 2;
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, {2, thirdRowY}, 0}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, {2, thirdRowY}, 0}));
    CHECK(!list.IsItemSelected(third) && thirdEntry->selectionChanges == 0);

    // 코드가 고른 선택은 들어가지만, 행이 다시 붙으면 엔트리 층이 선택을 푼다.
    REQUIRE(list.SetSelectedItem(third));
    REQUIRE(bench.Update());
    CHECK(list.IsItemSelected(third));
    list.Refresh();
    REQUIRE(bench.Update());
    CHECK(!list.IsItemSelected(third));

    // 넷째 항목은 두 층 모두 허용한다.
    const float fourthRowY = EntryRowHeight * 3 + EntryRowHeight / 2;
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, {2, fourthRowY}, 0}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, {2, fourthRowY}, 0}));
    CHECK(list.IsItemSelected(bench.items[3]));
    list.ReleaseElements();
    bench.app.SetRoot({});
}

// Element를 풀면 엔트리를 모두 반납하고 놓는다(파괴 요청 — Collect가 거둔다). 다시 붙이면 새
// 엔트리를 만든다. 붙은 채 버려진 목록의 엔트리도 Collect가 거둔다(엔트리는 목록의 Transient
// 참조로만 살아 있다 — 53.7.1절 4항).
TEST(UiWidget_ListEntryWidgetsReleaseReattachAndCollect) {
    EntryListBench bench;
    REQUIRE(bench.Build(4203));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle listId = bench.MakeList<ListViewWidget>(FixtureEntryClass());
    REQUIRE(!listId.IsNull());
    REQUIRE(bench.AddItems(listId, EntryFewItems));
    int32 generated = 0;
    int32 released = 0;
    Array<ObjectHandle> first(bench.allocator);
    {
        auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
        REQUIRE(listBorrow);
        ListViewWidget& list = *listBorrow.Value().Get().Value();
        REQUIRE(list.OnEntryWidgetGenerated().TryAddLambda(
            [&generated](WeakObjectRef<UserWidget>) noexcept { ++generated; }));
        REQUIRE(list.OnEntryWidgetReleased().TryAddLambda(
            [&released](WeakObjectRef<UserWidget>) noexcept { ++released; }));
        REQUIRE(bench.Attach(listId));
        REQUIRE(list.DisplayedEntryWidgets(first));
        REQUIRE(!first.IsEmpty());
        list.ReleaseElements();
        bench.app.SetRoot({});
        CHECK(released == generated);
        Array<ObjectHandle> none(bench.allocator);
        REQUIRE(list.DisplayedEntryWidgets(none));
        CHECK(none.IsEmpty());
    }

    REQUIRE(bench.objects->Collect(access));
    for (const ObjectHandle entry : first) {
        CHECK(!bench.objects->Resolve<Object>(access, entry));
    }

    // 다시 붙이면 새 엔트리를 만든다.
    REQUIRE(bench.Attach(listId));
    Array<ObjectHandle> second(bench.allocator);
    {
        auto listBorrow = bench.objects->Resolve<ListViewWidget>(access, listId);
        REQUIRE(listBorrow);
        REQUIRE(listBorrow.Value().Get().Value()->DisplayedEntryWidgets(second));
    }

    CHECK(second.Size() == first.Size() &&
          generated - released == static_cast<int32>(second.Size()));
    for (const ObjectHandle entry : second) {
        CHECK(bench.Entry(entry) != nullptr && bench.Entry(entry)->itemSets == 1);
    }

    // ReleaseElements 없이 Element만 사라져도 다시 붙일 때 남은 엔트리를 반납 통지와 함께 버린다.
    bench.app.SetRoot({});
    REQUIRE(bench.Attach(listId));
    CHECK(generated - released == static_cast<int32>(second.Size()));
    REQUIRE(bench.objects->Collect(access));
    for (const ObjectHandle entry : second) {
        CHECK(!bench.objects->Resolve<Object>(access, entry));
    }

    {
        auto listBorrow = bench.objects->Resolve<ListViewWidget>(access, listId);
        REQUIRE(listBorrow);
        second.Clear();
        REQUIRE(listBorrow.Value().Get().Value()->DisplayedEntryWidgets(second));
    }

    // 붙은 목록을 버린다: Element를 떼고(앱 해체 대기열을 돌려 행 Element가 엔트리 고정을
    // 놓는다 — UserWidgetRoot는 엔트리를 RootRef로 쥔다) 목록 파괴를 요청하면 엔트리도 거둔다.
    bench.app.SetRoot({});
    CHECK(bench.app.RunDeferredTeardown() != 0);
    bench.roots.Clear();
    REQUIRE(bench.objects->RequestDestroy(access, listId));
    REQUIRE(bench.objects->Collect(access));
    CHECK(!bench.objects->Resolve<Object>(access, listId));
    for (const ObjectHandle entry : second) {
        CHECK(!bench.objects->Resolve<Object>(access, entry));
    }
}

// 엔트리를 컴파일된 template로 만들 수 있다(UE EntryWidgetClass가 Widget Blueprint인 경우). 이
// 엔트리는 계약을 구현하지 않으므로 알림 없이 생성·반납 사건만 온다.
TEST(UiWidget_ListEntryWidgetsFromTemplate) {
    EntryListBench bench;
    REQUIRE(bench.Build(4204));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto assetRef = bench.objects->NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    REQUIRE(assetRef);
    SharedPtr<const WidgetTemplate> entryTemplate;
    {
        auto assetBorrow =
            bench.objects->ResolveForWrite<WidgetAsset>(access, assetRef.Value().Handle());
        REQUIRE(assetBorrow);
        auto* asset = assetBorrow.Value().Get().Value();
        REQUIRE(asset->Initialize(*bench.objects));
        auto treeBorrow = bench.objects->ResolveForWrite<WidgetTree>(access, asset->Tree());
        REQUIRE(treeBorrow);
        auto* tree = treeBorrow.Value().Get().Value();
        auto root = tree->ConstructWidget(*bench.objects, GeneratedType<SpacerWidget>::Id(), "Row");
        REQUIRE(root);
        REQUIRE(tree->SetRoot(*bench.objects, root.Value().Handle()));
        auto compiled = asset->Compile(*bench.objects, bench.allocator);
        REQUIRE(compiled);
        auto shared = SharedPtr<WidgetTemplate>::TryMake(bench.allocator, Move(compiled.Value()));
        REQUIRE(shared);
        entryTemplate = Move(shared.Value());
    }

    const ObjectHandle listId = bench.MakeList<ListViewWidget>({});
    REQUIRE(!listId.IsNull());
    REQUIRE(bench.AddItems(listId, EntryFewItems));
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    REQUIRE(list.SetEntryTemplate(entryTemplate));
    int32 generated = 0;
    REQUIRE(list.OnEntryWidgetGenerated().TryAddLambda(
        [&generated](WeakObjectRef<UserWidget>) noexcept { ++generated; }));
    REQUIRE(bench.Attach(listId));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    CHECK(!shown.IsEmpty() && generated == static_cast<int32>(shown.Size()));
    CHECK(list.ItemFromEntryWidget(shown[0]) == bench.items[0]);
    CHECK(bench.objects->Resolve<UserWidget>(access, shown[0]));
    REQUIRE(list.SetSelectedItem(bench.items[0]));
    REQUIRE(bench.Update());
    CHECK(list.IsItemSelected(bench.items[0]));
    list.ReleaseElements();
    bench.app.SetRoot({});
}

// 타일 목록도 엔트리를 다시 쓴다: 스크롤 뒤에도 엔트리 객체 수는 보이는 타일 수를 넘지 않는다.
TEST(UiWidget_TileEntryWidgetsReuse) {
    constexpr float EntryTileWidth = 25;
    EntryListBench bench;
    REQUIRE(bench.Build(4205));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle tileId = bench.MakeList<TileViewWidget>(FixtureEntryClass());
    REQUIRE(!tileId.IsNull());
    REQUIRE(bench.AddItems(tileId, EntryFewItems * 10));
    auto tileBorrow = bench.objects->ResolveForWrite<TileViewWidget>(access, tileId);
    REQUIRE(tileBorrow);
    TileViewWidget& tile = *tileBorrow.Value().Get().Value();
    REQUIRE(tile.SetTileWidth(EntryTileWidth, false));
    int32 generated = 0;
    int32 released = 0;
    REQUIRE(tile.OnEntryWidgetGenerated().TryAddLambda(
        [&generated](WeakObjectRef<UserWidget>) noexcept { ++generated; }));
    REQUIRE(tile.OnEntryWidgetReleased().TryAddLambda(
        [&released](WeakObjectRef<UserWidget>) noexcept { ++released; }));
    REQUIRE(bench.Attach(tileId));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(tile.DisplayedEntryWidgets(shown));
    // 스크롤 막대가 폭을 먹어 세 열, 다섯 줄 남짓이다.
    CHECK(shown.Size() >= 15 && shown.Size() <= 18);
    CHECK(tile.ItemFromEntryWidget(shown[1]) == bench.items[1]);
    REQUIRE(tile.SetScrollOffset(EntryRowHeight * 20));
    REQUIRE(bench.Update());
    Array<ObjectHandle> far(bench.allocator);
    REQUIRE(tile.DisplayedEntryWidgets(far));
    CHECK(generated - released == static_cast<int32>(far.Size()));
    for (const ObjectHandle entry : far) {
        ListEntryFixtureWidget* widget = bench.Entry(entry);
        REQUIRE(widget != nullptr);
        CHECK(widget->item == tile.ItemFromEntryWidget(entry));
    }

    tile.ReleaseElements();
    bench.app.SetRoot({});
    CHECK(released == generated);
}

// 엔트리 클래스·template·직접 원본(UseObjectItems)은 하나만 고른다(InvalidArgument). 붙은 동안은
// 엔트리 설정을 바꿀 수 없다(Busy).
TEST(UiWidget_ListEntrySourceConflicts) {
    EntryListBench bench;
    REQUIRE(bench.Build(4206));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle customId = bench.MakeList<ListViewWidget>({});
    const ObjectHandle entryId = bench.MakeList<ListViewWidget>(FixtureEntryClass());
    REQUIRE(!customId.IsNull() && !entryId.IsNull());
    auto customBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, customId);
    auto entryBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, entryId);
    REQUIRE(customBorrow && entryBorrow);
    ListViewWidget& custom = *customBorrow.Value().Get().Value();
    ListViewWidget& entries = *entryBorrow.Value().Get().Value();

    REQUIRE(custom.UseObjectItems(
        *bench.objects, ListViewWidget::CreateEntry::CreateLambda([](Allocator& storage) noexcept {
            return SharedPtr<Element>::TryMake(storage, storage);
        }),
        ListViewWidget::BindEntry::CreateLambda(
            [](Element&, ObjectHandle) noexcept { return Result<void>::Success(); })));
    CHECK(custom.SetEntryWidgetClass(FixtureEntryClass()).Error() == ErrorCode::InvalidArgument);
    CHECK(entries
              .UseObjectItems(
                  *bench.objects,
                  ListViewWidget::CreateEntry::CreateLambda([](Allocator& storage) noexcept {
                      return SharedPtr<Element>::TryMake(storage, storage);
                  }),
                  ListViewWidget::BindEntry::CreateLambda(
                      [](Element&, ObjectHandle) noexcept { return Result<void>::Success(); }))
              .Error() == ErrorCode::InvalidArgument);

    REQUIRE(bench.AddItems(entryId, EntryFewItems));
    REQUIRE(bench.Attach(entryId));
    CHECK(entries.SetEntryWidgetClass({}).Error() == ErrorCode::Busy);
    CHECK(entries.EntryWidgetClass().Id() == FixtureEntryClass().Id());
    entries.ReleaseElements();
    bench.app.SetRoot({});
    REQUIRE(entries.SetEntryWidgetClass({}));
    CHECK(entries.EntryWidgetClass().Id() == TypeId{});
}

// 트리 엔트리(53.7.1절 12항 — UE UTreeView): 자식 delegate가 보이는 항목의 자식을 주고, 펼친
// 항목의 자식 엔트리가 자식 항목을 받는다. 펼침·접힘은 엔트리에 펼침 통지만 낸다(항목 통지는 다시
// 내지 않는다). 자식만 쥔 쪽이 없어도 트리 캐시가 쥐어 거두지 않는다. 자식 묻기 실패는 Warning
// 한 번과 자식 없음이다.
TEST(UiWidget_TreeEntryWidgetsChildrenAndExpansion) {
    constexpr uint32 TreeRoots = 3;
    constexpr uint32 TreeChildren = 2;
    constexpr int64 EntryExpandedMark = 5;
    constexpr int64 EntryCollapsedMark = 6;
    EntryListBench bench;
    REQUIRE(bench.Build(4207));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle treeId = bench.MakeList<TreeViewWidget>(FixtureEntryClass());
    REQUIRE(!treeId.IsNull());
    REQUIRE(bench.AddItems(treeId, TreeRoots));
    // 첫 뿌리의 자식이다 — 아무도 고정하지 않는다(트리 캐시만 쥔다).
    Array<ObjectHandle> children(bench.allocator);
    for (uint32 i = 0; i < TreeChildren; ++i) {
        auto child =
            bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
        REQUIRE(child);
        REQUIRE(children.TryPushBack(child.Value().Handle()));
    }

    const ObjectHandle parent = bench.items[0];
    const ObjectHandle failing = bench.items[1];
    int32 queries = 0;
    const auto treeOf = [&]() noexcept -> TreeViewWidget* {
        auto borrowed = bench.objects->ResolveForWrite<TreeViewWidget>(access, treeId);
        return borrowed ? borrowed.Value().Get().Value() : nullptr;
    };

    REQUIRE(treeOf() != nullptr);
    treeOf()->SetOnGetItemChildren(TreeViewWidget::GetItemChildren::CreateLambda(
        [&](ObjectRegistry&, ObjectHandle item, Array<ObjectHandle>& out) noexcept {
            ++queries;
            if (item == failing) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (item == parent) {
                for (const ObjectHandle child : children) {
                    if (auto pushed = out.TryPushBack(child); !pushed) {
                        return pushed;
                    }
                }
            }

            return Result<void>::Success();
        }));
    REQUIRE(bench.Attach(treeId));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(treeOf()->DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == TreeRoots && queries >= static_cast<int32>(TreeRoots));
    CHECK(warnings.UiWarnings() == 1);
    CHECK(!treeOf()->IsItemExpanded(parent));

    // 펼치면 자식 엔트리가 자식 항목을 받는다. 뿌리 엔트리는 펼침 통지만 받는다.
    REQUIRE(treeOf()->SetItemExpansion(parent, true));
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(treeOf()->DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == TreeRoots + TreeChildren && treeOf()->IsItemExpanded(parent));
    const ObjectHandle parentEntry = treeOf()->EntryWidgetFromItem(parent);
    REQUIRE(!parentEntry.IsNull());
    CHECK(bench.Entry(parentEntry)->expanded && bench.Entry(parentEntry)->itemSets == 1);
    CHECK(bench.Entry(parentEntry)->trace % EntryDigit == EntryExpandedMark);
    for (const ObjectHandle child : children) {
        const ObjectHandle entry = treeOf()->EntryWidgetFromItem(child);
        REQUIRE(!entry.IsNull());
        CHECK(bench.Entry(entry)->item == child && treeOf()->ItemFromEntryWidget(entry) == child);
    }

    // 자식은 트리 캐시만 쥐지만 보이는 동안 거두지 않는다.
    REQUIRE(bench.objects->Collect(access));
    for (const ObjectHandle child : children) {
        CHECK(bench.objects->Resolve<Object>(access, child));
    }

    // 접으면 자식 행이 빠지고 뿌리 엔트리는 접힘 통지만 받는다.
    REQUIRE(treeOf()->SetItemExpansion(parent, false));
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(treeOf()->DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == TreeRoots && !treeOf()->IsItemExpanded(parent));
    CHECK(!bench.Entry(parentEntry)->expanded && bench.Entry(parentEntry)->itemSets == 1);
    CHECK(bench.Entry(parentEntry)->trace % EntryDigit == EntryCollapsedMark);
    CHECK(treeOf()->SetItemExpansion({}, true).Error() == ErrorCode::InvalidArgument);
    // 실패한 묻기의 Warning은 트리마다 한 번이다.
    CHECK(warnings.UiWarnings() == 1);

    // 객체 트리의 모두 펼치기·모두 접기.
    REQUIRE(treeOf()->ExpandAll());
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(treeOf()->DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == TreeRoots + TreeChildren);
    treeOf()->CollapseAll();
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(treeOf()->DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == TreeRoots);

    // delegate를 바꾸면 다시 묻는다: 이제 마지막 뿌리만 첫 자식을 가진다.
    const ObjectHandle lastRoot = bench.items[TreeRoots - 1];
    int32 swapped = 0;
    treeOf()->SetOnGetItemChildren(TreeViewWidget::GetItemChildren::CreateLambda(
        [&](ObjectRegistry&, ObjectHandle item, Array<ObjectHandle>& out) noexcept {
            ++swapped;
            return item == lastRoot ? out.TryPushBack(children[0]) : Result<void>::Success();
        }));
    REQUIRE(bench.Update());
    CHECK(swapped >= static_cast<int32>(TreeRoots));
    REQUIRE(treeOf()->SetItemExpansion(lastRoot, true));
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(treeOf()->DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == TreeRoots + 1);
    CHECK(!treeOf()->EntryWidgetFromItem(children[0]).IsNull() &&
          treeOf()->EntryWidgetFromItem(children[1]).IsNull());
    CHECK(warnings.UiWarnings() == 1);
    treeOf()->ReleaseElements();
    bench.app.SetRoot({});
}

// 트리 childrenField(53.7.4절 6항 e): delegate가 없으면 항목 클래스의 객체 배열 필드로 자식을
// 읽는다. 필드가 없는 항목은 자식 없음과 Warning 한 번이다. 자식 배열 통지는 따르지 않고
// RefreshItems·SetListItems 때 다시 읽는다. 객체 배열이 아닌 필드도 자식 없음과 Warning이다.
// delegate를 함께 주면 delegate가 이기고 Warning은 트리마다 한 번이다.
TEST(UiWidget_TreeEntryWidgetsChildrenField) {
    constexpr uint32 FieldTreeChildren = 2;
    EntryListBench bench;
    REQUIRE(bench.Build(4219));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle treeId = bench.MakeList<TreeViewWidget>(FixtureEntryClass());
    REQUIRE(!treeId.IsNull());
    // 참조 쓰기(SetListItems)는 목록이 쓰기 borrow 중이어야 한다 — 시험 내내 쥔다.
    auto treeBorrow = bench.objects->ResolveForWrite<TreeViewWidget>(access, treeId);
    REQUIRE(treeBorrow);
    TreeViewWidget& tree = *treeBorrow.Value().Get().Value();
    const auto newObject = [&](TypeId type) noexcept -> ObjectHandle {
        auto made = bench.objects->NewObject<Object>(access, type);
        if (!made) {
            return {};
        }

        const ObjectHandle handle = made.Value().Handle();
        return bench.roots.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
    };

    // 뿌리 둘(항목 클래스)과 필드 없는 뿌리 하나(SpacerWidget), 첫 뿌리의 자식 둘이다.
    const TypeId itemType = GeneratedType<ViewModelFixtureItem>::Id();
    const ObjectHandle parent = newObject(itemType);
    const ObjectHandle leaf = newObject(itemType);
    const ObjectHandle plain = newObject(GeneratedType<SpacerWidget>::Id());
    Array<ObjectHandle> children(bench.allocator);
    for (uint32 i = 0; i < FieldTreeChildren; ++i) {
        const ObjectHandle child = newObject(itemType);
        REQUIRE(!child.IsNull());
        REQUIRE(children.TryPushBack(child));
    }

    REQUIRE(!parent.IsNull() && !leaf.IsNull() && !plain.IsNull());
    const auto assignChildren = [&](Span<const ObjectHandle> next) noexcept -> bool {
        auto owner = bench.objects->ResolveForWrite<ViewModelFixtureItem>(access, parent);
        return owner && bench.objects->AssignReferences(
                            access, parent, owner.Value().Get().Value()->children, next);
    };
    REQUIRE(assignChildren(children.View()));
    Guid childrenField{};
    Guid ownedField{};
    auto itemLease = bench.types.Acquire(itemType);
    REQUIRE(itemLease);
    for (const auto& field : itemLease.Value().Schema().fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (name == "children") {
            childrenField = field.id;
        } else if (name == "owned") {
            ownedField = field.id;
        }
    }

    REQUIRE(childrenField != Guid{} && ownedField != Guid{});
    const ObjectHandle roots[] = {parent, leaf, plain};
    REQUIRE(tree.SetListItems(*bench.objects, roots));
    tree.SetChildrenField(childrenField);
    CHECK(tree.ChildrenField() == childrenField);
    REQUIRE(bench.Attach(treeId));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(tree.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == 3);
    // SpacerWidget에는 children 필드가 없다 — Warning 한 번, 자식 없음.
    CHECK(warnings.UiWarnings() == 1);

    // 펼치면 필드의 자식이 엔트리가 된다.
    REQUIRE(tree.SetItemExpansion(parent, true));
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(tree.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == 3 + FieldTreeChildren);
    for (const ObjectHandle child : children) {
        const ObjectHandle entry = tree.EntryWidgetFromItem(child);
        REQUIRE(!entry.IsNull());
        CHECK(bench.Entry(entry)->item == child);
    }

    // 자식 배열을 줄이고 RefreshItems로 다시 묻는다.
    const ObjectHandle fewer[] = {children[0]};
    REQUIRE(assignChildren(fewer));
    tree.RefreshItems();
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(tree.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == 3 + 1);
    CHECK(tree.EntryWidgetFromItem(children[1]).IsNull());
    CHECK(warnings.UiWarnings() == 1);

    // SetListItems(같은 뿌리)도 다시 묻는다: 자식 둘이 돌아온다.
    REQUIRE(assignChildren(children.View()));
    REQUIRE(tree.SetListItems(*bench.objects, roots));
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(tree.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == 3 + FieldTreeChildren);
    CHECK(warnings.UiWarnings() == 1);

    // 객체 배열이 아닌 필드(owned)는 읽기 실패(TypeMismatch)라 자식 없음이다. 필드를 바꾸면
    // Warning 표시가 다시 켜져 한 번 더 난다.
    tree.SetChildrenField(ownedField);
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(tree.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == 3);
    CHECK(warnings.UiWarnings() == 2);

    // delegate를 함께 주면 delegate가 이긴다(자식 없음) — Warning은 트리마다 한 번이다.
    tree.SetOnGetItemChildren(TreeViewWidget::GetItemChildren::CreateLambda(
        [](ObjectRegistry&, ObjectHandle, Array<ObjectHandle>&) noexcept {
            return Result<void>::Success();
        }));
    REQUIRE(bench.Update());
    shown.Clear();
    REQUIRE(tree.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() == 3);
    CHECK(warnings.UiWarnings() == 3);
    tree.RefreshItems();
    REQUIRE(bench.Update());
    CHECK(warnings.UiWarnings() == 3);

    // 빈 Guid는 필드를 끈다(delegate만 남아 Warning이 더 나지 않는다).
    tree.SetChildrenField(Guid{});
    REQUIRE(bench.Update());
    CHECK(warnings.UiWarnings() == 3);
    tree.ReleaseElements();
    bench.app.SetRoot({});
}

// 항목 차이 반영(53.7.2절 — UE SetListItems·RequestRefresh): AddItem·RemoveItem·SetListItems 뒤
// 남는 항목의 엔트리는 같은 객체로 남고 항목 통지를 다시 받지 않는다. 순서를 거스르는 이동도 반납·
// 생성 없이 행 자리만 옮긴다. 빠진 항목의 선택은 다음 배치에서 지우고 선택 변경을 한 번 알리며 남은
// 선택은 그대로다. 빈 handle·중복은 InvalidArgument이고 항목은 그대로다.
TEST(UiWidget_ListSetItemsKeepsSurvivingEntries) {
    constexpr uint32 SetItemsShown = 5;
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    EntryListBench bench;
    REQUIRE(bench.Build(4208));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle listId = bench.MakeList<ListViewWidget>(FixtureEntryClass());
    REQUIRE(!listId.IsNull());
    REQUIRE(bench.AddItems(listId, EntryFewItems));
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    int32 generated = 0;
    int32 released = 0;
    int32 selectionChanges = 0;
    REQUIRE(list.OnEntryWidgetGenerated().TryAddLambda(
        [&generated](WeakObjectRef<UserWidget>) noexcept { ++generated; }));
    REQUIRE(list.OnEntryWidgetReleased().TryAddLambda(
        [&released](WeakObjectRef<UserWidget>) noexcept { ++released; }));
    REQUIRE(list.OnSelectionChanged().TryAddLambda(
        [&selectionChanges]() noexcept { ++selectionChanges; }));
    REQUIRE(bench.Attach(listId));
    ObjectHandle entries[SetItemsShown];
    for (uint32 i = 0; i < SetItemsShown; ++i) {
        entries[i] = list.EntryWidgetFromItem(bench.items[i]);
        REQUIRE(!entries[i].IsNull());
    }

    // [from, to) 항목의 엔트리가 같은 객체로 남고 항목 통지를 한 번만 받았는지 본다.
    const auto entriesKept = [&](uint32 from, uint32 to) noexcept {
        for (uint32 i = from; i < to; ++i) {
            ListEntryFixtureWidget* widget = bench.Entry(entries[i]);
            if (list.EntryWidgetFromItem(bench.items[i]) != entries[i] || widget == nullptr ||
                widget->itemSets != 1) {
                return false;
            }
        }

        return true;
    };

    REQUIRE(list.SetSelectedItem(bench.items[2]));
    REQUIRE(bench.Update());
    const int32 selectedOnce = selectionChanges;

    // 앞 항목 하나를 빼고 다시 넣는다: 남은 엔트리는 그대로이고 선택도 남는다.
    REQUIRE(list.RemoveItem(*bench.objects, bench.items[0]));
    REQUIRE(bench.Update());
    CHECK(list.EntryWidgetFromItem(bench.items[0]).IsNull());
    CHECK(entriesKept(1, SetItemsShown));
    CHECK(list.IsItemSelected(bench.items[2]) && selectionChanges == selectedOnce);
    REQUIRE(list.InsertItem(*bench.objects, 0, bench.items[0]));
    REQUIRE(bench.Update());
    CHECK(entriesKept(1, SetItemsShown));
    const Optional<uint32> front = list.FindItem(bench.items[0]);
    const Optional<uint32> fourth = list.FindItem(bench.items[3]);
    CHECK(front && *front == 0 && fourth && *fourth == 3);

    // 스크롤은 보던 맨 위 항목(키)을 붙잡으므로(50.6절 UB3) 앞에 다시 넣은 항목은 화면 위에 있다.
    // 맨 위로 올리면 그 항목에 엔트리를 묶는다(풀에서 다시 쓴 엔트리일 수 있어 통지 수는 보지
    // 않는다).
    CHECK(list.EntryWidgetFromItem(bench.items[0]).IsNull());
    REQUIRE(list.SetScrollOffset(0));
    REQUIRE(bench.Update());
    const ObjectHandle frontEntry = list.EntryWidgetFromItem(bench.items[0]);
    REQUIRE(!frontEntry.IsNull());

    // 맨 위 기준 항목은 두고 그 뒤 넷을 거꾸로 세운다: 반납·생성 없이 행 자리만 옮기고 항목 통지도
    // 없다.
    const int32 generatedBefore = generated;
    const int32 releasedBefore = released;
    Array<ObjectHandle> reordered(bench.allocator);
    REQUIRE(reordered.TryPushBack(bench.items[0]));
    for (uint32 i = SetItemsShown; i > 1; --i) {
        REQUIRE(reordered.TryPushBack(bench.items[i - 1]));
    }

    for (uint32 i = SetItemsShown; i < EntryFewItems; ++i) {
        REQUIRE(reordered.TryPushBack(bench.items[i]));
    }

    REQUIRE(list.SetListItems(*bench.objects,
                              Span<const ObjectHandle>(reordered.Data(), reordered.Size())));
    REQUIRE(bench.Update());
    CHECK(generated == generatedBefore && released == releasedBefore);
    CHECK(entriesKept(1, SetItemsShown) && list.EntryWidgetFromItem(bench.items[0]) == frontEntry);
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    REQUIRE(shown.Size() >= SetItemsShown);
    CHECK(list.ItemFromEntryWidget(shown[0]) == bench.items[0] &&
          list.ItemFromEntryWidget(shown[1]) == bench.items[SetItemsShown - 1] &&
          list.ItemFromEntryWidget(shown[SetItemsShown - 1]) == bench.items[1]);
    const Optional<uint32> moved = list.FindItem(bench.items[1]);
    CHECK(moved && *moved == SetItemsShown - 1);
    CHECK(list.SelectedItem() == bench.items[2] && selectionChanges == selectedOnce);

    // 고른 항목을 빼면 다음 배치에서 선택을 지우고 한 번 알린다.
    Array<ObjectHandle> without(bench.allocator);
    for (const ObjectHandle item : reordered) {
        if (item != bench.items[2]) {
            REQUIRE(without.TryPushBack(item));
        }
    }

    REQUIRE(list.SetListItems(*bench.objects,
                              Span<const ObjectHandle>(without.Data(), without.Size())));
    REQUIRE(bench.Update());
    CHECK(list.SelectedItem().IsNull() && selectionChanges == selectedOnce + 1);
    CHECK(list.EntryWidgetFromItem(bench.items[2]).IsNull());

    // 빈 handle·중복은 InvalidArgument이고 항목은 그대로다.
    const ObjectHandle duplicated[] = {bench.items[1], bench.items[1]};
    const ObjectHandle withNull[] = {bench.items[1], ObjectHandle{}};
    CHECK(list.SetListItems(*bench.objects, duplicated).Error() == ErrorCode::InvalidArgument);
    CHECK(list.SetListItems(*bench.objects, withNull).Error() == ErrorCode::InvalidArgument);
    CHECK(list.Items().Size() == EntryFewItems - 1 && list.Items()[0] == bench.items[0]);
    const Optional<uint32> after = list.FindItem(bench.items[SetItemsShown]);
    CHECK(after && *after == SetItemsShown - 1);
    CHECK(list.SetItemSelection(ObjectHandle{}, true).Error() == ErrorCode::InvalidArgument);
    list.ReleaseElements();
    bench.app.SetRoot({});
    CHECK(released == generated);
    CHECK(warnings.UiWarnings() == 0);
}

// 만 개 항목의 SetListItems(53.7.2절 7항): 보이는 범위 밖의 차이(뒤쪽 뒤집기·절반 빼기)는
// 엔트리를 만들거나 반납하지 않고 보이는 엔트리에 다시 통지하지 않는다. 떼어 낸 목록에
// SetListItems한 뒤 붙이면 새 순서로 엔트리를 만들고 선택은 비어 있다.
TEST(UiWidget_ListSetItemsOutsideViewAndDetached) {
    constexpr uint32 KeptFront = 10;
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    EntryListBench bench;
    REQUIRE(bench.Build(4209));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle listId = bench.MakeList<ListViewWidget>(FixtureEntryClass());
    REQUIRE(!listId.IsNull());
    REQUIRE(bench.AddItems(listId, EntryManyItems));
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    int32 generated = 0;
    int32 released = 0;
    REQUIRE(list.OnEntryWidgetGenerated().TryAddLambda(
        [&generated](WeakObjectRef<UserWidget>) noexcept { ++generated; }));
    REQUIRE(list.OnEntryWidgetReleased().TryAddLambda(
        [&released](WeakObjectRef<UserWidget>) noexcept { ++released; }));
    REQUIRE(bench.Attach(listId));
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    REQUIRE(!shown.IsEmpty() && shown.Size() < KeptFront);
    const int32 generatedBefore = generated;

    Array<ObjectHandle> next(bench.allocator);
    REQUIRE(next.TryReserve(EntryManyItems));
    for (uint32 i = 0; i < KeptFront; ++i) {
        REQUIRE(next.TryPushBack(bench.items[i]));
    }

    for (uint32 i = EntryManyItems; i > KeptFront; --i) {
        if ((i - 1) % 2 == 0) {
            REQUIRE(next.TryPushBack(bench.items[i - 1]));
        }
    }

    REQUIRE(list.SetListItems(*bench.objects, Span<const ObjectHandle>(next.Data(), next.Size())));
    REQUIRE(bench.Update());
    CHECK(generated == generatedBefore && released == 0);
    for (const ObjectHandle entry : shown) {
        ListEntryFixtureWidget* widget = bench.Entry(entry);
        REQUIRE(widget != nullptr);
        CHECK(widget->itemSets == 1);
    }

    CHECK(list.Items().Size() == next.Size());
    const Optional<uint32> tail = list.FindItem(bench.items[EntryManyItems - 2]);
    CHECK(tail && *tail == KeptFront);
    CHECK(!list.FindItem(bench.items[EntryManyItems - 1]));

    // 떼어 낸 뒤 순서를 바꾸고 다시 붙인다: 새 순서로 엔트리를 만들고 선택은 비어 있다.
    REQUIRE(list.SetSelectedItem(bench.items[0]));
    REQUIRE(bench.Update());
    list.ReleaseElements();
    bench.app.SetRoot({});
    CHECK(released == generated);
    const ObjectHandle swapped[] = {bench.items[3], bench.items[1], bench.items[2]};
    REQUIRE(list.SetListItems(*bench.objects, swapped));
    CHECK(list.SetSelectedItem(bench.items[0]).Error() == ErrorCode::NotFound);
    REQUIRE(bench.Attach(listId));
    shown.Clear();
    REQUIRE(list.DisplayedEntryWidgets(shown));
    REQUIRE(shown.Size() == 3);
    CHECK(list.ItemFromEntryWidget(shown[0]) == bench.items[3] &&
          list.ItemFromEntryWidget(shown[2]) == bench.items[2]);
    CHECK(list.SelectedItem().IsNull());
    list.ReleaseElements();
    bench.app.SetRoot({});
    CHECK(released == generated);
    CHECK(warnings.UiWarnings() == 0);
}

// 트리는 보이지 않게 된 항목의 선택을 지운다(53.7.2절 5항 — UE STreeView 기본
// bAllowInvisibleItemSelection = false): 자식을 고르고 부모를 접으면 다음 배치에서 선택을 지우고
// 한 번 알린다. 뿌리 SetListItems는 남는 뿌리의 엔트리를 그대로 두고 자리만 옮긴다.
TEST(UiWidget_TreeSetItemsAndCollapsedSelection) {
    constexpr uint32 SetTreeRoots = 3;
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    EntryListBench bench;
    REQUIRE(bench.Build(4210));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle treeId = bench.MakeList<TreeViewWidget>(FixtureEntryClass());
    REQUIRE(!treeId.IsNull());
    REQUIRE(bench.AddItems(treeId, SetTreeRoots));
    auto child = bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
    REQUIRE(child);
    const ObjectHandle childItem = child.Value().Handle();
    const ObjectHandle parent = bench.items[0];
    auto treeBorrow = bench.objects->ResolveForWrite<TreeViewWidget>(access, treeId);
    REQUIRE(treeBorrow);
    TreeViewWidget& tree = *treeBorrow.Value().Get().Value();
    tree.SetOnGetItemChildren(TreeViewWidget::GetItemChildren::CreateLambda(
        [&](ObjectRegistry&, ObjectHandle item, Array<ObjectHandle>& out) noexcept {
            return item == parent ? out.TryPushBack(childItem) : Result<void>::Success();
        }));
    int32 selectionChanges = 0;
    REQUIRE(tree.OnSelectionChanged().TryAddLambda(
        [&selectionChanges]() noexcept { ++selectionChanges; }));
    REQUIRE(bench.Attach(treeId));
    REQUIRE(tree.SetItemExpansion(parent, true));
    REQUIRE(bench.Update());
    // 앞 뿌리가 펼쳐져 있어도 뒤 뿌리를 고르면 그 뿌리다(펼친 행 번호 ≠ 뿌리 번호). Multi에서도
    // SetSelectedItem은 하나만 남긴다(UE SetSelection).
    tree.SetSelectionMode(ListSelectionMode::Multi);
    REQUIRE(tree.SetSelectedItem(bench.items[1]));
    REQUIRE(bench.Update());
    CHECK(tree.SelectedItem() == bench.items[1] && !tree.IsItemSelected(childItem));
    REQUIRE(tree.ScrollObjectIntoView(childItem));
    REQUIRE(tree.SetSelectedItem(childItem));
    CHECK(!tree.IsItemSelected(bench.items[1]) && tree.SelectedKeys().Size() == 1);
    tree.SetSelectionMode(ListSelectionMode::Single);
    REQUIRE(bench.Update());
    CHECK(tree.IsItemSelected(childItem) && tree.SelectedItem() == childItem);
    const int32 selectedOnce = selectionChanges;

    REQUIRE(tree.SetItemExpansion(parent, false));
    REQUIRE(bench.Update());
    CHECK(!tree.IsItemSelected(childItem) && tree.SelectedItem().IsNull());
    CHECK(selectionChanges == selectedOnce + 1);

    // 뿌리 순서를 뒤집는다: 엔트리는 같은 객체로 남고 항목 통지를 다시 받지 않는다.
    ObjectHandle rootEntries[SetTreeRoots];
    for (uint32 i = 0; i < SetTreeRoots; ++i) {
        rootEntries[i] = tree.EntryWidgetFromItem(bench.items[i]);
        REQUIRE(!rootEntries[i].IsNull());
    }

    const ObjectHandle reversed[] = {bench.items[2], bench.items[1], bench.items[0]};
    REQUIRE(tree.SetListItems(*bench.objects, reversed));
    REQUIRE(bench.Update());
    for (uint32 i = 0; i < SetTreeRoots; ++i) {
        CHECK(tree.EntryWidgetFromItem(bench.items[i]) == rootEntries[i]);
        CHECK(bench.Entry(rootEntries[i])->itemSets == 1);
    }

    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(tree.DisplayedEntryWidgets(shown));
    REQUIRE(shown.Size() == SetTreeRoots);
    CHECK(tree.ItemFromEntryWidget(shown[0]) == bench.items[2]);
    CHECK(warnings.UiWarnings() == 0);
    tree.ReleaseElements();
    bench.app.SetRoot({});
}

// 패드 D-pad가 Widget 층 목록의 선택을 옮긴다(53.7.5절 6항 a — UE SListView::OnNavigation): 첫
// 누름은 맨 위 보이는 항목을 고르고, 고를 수 없는 항목은 건너뛰며, 보이는 범위 밖으로 가면
// 스크롤이 따르고 엔트리는 보이는 줄만큼만 산다. selectOnNavigation이 거짓이면 기준 행만 옮긴다.
// 첫 항목에서 위·마지막 항목에서 아래는 처리하지 않는다(경계 탈출 — 끝에 붙잡지 않는다).
TEST(UiWidget_ListPadNavigation) {
    constexpr uint32 PadSteps = 20;
    EntryListBench bench;
    REQUIRE(bench.Build(4211));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle listId = bench.MakeList<ListViewWidget>(FixtureEntryClass());
    REQUIRE(!listId.IsNull());
    REQUIRE(bench.AddItems(listId, EntryManyItems));
    auto listBorrow = bench.objects->ResolveForWrite<ListViewWidget>(access, listId);
    REQUIRE(listBorrow);
    ListViewWidget& list = *listBorrow.Value().Get().Value();
    int32 generated = 0;
    int32 released = 0;
    REQUIRE(list.OnEntryWidgetGenerated().TryAddLambda(
        [&generated](WeakObjectRef<UserWidget>) noexcept { ++generated; }));
    REQUIRE(list.OnEntryWidgetReleased().TryAddLambda(
        [&released](WeakObjectRef<UserWidget>) noexcept { ++released; }));
    const ObjectHandle blocked = bench.items[7];
    list.SetIsItemSelectable(Delegate<bool(ObjectHandle)>::CreateLambda(
        [blocked](ObjectHandle item) noexcept { return item != blocked; }));
    REQUIRE(bench.Attach(listId));
    ListView& view = EntryRootView(bench);
    REQUIRE(bench.app.SetFocus(0, bench.app.GetRoot()));

    CHECK(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(list.IsItemSelected(bench.items[0]));
    CHECK(!EntryListTakesNavigation(bench, FocusDirection::Up));
    CHECK(list.IsItemSelected(bench.items[0]));

    // 여섯 번 내려 여섯째(6)에 오고, 다음 누름은 고를 수 없는 7을 건너뛴다.
    for (uint32 i = 0; i < 6; ++i) {
        REQUIRE(PressEntryPad(bench, input::GamepadButton::DPadDown));
    }

    CHECK(list.IsItemSelected(bench.items[6]));
    REQUIRE(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(list.IsItemSelected(bench.items[8]) && !list.IsItemSelected(blocked));
    CHECK(list.ScrollOffset() > 0 && !list.EntryWidgetFromItem(bench.items[8]).IsNull());

    // 더 내려가도 엔트리는 보이는 줄만큼만 산다(반납한 엔트리를 다시 쓴다).
    for (uint32 i = 0; i < PadSteps; ++i) {
        REQUIRE(PressEntryPad(bench, input::GamepadButton::DPadDown));
    }

    const ObjectHandle far = bench.items[8 + PadSteps];
    CHECK(list.IsItemSelected(far) && !list.EntryWidgetFromItem(far).IsNull());
    Array<ObjectHandle> shown(bench.allocator);
    REQUIRE(list.DisplayedEntryWidgets(shown));
    CHECK(shown.Size() >= 5 && shown.Size() <= 6);
    CHECK(generated - released == static_cast<int32>(shown.Size()));

    // selectOnNavigation 거짓: 기준 행만 옮기고 선택은 그대로다.
    list.SetSelectOnNavigation(false);
    REQUIRE(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(list.IsItemSelected(far) && !list.IsItemSelected(bench.items[9 + PadSteps]));
    list.SetSelectOnNavigation(true);
    // 기준 행은 옮겨졌다: 다시 켜고 내리면 기준(9 + PadSteps)의 다음 항목이 골라진다.
    REQUIRE(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(list.IsItemSelected(bench.items[10 + PadSteps]) && !list.IsItemSelected(far));

    // 마지막 항목에서 아래는 처리하지 않는다.
    REQUIRE(view.NavigateToIndex(EntryManyItems - 1, 0));
    REQUIRE(bench.Update());
    const ObjectHandle last = bench.items[EntryManyItems - 1];
    CHECK(list.IsItemSelected(last));
    CHECK(!EntryListTakesNavigation(bench, FocusDirection::Down));
    CHECK(list.IsItemSelected(last));
    list.ReleaseElements();
    bench.app.SetRoot({});
    CHECK(released == generated);
}

// 타일의 패드 이동은 2차원이다(53.7.5절 6항 a — UE STileView::OnNavigation·UTileView): 좌우는 같은
// 줄 안 한 칸, 상하는 한 줄이다. 줄 끝 좌우는 처리하지 않고(wrapHorizontalNavigation 기본 거짓),
// 켜면 앞뒤 줄로 넘어간다. 마지막 줄이 들쭉날쭉하면 그 위 줄에서 아래는 마지막 항목으로 간다.
TEST(UiWidget_TilePadNavigation) {
    constexpr float PadTileWidth = 25;
    // 세 열(스크롤 막대가 폭을 먹는다 — UiWidget_TileEntryWidgetsReuse) 열한 줄, 마지막 줄은
    // 하나다.
    constexpr uint32 PadTileItems = 31;
    EntryListBench bench;
    REQUIRE(bench.Build(4212));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle tileId = bench.MakeList<TileViewWidget>(FixtureEntryClass());
    REQUIRE(!tileId.IsNull());
    REQUIRE(bench.AddItems(tileId, PadTileItems));
    auto tileBorrow = bench.objects->ResolveForWrite<TileViewWidget>(access, tileId);
    REQUIRE(tileBorrow);
    TileViewWidget& tile = *tileBorrow.Value().Get().Value();
    REQUIRE(tile.SetTileWidth(PadTileWidth, false));
    CHECK(!tile.WrapHorizontalNavigation());
    REQUIRE(bench.Attach(tileId));
    ListView& view = EntryRootView(bench);
    REQUIRE(bench.app.SetFocus(0, bench.app.GetRoot()));
    const auto selected = [&](uint32 index) noexcept {
        return tile.IsItemSelected(bench.items[index]);
    };

    REQUIRE(view.NavigateToIndex(0, 0));
    REQUIRE(bench.Update());
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadRight));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadRight));
    CHECK(selected(2));
    CHECK(!EntryListTakesNavigation(bench, FocusDirection::Right));
    CHECK(selected(2));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(selected(5));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadLeft));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadLeft));
    CHECK(selected(3));
    CHECK(!EntryListTakesNavigation(bench, FocusDirection::Left));
    CHECK(selected(3));

    // wrap이면 줄 끝 좌우가 앞뒤 줄로 넘어간다.
    tile.SetWrapHorizontalNavigation(true);
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadLeft));
    CHECK(selected(2));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadRight));
    CHECK(selected(3));

    // 첫 줄에서 위는 처리하지 않는다.
    REQUIRE(view.NavigateToIndex(1, 0));
    REQUIRE(bench.Update());
    CHECK(!EntryListTakesNavigation(bench, FocusDirection::Up));
    CHECK(selected(1));

    // 들쭉날쭉한 마지막 줄: 28(10째 줄)에서 아래는 31이 없어 마지막 항목 30으로, 그 뒤 아래는
    // 처리하지 않는다.
    REQUIRE(view.NavigateToIndex(28, 0));
    REQUIRE(bench.Update());
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(selected(PadTileItems - 1));
    CHECK(!EntryListTakesNavigation(bench, FocusDirection::Down));
    CHECK(selected(PadTileItems - 1));
    tile.ReleaseElements();
    bench.app.SetRoot({});
}

// 트리의 패드 이동은 보이는 순서를 따른다(53.7.5절 6항 a): 펼친 뿌리 아래로는 자식으로 내려가고,
// 접으면 자식을 건너뛰어 다음 뿌리로 간다.
TEST(UiWidget_TreePadNavigation) {
    constexpr uint32 PadTreeRoots = 3;
    constexpr uint32 PadTreeChildren = 2;
    EntryListBench bench;
    REQUIRE(bench.Build(4213));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    const ObjectHandle treeId = bench.MakeList<TreeViewWidget>(FixtureEntryClass());
    REQUIRE(!treeId.IsNull());
    REQUIRE(bench.AddItems(treeId, PadTreeRoots));
    Array<ObjectHandle> children(bench.allocator);
    for (uint32 i = 0; i < PadTreeChildren; ++i) {
        auto child =
            bench.objects->NewObject<SpacerWidget>(access, GeneratedType<SpacerWidget>::Id());
        REQUIRE(child);
        REQUIRE(children.TryPushBack(child.Value().Handle()));
        auto pinned = bench.objects->TryPin<Object>(access, child.Value().Handle());
        REQUIRE(pinned);
        REQUIRE(bench.roots.TryPushBack(Move(pinned.Value())));
    }

    auto treeBorrow = bench.objects->ResolveForWrite<TreeViewWidget>(access, treeId);
    REQUIRE(treeBorrow);
    TreeViewWidget& tree = *treeBorrow.Value().Get().Value();
    const ObjectHandle parent = bench.items[0];
    tree.SetOnGetItemChildren(TreeViewWidget::GetItemChildren::CreateLambda(
        [&](ObjectRegistry&, ObjectHandle item, Array<ObjectHandle>& out) noexcept {
            if (item == parent) {
                for (const ObjectHandle child : children) {
                    if (auto pushed = out.TryPushBack(child); !pushed) {
                        return pushed;
                    }
                }
            }

            return Result<void>::Success();
        }));
    REQUIRE(bench.Attach(treeId));
    ListView& view = EntryRootView(bench);
    REQUIRE(bench.app.SetFocus(0, bench.app.GetRoot()));
    REQUIRE(tree.SetItemExpansion(parent, true));
    REQUIRE(bench.Update());

    REQUIRE(view.NavigateToIndex(0, 0));
    REQUIRE(bench.Update());
    CHECK(tree.IsItemSelected(parent));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(tree.IsItemSelected(children[0]));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(tree.IsItemSelected(children[1]));
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(tree.IsItemSelected(bench.items[1]));

    // 접으면 자식을 건너뛴다.
    REQUIRE(tree.SetItemExpansion(parent, false));
    REQUIRE(bench.Update());
    REQUIRE(view.NavigateToIndex(0, 0));
    REQUIRE(bench.Update());
    CHECK(PressEntryPad(bench, input::GamepadButton::DPadDown));
    CHECK(tree.IsItemSelected(bench.items[1]));
    tree.ReleaseElements();
    bench.app.SetRoot({});
}

} // namespace rocks::ui
