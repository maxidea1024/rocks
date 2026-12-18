#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiBudgetModels/BudgetCellModel.generated.h>
#include <UiBudgetModels/BudgetModelTypes.h>
#include <UiBudgetModels/BudgetStatusModel.generated.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::ui::budget {

// 칸 모델 setter가 결합된 Widget 값에 닿고, 같은 진행률은 다시 통지하지
// 않는다(Docs/Design/UiToolkit 51.10절 UG6c 7항).
TEST(UiBudgetModels_CellModelSettersReachBoundWidgets) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    REQUIRE(RegisterBudgetModelTypes(registration));
    ObjectRegistry objects(allocator, types, {0x55424D, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto tree = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    auto model = objects.NewObject<BudgetCellModel>(access, GeneratedType<BudgetCellModel>::Id());
    REQUIRE(tree && model);
    auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, tree.Value().Handle());
    REQUIRE(treeBorrow);
    auto* widgets = treeBorrow.Value().Get().Value();
    auto label = widgets->ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), "Value");
    auto bar = widgets->ConstructWidget(objects, GeneratedType<ProgressBarWidget>::Id(), "Bar");
    REQUIRE(label && bar);
    WidgetFieldBindings bindings(objects);
    const ObjectHandle source = model.Value().Handle();
    REQUIRE(bindings.Bind(source, "value", label.Value().Handle(),
                          WidgetSetter(&TextLabelWidget::SetText)));
    uint32 progressCalls = 0;
    const auto setter = WidgetSetter(&ProgressBarWidget::SetValue);
    REQUIRE(
        bindings.Bind(source, "progress", bar.Value().Handle(),
                      WidgetFieldBindings::Setter::CreateLambda(
                          [&progressCalls, &setter](ObjectRegistry& registry, ObjectHandle target,
                                                    const FieldValue& value) noexcept {
                              ++progressCalls;
                              return setter.Execute(registry, target, value);
                          })));
    CHECK(progressCalls == 1);
    auto cell = objects.ResolveForWrite<BudgetCellModel>(access, source);
    REQUIRE(cell);
    REQUIRE(cell.Value().Get().Value()->SetValue(Text::FromValue("42")));
    REQUIRE(cell.Value().Get().Value()->SetProgress(0.25f));
    REQUIRE(cell.Value().Get().Value()->SetProgress(0.25f));
    CHECK(progressCalls == 2);
    auto text = objects.Resolve<TextLabelWidget>(access, label.Value().Handle());
    auto value = objects.Resolve<ProgressBarWidget>(access, bar.Value().Handle());
    REQUIRE(text && value);
    CHECK(text.Value().Get().Value()->GetText().SourcePattern() == "42");
    CHECK(value.Value().Get().Value()->Value() == 0.25f);
    CHECK(cell.Value().Get().Value()->Value().SourcePattern() == "42");
}

// 상태 모델 글이 결합된 글 Widget에 닿는다.
TEST(UiBudgetModels_StatusMessageReachesBoundLabel) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    REQUIRE(RegisterBudgetModelTypes(registration));
    ObjectRegistry objects(allocator, types, {0x55424D, 2});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto tree = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    auto model =
        objects.NewObject<BudgetStatusModel>(access, GeneratedType<BudgetStatusModel>::Id());
    REQUIRE(tree && model);
    auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, tree.Value().Handle());
    REQUIRE(treeBorrow);
    auto label = treeBorrow.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<TextLabelWidget>::Id(), "Status");
    REQUIRE(label);
    WidgetFieldBindings bindings(objects);
    REQUIRE(bindings.Bind(model.Value().Handle(), "message", label.Value().Handle(),
                          WidgetSetter(&TextLabelWidget::SetText)));
    auto status = objects.ResolveForWrite<BudgetStatusModel>(access, model.Value().Handle());
    REQUIRE(status);
    REQUIRE(status.Value().Get().Value()->SetMessage(Text::FromValue("Frame 3")));
    auto text = objects.Resolve<TextLabelWidget>(access, label.Value().Handle());
    REQUIRE(text);
    CHECK(text.Value().Get().Value()->GetText().SourcePattern() == "Frame 3");
}

} // namespace rocks::ui::budget
