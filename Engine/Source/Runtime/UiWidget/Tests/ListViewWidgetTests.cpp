#include "../Private/Core/ObjectArrayField.h"
#include "WarningCapture.h"

#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Clock.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Lists/TileViewWidget.generated.h>
#include <UiWidget/Lists/WidgetListRowHeightMode.generated.h>
#include <UiFramework/Controls/Button.h>
#include <stdio.h>

namespace rocks::ui {

TEST(UiWidget_ObjectListKeepsSelectedObjectWhenInsertingBeforeIt) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 33});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto model = objects.NewObject<ListViewWidget>(access, GeneratedType<ListViewWidget>::Id());
    auto first = objects.NewObject<ButtonWidget>(access, GeneratedType<ButtonWidget>::Id());
    auto second = objects.NewObject<ButtonWidget>(access, GeneratedType<ButtonWidget>::Id());
    REQUIRE(model && first && second);
    auto borrow = objects.ResolveForWrite<ListViewWidget>(access, model.Value().Handle());
    REQUIRE(borrow);
    auto* list = borrow.Value().Get().Value();
    Application app(allocator);
    ObjectHandle bound{};
    REQUIRE(list->UseObjectItems(
        objects, ListViewWidget::CreateEntry::CreateLambda([](Allocator& storage) noexcept {
            return SharedPtr<Element>::TryMake(storage, storage);
        }),
        ListViewWidget::BindEntry::CreateLambda([&bound](Element&, ObjectHandle item) noexcept {
            bound = item;
            return Result<void>::Success();
        })));
    REQUIRE(list->AddItem(objects, second.Value().Handle()));
    auto view = list->TakeElement(objects);
    REQUIRE(view);
    app.SetRoot(view.Value());
    const auto area = Geometry::Root({100, 24}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(bound == second.Value().Handle());
    REQUIRE(list->SetSelectedItem(second.Value().Handle()));
    auto selected = list->SelectedKey();
    REQUIRE(selected);
    CHECK(list->SelectedItem() == second.Value().Handle());
    REQUIRE(list->InsertItem(objects, 0, first.Value().Handle()));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(list->SelectedKey());
    CHECK(list->FindItem(second.Value().Handle()).Value() == 1 &&
          *list->SelectedKey() == *selected);
    REQUIRE(list->ScrollObjectIntoView(second.Value().Handle()));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(bound == second.Value().Handle() && list->IsItemVisible(*selected));
    REQUIRE(list->RemoveItem(objects, second.Value().Handle()));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!list->SelectedKey() && list->Items().Size() == 1);
    app.SetRoot({});
}

namespace {

// 객체 배열 읽기 비용을 재는 원소 수와 반복 수다(UH3e4 — 견본 inventory와 같은 1만 항목).
constexpr usize ObjectArrayReadItems = 10000;
constexpr uint32 ObjectArrayReadPasses = 8;

// type의 도구 이름 name 필드 id다(없으면 빈 값).
Guid ListToolField(TypeRegistry& types, TypeId type, StringView name) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return {};
    }

    for (const auto& field : lease.Value().Schema().fields) {
        const Span<const char> tool = EffectiveToolName(field);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

} // namespace

// 객체 배열 필드 통째 읽기(목록 결합이 배열이 바뀔 때마다 부른다)는 1만 원소를 순서대로 준다.
// 가장 빠른 시간을 Info로 남긴다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md UH3e4
// 측정 — 시간은 판정하지 않는다).
TEST(UiWidget_ObjectArrayReadOfTenThousandItems) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 36});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto model = objects.NewObject<ListViewWidget>(access, GeneratedType<ListViewWidget>::Id());
    REQUIRE(model);
    Array<RootRef<ButtonWidget>> keep(allocator);
    Array<ObjectHandle> items(allocator);
    REQUIRE(keep.TryEnsureCapacity(ObjectArrayReadItems));
    REQUIRE(items.TryEnsureCapacity(ObjectArrayReadItems));
    for (usize index = 0; index < ObjectArrayReadItems; ++index) {
        auto item = objects.NewObject<ButtonWidget>(access, GeneratedType<ButtonWidget>::Id());
        REQUIRE(item);
        REQUIRE(items.TryPushBack(item.Value().Handle()));
        REQUIRE(keep.TryPushBack(Move(item.Value())));
    }

    {
        auto borrow = objects.ResolveForWrite<ListViewWidget>(access, model.Value().Handle());
        REQUIRE(borrow);
        REQUIRE(borrow.Value().Get().Value()->SetListItems(objects, items.View()));
    }

    const Guid field = ListToolField(types, GeneratedType<ListViewWidget>::Id(), "items");
    REQUIRE(field != Guid{});
    Array<ObjectHandle> read(allocator);
    uint64 best = NumericLimits<uint64>::Max();
    for (uint32 pass = 0; pass < ObjectArrayReadPasses; ++pass) {
        const uint64 begin = platform::MonotonicNanoseconds();
        REQUIRE(ReadObjectArrayField(objects, model.Value().Handle(), field, read));
        const uint64 elapsed = platform::MonotonicNanoseconds() - begin;
        best = elapsed < best ? elapsed : best;
    }

    REQUIRE(read.Size() == ObjectArrayReadItems);
    bool same = true;
    for (usize index = 0; index < ObjectArrayReadItems; ++index) {
        same = same && read[index] == items[index];
    }

    CHECK(same);
    // EngineTests에는 로그 출력이 없어 측정값은 표준 출력에 남긴다(판정에는 쓰지 않는다).
    printf("  reading %llu object array items took %llu us\n",
           static_cast<unsigned long long>(ObjectArrayReadItems),
           static_cast<unsigned long long>(best / 1000));
}

