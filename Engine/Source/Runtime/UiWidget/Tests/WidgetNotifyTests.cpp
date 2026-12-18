#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiWidget/Binding/WidgetModelConnections.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Controls/RadialSliderWidget.generated.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Numeric/VectorInputBoxWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>

// 위젯 필드 통지 시험이다(Docs/Design/UiToolkit 40장 — CN5 UI 몫): 공개 setter·범위 자름·Element
// 사건이 Notify 필드를 알린다, 양방향 기본 역방향(경로 쓰기), 대상이 사라진 연결의 자동 해제,
// Notify가 아닌 소스 바인딩의 자산 컴파일 거부.
namespace rocks::ui {

namespace {

// 위젯 하나를 만들고 그 필드 통지 수를 센다.
struct NotifyBench {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration modules{types, allocator};
    UniquePtr<ObjectRegistry> objects;
    RootRef<WidgetTree> tree;

    bool Build(uint32 context) noexcept {
        if (!RegisterWidgetTypes(modules)) {
            return false;
        }

        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x4E4F5449, context});
        if (!made) {
            return false;
        }

        objects = Move(made.Value());
        auto root =
            objects->NewObject<WidgetTree>(objects->OwnerAccess(), GeneratedType<WidgetTree>::Id());
        if (!root) {
            return false;
        }

        tree = Move(root.Value());
        return true;
    }

    template <class T>
    Result<RootRef<Widget>> Make(StringView name) noexcept {
        auto borrowed = objects->ResolveForWrite<WidgetTree>(objects->OwnerAccess(), tree.Handle());
        if (!borrowed) {
            return Result<RootRef<Widget>>::Failure(borrowed.Error());
        }

        return borrowed.Value().Get().Value()->ConstructWidget(*objects, GeneratedType<T>::Id(),
                                                               name);
    }

    // object의 field(도구 이름) 통지 수를 센다.
    Result<FieldNotifyHandle> Count(ObjectHandle object, StringView field,
                                    uint32& counter) noexcept {
        PropertyPathBuffer path;
        auto parsed = ParsePropertyPath(*objects, objects->OwnerAccess(), object, field, path);
        if (!parsed) {
            return Result<FieldNotifyHandle>::Failure(parsed.Error());
        }

        return objects->TrySubscribe(objects->OwnerAccess(), object,
                                     NotifyTarget{path.steps[0].fieldId},
                                     FieldChangeDelegate::CreateLambda(
                                         [&counter](ObjectHandle, Guid) noexcept { ++counter; }));
    }
};

} // namespace

