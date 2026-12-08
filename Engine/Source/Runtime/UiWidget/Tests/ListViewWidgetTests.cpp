#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiFramework/Controls/Button.h>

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

} // namespace rocks::ui