// 목록 막대 속성(38장)은 만든 목록에 가고 살아 있는 목록에도 바로 간다. 흐려짐 정책·잘못된
// 여백은 InvalidArgument다.
TEST(UiWidget_ListScrollBarProperties) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 34});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto model = objects.NewObject<ListViewWidget>(access, GeneratedType<ListViewWidget>::Id());
    REQUIRE(model);
    auto borrow = objects.ResolveForWrite<ListViewWidget>(access, model.Value().Handle());
    REQUIRE(borrow);
    auto* list = borrow.Value().Get().Value();
    REQUIRE(list->UseObjectItems(
        objects, ListViewWidget::CreateEntry::CreateLambda([](Allocator& storage) noexcept {
            return SharedPtr<Element>::TryMake(storage, storage);
        }),
        ListViewWidget::BindEntry::CreateLambda(
            [](Element&, ObjectHandle) noexcept { return Result<void>::Success(); })));
    CHECK(list->IsScrollbarShown() && list->GetScrollBarVisibility() == ScrollBarVisibility::Auto &&
          list->GetScrollBarPlacement() == ScrollBarPlacement::Reserve &&
          list->GetScrollbarPadding().x == DefaultMetricValue(ScrollBarPaddingMetric));
    CHECK(list->SetScrollBarVisibility(ScrollBarVisibility::OnHover).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(list->SetScrollbarPadding({-1, 0, 0, 0}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(list->SetScrollBarVisibility(ScrollBarVisibility::Always));
    list->SetScrollBarPlacement(ScrollBarPlacement::Overlay);
    REQUIRE(list->SetScrollbarPadding({1, 2, 3, 4}));
    auto view = list->TakeElement(objects);
    REQUIRE(view);
    auto& element = StaticElementCast<ListView>(*view.Value());
    CHECK(element.GetScrollBarVisibility() == ScrollBarVisibility::Always &&
          element.GetScrollBarPlacement() == ScrollBarPlacement::Overlay &&
          element.GetScrollbarPadding().z == 3.0f && element.IsScrollbarShown());
    list->SetShowScrollbar(false);
    CHECK(!element.IsScrollbarShown());
}

// 줄 높이 방식(51.10절 UG6c 5항)은 만든 목록과 살아 있는 목록 모두에 가고, 여러 열 타일 보기는
// Measured를 받지 않는다.
TEST(UiWidget_ListRowHeightModeReachesTheViewAndTilesRefuseMeasured) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 35});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto listRef = objects.NewObject<ListViewWidget>(access, GeneratedType<ListViewWidget>::Id());
    auto tileRef = objects.NewObject<TileViewWidget>(access, GeneratedType<TileViewWidget>::Id());
    REQUIRE(listRef && tileRef);
    auto listBorrow = objects.ResolveForWrite<ListViewWidget>(access, listRef.Value().Handle());
    auto tileBorrow = objects.ResolveForWrite<TileViewWidget>(access, tileRef.Value().Handle());
    REQUIRE(listBorrow && tileBorrow);
    auto* list = listBorrow.Value().Get().Value();
    auto* tile = tileBorrow.Value().Get().Value();
    const auto noItems = [&objects](ListViewWidget& widget) noexcept {
        return widget.UseObjectItems(
            objects, ListViewWidget::CreateEntry::CreateLambda([](Allocator& storage) noexcept {
                return SharedPtr<Element>::TryMake(storage, storage);
            }),
            ListViewWidget::BindEntry::CreateLambda(
                [](Element&, ObjectHandle) noexcept { return Result<void>::Success(); }));
    };
    REQUIRE(noItems(*list));
    REQUIRE(noItems(*tile));
    CHECK(list->RowHeightMode() == ListRowHeightMode::Fixed);
    REQUIRE(list->SetRowHeightMode(ListRowHeightMode::Measured));
    CHECK(tile->SetRowHeightMode(ListRowHeightMode::Measured).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(tile->RowHeightMode() == ListRowHeightMode::Fixed);
    CHECK(list->SetRowHeightMode(static_cast<ListRowHeightMode>(7)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(list->RowHeightMode() == ListRowHeightMode::Measured);
    auto view = list->TakeElement(objects);
    REQUIRE(view);
    auto& element = StaticElementCast<ListView>(*view.Value());
    CHECK(element.RowHeightMode() == ListRowHeightMode::Measured);
    REQUIRE(list->SetRowHeightMode(ListRowHeightMode::Fixed));
    CHECK(element.RowHeightMode() == ListRowHeightMode::Fixed);
    auto tileView = tile->TakeElement(objects);
    REQUIRE(tileView);
    CHECK(StaticElementCast<ListView>(*tileView.Value()).RowHeightMode() ==
          ListRowHeightMode::Fixed);
}

namespace {

// 항목 없는 객체 목록으로 둔다(Element를 만들 수 있게).
bool UseNoRowHeightItems(ObjectRegistry& objects, ListViewWidget& widget) noexcept {
    return static_cast<bool>(widget.UseObjectItems(
        objects, ListViewWidget::CreateEntry::CreateLambda([](Allocator& storage) noexcept {
            return SharedPtr<Element>::TryMake(storage, storage);
        }),
        ListViewWidget::BindEntry::CreateLambda(
            [](Element&, ObjectHandle) noexcept { return Result<void>::Success(); })));
}

} // namespace

// 줄 높이 방식(51.10절 UG6c 7항)은 저장·복원되고 Element를 다시 만들어도 남는다. setter를 거치지
// 않고 여러 열 타일 보기에 들어간 Measured는 Fixed로 읽고 한 번 알린다.
TEST(UiWidget_ListRowHeightModeSurvivesSaveLoadAndRebuild) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry source(allocator, types, {0x554957, 36});
    ObjectRegistry target(allocator, types, {0x554957, 37});
    Array<uint8> bytes(allocator);
    {
        const auto access = source.OwnerAccess();
        ObjectAccessScope scope(access);
        auto made = source.NewObject<ListViewWidget>(access, GeneratedType<ListViewWidget>::Id());
        REQUIRE(made);
        auto borrow = source.ResolveForWrite<ListViewWidget>(access, made.Value().Handle());
        REQUIRE(borrow);
        REQUIRE(borrow.Value().Get().Value()->SetRowHeightMode(ListRowHeightMode::Measured));
        auto saved = SaveObjectGraph(allocator, source, access, made.Value().Handle());
        REQUIRE(saved);
        bytes = Move(saved.Value());
    }

    {
        const auto access = target.OwnerAccess();
        ObjectAccessScope scope(access);
        auto loaded = LoadObjectGraph(allocator, target, types, access, bytes.View());
        REQUIRE(loaded);
        auto borrow = target.ResolveForWrite<ListViewWidget>(access, loaded.Value().Handle());
        REQUIRE(borrow);
        auto* list = borrow.Value().Get().Value();
        CHECK(list->RowHeightMode() == ListRowHeightMode::Measured);
        REQUIRE(UseNoRowHeightItems(target, *list));
        for (int round = 0; round < 2; ++round) {
            list->ReleaseElements();
            auto view = list->TakeElement(target);
            REQUIRE(view);
            CHECK(StaticElementCast<ListView>(*view.Value()).RowHeightMode() ==
                  ListRowHeightMode::Measured);
        }

        list->ReleaseElements();
    }

    const auto access = target.OwnerAccess();
    ObjectAccessScope scope(access);
    // 손으로 고친 애셋처럼 공개 전 객체의 초기값으로 넣는다(staged 쓰기는 ReadOnly·setter를 거치지
    // 않는다 — Object/PathTarget.h).
    ObjectHandle handle{};
    {
        ConstructionContext construction(target, access);
        auto staged = construction.Create<TileViewWidget>(GeneratedType<TileViewWidget>::Id());
        REQUIRE(staged);
        handle = staged.Value();
        const PathTarget stagedTile = PathTarget::Staged(construction, handle);
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(target, access, stagedTile, "rowHeightMode", path));
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<WidgetListRowHeightMode>::Id();
        value.signedInteger = static_cast<int64>(WidgetListRowHeightMode::Measured);
        REQUIRE(PathWrite(target, access, stagedTile, path.View(), value));
        REQUIRE(construction.Commit());
    }

    auto borrow = target.ResolveForWrite<TileViewWidget>(access, handle);
    REQUIRE(borrow);
    auto* tile = borrow.Value().Get().Value();
    CHECK(tile->RowHeightMode() == ListRowHeightMode::Measured);
    REQUIRE(UseNoRowHeightItems(target, *tile));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    auto view = tile->TakeElement(target);
    REQUIRE(view);
    CHECK(StaticElementCast<ListView>(*view.Value()).RowHeightMode() == ListRowHeightMode::Fixed);
    CHECK(warnings.UiWarnings() == 1);
    tile->ReleaseElements();
}

} // namespace rocks::ui