// 공개 setter·범위 자름이 Notify 필드를 알린다(벡터 성분 SetComponent, 원형 슬라이더 범위 자름,
// 슬라이더 범위 자름). 같은 값이면 알리지 않는다.
TEST(UiWidget_SettersAndRangeClampsNotifyFields) {
    NotifyBench bench;
    REQUIRE(bench.Build(1));
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    auto vector = bench.Make<VectorInputBoxWidget>("vector");
    auto radial = bench.Make<RadialSliderWidget>("radial");
    auto slider = bench.Make<SliderWidget>("slider");
    REQUIRE(vector && radial && slider);
    uint32 xChanges = 0;
    uint32 radialChanges = 0;
    uint32 sliderChanges = 0;
    REQUIRE(bench.Count(vector.Value().Handle(), "x", xChanges));
    REQUIRE(bench.Count(radial.Value().Handle(), "value", radialChanges));
    REQUIRE(bench.Count(slider.Value().Handle(), "value", sliderChanges));
    const auto access = bench.objects->OwnerAccess();

    constexpr float ComponentValue = 5.0f;
    auto vectorWidget =
        bench.objects->ResolveForWrite<VectorInputBoxWidget>(access, vector.Value().Handle());
    REQUIRE(vectorWidget);
    REQUIRE(vectorWidget.Value().Get().Value()->SetComponent(0, ComponentValue));
    CHECK(xChanges == 1);
    REQUIRE(vectorWidget.Value().Get().Value()->SetComponent(0, ComponentValue));
    CHECK(xChanges == 1);

    // 값 0.8에서 범위를 0–0.5로 줄이면 값이 0.5로 잘리고 알린다.
    constexpr float High = 0.8f;
    constexpr float NarrowMaximum = 0.5f;
    constexpr float Step = 0.1f;
    auto radialWidget =
        bench.objects->ResolveForWrite<RadialSliderWidget>(access, radial.Value().Handle());
    REQUIRE(radialWidget);
    REQUIRE(radialWidget.Value().Get().Value()->SetValue(High));
    CHECK(radialChanges == 1);
    REQUIRE(radialWidget.Value().Get().Value()->SetLimits(0, NarrowMaximum, Step));
    CHECK(radialChanges == 2 && radialWidget.Value().Get().Value()->Value() == NarrowMaximum);

    auto sliderWidget =
        bench.objects->ResolveForWrite<SliderWidget>(access, slider.Value().Handle());
    REQUIRE(sliderWidget);
    REQUIRE(sliderWidget.Value().Get().Value()->SetValue(High));
    CHECK(sliderChanges == 1);
    REQUIRE(sliderWidget.Value().Get().Value()->SetRange(0, NarrowMaximum));
    CHECK(sliderChanges == 2 && sliderWidget.Value().Get().Value()->Value() == NarrowMaximum);
    // 범위가 값을 자르지 않으면 알리지 않는다.
    REQUIRE(sliderWidget.Value().Get().Value()->SetRange(0, 1));
    CHECK(sliderChanges == 2);
}

// Element 사건(체크 상자 누름)도 Notify 필드를 알린다.
TEST(UiWidget_ElementEventsNotifyFields) {
    NotifyBench bench;
    REQUIRE(bench.Build(2));
    ObjectAccessScope scope(bench.objects->OwnerAccess());
    auto check = bench.Make<CheckBoxWidget>("check");
    REQUIRE(check);
    uint32 changes = 0;
    REQUIRE(bench.Count(check.Value().Handle(), "checked", changes));
    auto widget = bench.objects->ResolveForWrite<CheckBoxWidget>(bench.objects->OwnerAccess(),
                                                                 check.Value().Handle());
    REQUIRE(widget);
    auto element = widget.Value().Get().Value()->TakeElement(*bench.objects);
    REQUIRE(element);
    Application app(bench.allocator);
    app.SetRoot(element.Value());
    constexpr Vec2 Area{40, 20};
    constexpr Vec2 Inside{10, 10};
    REQUIRE(app.UpdatePaintCache(Geometry::Root(Area, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Down, Inside}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, Inside}));
    CHECK(widget.Value().Get().Value()->IsChecked() && changes == 1);
    app.SetRoot({});
    widget.Value().Get().Value()->ReleaseElements();
}

// 양방향 기본 역방향은 모델 필드 경로 쓰기다: 대상 위젯이 바뀌면 모델 필드가 따라오고, 모델이
// 바뀌면 대상이 따라온다(순환 없음). 연결이 사라지면 Registry 구독도 남지 않는다.
TEST(UiWidget_TwoWayDefaultReverseWritesModelPath) {
    NotifyBench bench;
    REQUIRE(bench.Build(3));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto model = bench.Make<EditableTextWidget>("model");
    auto target = bench.Make<CheckBoxWidget>("target");
    REQUIRE(model && target);
    PropertyPathBuffer readOnly;
    PropertyPathBuffer checked;
    REQUIRE(
        ParsePropertyPath(*bench.objects, access, model.Value().Handle(), "readOnly", readOnly));
    REQUIRE(ParsePropertyPath(*bench.objects, access, target.Value().Handle(), "checked", checked));
    {
        WidgetModelConnections links(bench.allocator, *bench.objects);
        REQUIRE(links.AddTwoWay(model.Value().Handle(), readOnly.steps[0].fieldId,
                                target.Value().Handle(), checked.steps[0].fieldId,
                                WidgetSetter(&CheckBoxWidget::SetChecked), {}));
        REQUIRE(links.Activate());
        auto box = bench.objects->ResolveForWrite<CheckBoxWidget>(access, target.Value().Handle());
        auto text =
            bench.objects->ResolveForWrite<EditableTextWidget>(access, model.Value().Handle());
        REQUIRE(box && text);
        box.Value().Get().Value()->SetChecked(true);
        CHECK(text.Value().Get().Value()->IsReadOnly());
        text.Value().Get().Value()->SetReadOnly(false);
        CHECK(!box.Value().Get().Value()->IsChecked());
        CHECK(bench.objects->Stats().notifiedObjects == 2);
    }

    CHECK(bench.objects->Stats().notifiedObjects == 0);
}

