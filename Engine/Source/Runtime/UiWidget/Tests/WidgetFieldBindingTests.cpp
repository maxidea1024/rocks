#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/Widget.generated.h>

namespace rocks::ui {

TEST(UiWidget_FieldBindingUpdatesLiveElementAfterNotificationAndDetaches) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 43});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto tree = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(tree);
    auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, tree.Value().Handle());
    REQUIRE(treeBorrow);
    auto* root = treeBorrow.Value().Get().Value();
    auto source = root->ConstructWidget(objects, GeneratedType<EditableTextWidget>::Id(), "model");
    auto target = root->ConstructWidget(objects, GeneratedType<CheckBoxWidget>::Id(), "display");
    REQUIRE(source);
    REQUIRE(target);

    const ObjectHandle model = source.Value().Handle();
    const ObjectHandle widget = target.Value().Handle();
    auto borrowed = objects.ResolveForWrite<CheckBoxWidget>(access, widget);
    REQUIRE(borrowed);
    auto* check = borrowed.Value().Get().Value();
    auto live = check->TakeElement(objects);
    REQUIRE(live);

    WidgetFieldBindings bindings(objects);
    auto subscription = bindings.Bind(model, "readOnly", widget, WidgetSetter(&Widget::SetEnabled));
    REQUIRE(subscription);
    CHECK(bindings.BindingCount() == 1);
    CHECK(!check->IsEnabled());
    CHECK(!live.Value()->IsEnabled());
    // 경로 쓰기는 Notify 필드 통지를 낸다(CN1b) — 묶인 활성이 따라온다.
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(objects, access, model, "readOnly", path));
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = true;
    REQUIRE(PathWrite(objects, access, model, path.View(), value));
    CHECK(live.Value()->IsEnabled());
    auto once =
        bindings.ApplyOnce(model, "readOnly", widget, WidgetSetter(&CheckBoxWidget::SetChecked));
    REQUIRE(once);
    CHECK(check->IsChecked());
    bindings.Unbind(subscription.Value());
    CHECK(bindings.BindingCount() == 0);
    value.boolean = false;
    REQUIRE(PathWrite(objects, access, model, path.View(), value));
    CHECK(live.Value()->IsEnabled());
    CHECK(check->IsChecked());
    auto mismatch =
        bindings.ApplyOnce(model, "text", widget, WidgetSetter(&CheckBoxWidget::SetChecked));
    REQUIRE(!mismatch);
    CHECK(mismatch.Error() == ErrorCode::TypeMismatch);
    // Notify가 아닌 필드는 묶을 수 없다(UE MVVM FieldNotify와 같다 — 40.2절).
    auto plain =
        bindings.Bind(model, "accessibleText", widget, WidgetSetter(&CheckBoxWidget::SetChecked));
    CHECK(!plain && plain.Error() == ErrorCode::InvalidArgument && bindings.BindingCount() == 0);

    auto callback = WidgetMethod(objects, widget, &CheckBoxWidget::SetChecked);
    callback.Execute(false);
    CHECK(!check->IsChecked());
}

// 위젯 setter 통지(40.1절): SliderWidget::SetValue가 묶인 진행 막대를 바꾸고, 같은 값이면 다시
// 적용하지 않는다. 묶음이 사라지면 구독이 남지 않는다.
TEST(UiWidget_WidgetSetterNotifiesBoundFieldsOnlyOnChange) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 44});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto tree = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(tree);
    auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, tree.Value().Handle());
    REQUIRE(treeBorrow);
    auto* root = treeBorrow.Value().Get().Value();
    auto source = root->ConstructWidget(objects, GeneratedType<SliderWidget>::Id(), "model");
    auto target = root->ConstructWidget(objects, GeneratedType<ProgressBarWidget>::Id(), "bar");
    REQUIRE(source && target);
    auto slider = objects.ResolveForWrite<SliderWidget>(access, source.Value().Handle());
    auto bar = objects.ResolveForWrite<ProgressBarWidget>(access, target.Value().Handle());
    REQUIRE(slider && bar);
    uint32 applied = 0;
    {
        WidgetFieldBindings bindings(objects);
        auto bound = bindings.Bind(
            source.Value().Handle(), "value", target.Value().Handle(),
            WidgetFieldBindings::Setter::CreateLambda([&applied](ObjectRegistry& registry,
                                                                 ObjectHandle handle,
                                                                 const FieldValue& value) noexcept {
                ++applied;
                return WidgetSetter(&ProgressBarWidget::SetValue).Execute(registry, handle, value);
            }));
        REQUIRE(bound);
        CHECK(applied == 1);
        constexpr float Next = 0.75f;
        REQUIRE(slider.Value().Get().Value()->SetValue(Next));
        CHECK(applied == 2 && bar.Value().Get().Value()->Value() == Next);
        REQUIRE(slider.Value().Get().Value()->SetValue(Next));
        CHECK(applied == 2);
    }

    // 묶음이 사라지면 Registry 구독이 남지 않고, 값을 바꿔도 부르지 않는다.
    CHECK(objects.Stats().notifiedObjects == 0);
    constexpr float Later = 0.25f;
    REQUIRE(slider.Value().Get().Value()->SetValue(Later));
    CHECK(applied == 2);
}

} // namespace rocks::ui
