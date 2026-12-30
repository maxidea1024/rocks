#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiBudgetModels/BudgetCellModel.generated.h>
#include <UiBudgetModels/BudgetModelTypes.h>
#include <UiBudgetModels/BudgetStatusModel.generated.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::ui::budget {

namespace {

// 글자마다 고정 폭 클러스터 하나로 셰이핑한다(실제 글꼴 서비스 없이 Element 글을 본다).
class BudgetTestTextShaper final : public TextShaper {
public:
    Result<void> Shape(TextLabel& label, const Text& value, float size) noexcept override {
        TextPersistentView view;
        if (auto persisted = value.TryGetPersistentForm(view); !persisted) {
            return persisted;
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 0; index < view.source.ByteCount(); ++index) {
            if (auto pushed =
                    clusters.TryPushBack(text::TextCluster{.byteEnd = index + 1, .advance = size});
                !pushed) {
                return pushed;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    SystemAllocator allocator_;
};

} // namespace

// 칸 모델 setter가 결합된 Widget 값과 살아 있는 Element 글에 닿고, 같은 진행률은 다시 통지하지
// 않는다(Docs/Design/UiToolkit 51.10절 UG6c 7항 — GameWidget 장면의 title·value·progress 결합).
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
    auto shaper = SharedPtr<BudgetTestTextShaper>::TryMake(allocator);
    REQUIRE(shaper);
    widgets->SetTextShaper(shaper.Value());
    auto title = widgets->ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), "Title");
    auto label = widgets->ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), "Value");
    auto bar = widgets->ConstructWidget(objects, GeneratedType<ProgressBarWidget>::Id(), "Bar");
    REQUIRE(title && label && bar);
    // 살아 있는 Element를 먼저 만든다 — setter가 Element 글까지 다시 입히는지 본다.
    auto titleWidget = objects.ResolveForWrite<TextLabelWidget>(access, title.Value().Handle());
    auto valueWidget = objects.ResolveForWrite<TextLabelWidget>(access, label.Value().Handle());
    REQUIRE(titleWidget && valueWidget);
    auto titleElement = titleWidget.Value().Get().Value()->TakeElement(objects);
    auto valueElement = valueWidget.Value().Get().Value()->TakeElement(objects);
    REQUIRE(titleElement && valueElement);
    WidgetFieldBindings bindings(objects);
    const ObjectHandle source = model.Value().Handle();
    REQUIRE(bindings.Bind(source, "title", title.Value().Handle(),
                          WidgetSetter(&TextLabelWidget::SetText)));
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
    REQUIRE(cell.Value().Get().Value()->SetTitle(Text::FromValue("Unit 7")));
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
    CHECK(StaticElementCast<TextLabel>(*titleElement.Value()).GetText() == "Unit 7");
    CHECK(StaticElementCast<TextLabel>(*valueElement.Value()).GetText() == "42");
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