// 대상이 사라지면 다음 통지에서 그 연결을 지운다. 소스가 사라지면 연결 수에서 빠진다.
TEST(UiWidget_BindingsDropDeadTargetsAndSources) {
    NotifyBench bench;
    REQUIRE(bench.Build(4));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto source = bench.Make<SliderWidget>("source");
    auto target = bench.Make<ProgressBarWidget>("target");
    auto other = bench.Make<SliderWidget>("other");
    REQUIRE(source && target && other);
    WidgetFieldBindings bindings(*bench.objects);
    REQUIRE(bindings.Bind(source.Value().Handle(), "value", target.Value().Handle(),
                          WidgetSetter(&ProgressBarWidget::SetValue)));
    REQUIRE(bindings.Bind(other.Value().Handle(), "value", source.Value().Handle(),
                          WidgetSetter(&SliderWidget::SetValue)));
    CHECK(bindings.BindingCount() == 2);
    REQUIRE(bench.objects->RequestDestroy(access, target.Value().Handle()));
    constexpr float Next = 0.5f;
    auto slider = bench.objects->ResolveForWrite<SliderWidget>(access, source.Value().Handle());
    REQUIRE(slider);
    REQUIRE(slider.Value().Get().Value()->SetValue(Next));
    CHECK(bindings.BindingCount() == 1);
    REQUIRE(bench.objects->RequestDestroy(access, other.Value().Handle()));
    CHECK(bindings.BindingCount() == 0);
}

// Notify가 아닌 소스 필드의 단방향 바인딩은 자산 컴파일에서 막힌다(게시 뒤 구독 실패가 아니다).
TEST(UiWidget_AssetRejectsBindingFromPlainField) {
    NotifyBench bench;
    REQUIRE(bench.Build(5));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto assetRef = bench.objects->NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    auto modelRef =
        bench.objects->NewObject<CheckBoxWidget>(access, GeneratedType<CheckBoxWidget>::Id());
    REQUIRE(assetRef && modelRef);
    auto asset = bench.objects->ResolveForWrite<WidgetAsset>(access, assetRef.Value().Handle());
    REQUIRE(asset);
    auto* blueprint = asset.Value().Get().Value();
    REQUIRE(blueprint->Initialize(*bench.objects));
    auto tree = bench.objects->ResolveForWrite<WidgetTree>(access, blueprint->Tree());
    REQUIRE(tree);
    auto child = tree.Value().Get().Value()->ConstructWidget(
        *bench.objects, GeneratedType<CheckBoxWidget>::Id(), "display");
    REQUIRE(child);
    REQUIRE(tree.Value().Get().Value()->SetRoot(*bench.objects, child.Value().Handle()));
    auto widget = bench.objects->Resolve<Widget>(access, child.Value().Handle());
    REQUIRE(widget);
    PropertyPathBuffer indeterminate;
    PropertyPathBuffer enabled;
    REQUIRE(ParsePropertyPath(*bench.objects, access, modelRef.Value().Handle(), "indeterminate",
                              indeterminate));
    REQUIRE(ParsePropertyPath(*bench.objects, access, child.Value().Handle(), "enabled", enabled));
    auto data = blueprint->CreateExtension(*bench.objects, GeneratedType<ViewModelAssetData>::Id());
    REQUIRE(data);
    {
        auto models =
            bench.objects->ResolveForWrite<ViewModelAssetData>(access, data.Value().Handle());
        REQUIRE(models);
        constexpr Guid PlainModel{0x504C4E, 1};
        constexpr Guid PlainBinding{0x504C4E, 2};
        ViewModelDefinition definition(bench.allocator);
        definition.id = PlainModel;
        REQUIRE(definition.name.TryAssign("Model"));
        definition.type = GeneratedType<CheckBoxWidget>::Id();
        REQUIRE(models.Value().Get().Value()->AddDefinition(definition));
        REQUIRE(models.Value().Get().Value()->AddBinding(
            {.id = PlainBinding,
             .source = PlainModel,
             .sourceField = indeterminate.steps[0].fieldId,
             .widget = widget.Value().Get().Value()->StableId(),
             .targetField = enabled.steps[0].fieldId}));
    }

    WidgetCompileDiagnostic diagnostic(bench.allocator);
    auto compiled = blueprint->Compile(*bench.objects, bench.allocator, nullptr, &diagnostic);
    CHECK(!compiled && compiled.Error() == ErrorCode::InvalidArgument);
    CHECK(diagnostic.code == WidgetCompileDiagnosticCode::ViewModelNotifyMissing);
}

