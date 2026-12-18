#include "WarningCapture.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Lists/TileViewWidget.generated.h>
#include <UiWidget/Lists/TreeViewWidget.generated.h>
#include <UiWidgetTestFixtures/ListEntryFixtureWidget.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>

namespace rocks::ui {

using ui_widget_fixture::ListEntryFixtureWidget;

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

} // namespace rocks::ui