namespace {

// 할당 수를 세는 allocator다(구독 없는 통지 비용 — 51.8절 UG4b 2항).
class NotifyCountingAllocator final : public Allocator {
public:
    explicit NotifyCountingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        ++allocations;
        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    uint64 allocations = 0;

private:
    Allocator& inner_;
};

// setter를 부르는 횟수다.
constexpr uint32 NotifyCostCalls = 64;

} // namespace

// 구독 없는 Notify 필드 setter는 할당하지 않고, 다른 Widget의 같은 필드 구독자도 부르지 않는다
// (UV7 — 51.2절 UG4 행).
TEST(UiWidget_UnsubscribedNotifySettersDoNotAllocate) {
    SystemAllocator system;
    NotifyCountingAllocator counting(system);
    TypeRegistry types(system);
    ModuleRegistration modules(types, system);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(counting, types, ContextId{0x4E4F5449, 40});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto root = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(root);
    auto tree = objects.ResolveForWrite<WidgetTree>(access, root.Value().Handle());
    REQUIRE(tree);
    auto quiet = tree.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<ProgressBarWidget>::Id(), "Quiet");
    auto watched = tree.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<ProgressBarWidget>::Id(), "Watched");
    REQUIRE(quiet && watched);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(objects, access, watched.Value().Handle(), "value", path));
    uint32 calls = 0;
    auto subscribed = objects.TrySubscribe(
        access, watched.Value().Handle(), NotifyTarget{path.steps[0].fieldId},
        FieldChangeDelegate::CreateLambda([&calls](ObjectHandle, Guid) noexcept { ++calls; }));
    REQUIRE(subscribed);
    auto bar = objects.ResolveForWrite<ProgressBarWidget>(access, quiet.Value().Handle());
    REQUIRE(bar);
    // 첫 호출이 만들 수 있는 지연 상태를 빼고 센다.
    REQUIRE(bar.Value().Get().Value()->SetValue(0.5f));
    counting.allocations = 0;
    for (uint32 index = 0; index < NotifyCostCalls; ++index) {
        const float value = static_cast<float>(index % 10) / 10.0f;
        REQUIRE(bar.Value().Get().Value()->SetValue(value));
        REQUIRE(bar.Value().Get().Value()->SetFillColor(LinearColor(value, 0, 0, 1)));
    }

    CHECK(counting.allocations == 0);
    CHECK(calls == 0);
}

} // namespace rocks::ui
