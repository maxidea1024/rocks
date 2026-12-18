#include "ViewModelTestSupport.h"
#include "WarningCapture.h"
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>

// ViewModel 결합 실행 시점 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md
// 53.5.2절 8항 — UH1b2). 지연·매 프레임 결합은 UserWidget Element가 붙은 Application의 배치 전
// 대기열(PrepareLayout 시작)에서 돈다. 시험은 UserWidget 빌림을 배치 전에 놓는다(대기열 항목이
// UserWidget·확장을 다시 빌린다).
namespace rocks::ui {

namespace {

constexpr Vec2 ViewModelTimingArea{200, 200};

// 칸(VerticalBox) 하나에 Widget을 더해 가며 결합을 거는 에셋이다.
struct ViewModelTimingAsset {
    explicit ViewModelTimingAsset(ViewModelBench& owner) noexcept : bench(owner) {
        asset = ViewModelMakeAsset(bench);
        column = ViewModelConstruct(bench, asset, GeneratedType<VerticalBoxWidget>::Id(), "column",
                                    true);
        data = ViewModelData(bench, asset);
    }

    bool IsValid() const noexcept {
        return !asset.IsNull() && !column.IsNull() && !data.IsNull();
    }

    ObjectHandle Add(TypeId type, StringView name) noexcept {
        const ObjectHandle made = ViewModelConstruct(bench, asset, type, name, false);
        auto panel = bench.objects.ResolveForWrite<VerticalBoxWidget>(bench.access, column);
        if (made.IsNull() || !panel ||
            !panel.Value().Get().Value()->AddChild(bench.objects, made)) {
            return {};
        }

        return made;
    }

    ViewModelBench& bench;
    ObjectHandle asset{};
    ObjectHandle column{};
    ObjectHandle data{};
};

// 만든 인스턴스와 그 Element다. UserWidget 빌림은 돌려주기 전에 놓는다.
struct ViewModelTimingScreen {
    RootRef<UserWidget> owner;
    SharedPtr<Element> element;
};

// compiled 인스턴스를 만들어 Model 소스(비면 두지 않음)를 주고 Element를 만든다.
bool ViewModelTimingMake(ViewModelBench& bench, const WidgetTemplate& compiled, StringView name,
                         ObjectHandle model, ViewModelTimingScreen& out) noexcept {
    auto instance = compiled.Instantiate(bench.objects, {}, name);
    if (!instance) {
        return false;
    }

    out.owner = Move(instance.Value());
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, out.owner.Handle());
    if (!screen) {
        return false;
    }

    if (!model.IsNull() &&
        !screen.Value().Get().Value()->SetViewModel(bench.objects, "Model", model)) {
        return false;
    }

    auto element = screen.Value().Get().Value()->TakeElement(bench.objects);
    if (!element) {
        return false;
    }

    out.element = Move(element.Value());
    return true;
}

// 인스턴스 트리의 name Widget이다(빌림은 안에서 끝난다).
ObjectHandle ViewModelTimingFind(ViewModelBench& bench, const ViewModelTimingScreen& screen,
                                 StringView name) noexcept {
    auto owner = bench.objects.Resolve<UserWidget>(bench.access, screen.owner.Handle());
    return owner ? ViewModelFind(bench, *owner.Value().Get().Value(), name) : ObjectHandle{};
}

bool ViewModelTimingChecked(ViewModelBench& bench, const ViewModelTimingScreen& screen,
                            StringView name) noexcept {
    return ViewModelIsChecked(bench, ViewModelTimingFind(bench, screen, name));
}

void ViewModelTimingSet(ViewModelBench& bench, ObjectHandle box, bool checked) noexcept {
    auto widget = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, box);
    if (widget) {
        widget.Value().Get().Value()->SetChecked(checked);
    }
}

// 인스턴스의 WidgetViewModels에 body(models)를 부른다(없으면 fallback).
template <class Body>
auto ViewModelTimingModels(ViewModelBench& bench, const ViewModelTimingScreen& screen,
                           Body&& body) noexcept {
    ObjectHandle extension{};
    {
        auto owner = bench.objects.Resolve<UserWidget>(bench.access, screen.owner.Handle());
        if (owner) {
            extension = owner.Value().Get().Value()->FindExtension(
                bench.objects, GeneratedType<WidgetViewModels>::Id());
        }
    }

    auto models = bench.objects.ResolveForWrite<WidgetViewModels>(bench.access, extension);
    return body(models ? models.Value().Get().Value() : nullptr);
}

usize ViewModelTimingPending(ViewModelBench& bench, const ViewModelTimingScreen& screen) noexcept {
    return ViewModelTimingModels(bench, screen, [](WidgetViewModels* models) noexcept {
        return models ? models->PendingDelayedCount() : IndexNone;
    });
}

// 붙인 루트 Overlay와 Application이다.
struct ViewModelTimingWindow {
    explicit ViewModelTimingWindow(Allocator& allocator) noexcept : app(allocator) {
        auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (made) {
            root = Move(made.Value());
            app.SetRoot(root);
        }
    }

    bool Attach(const SharedPtr<Element>& element) noexcept {
        return root && static_cast<bool>(root->TryAddChild(element));
    }

    void Detach(Element& element) noexcept {
        (void)root->RemoveChild(element);
    }

    bool Layout() noexcept {
        return static_cast<bool>(app.PrepareLayout(Geometry::Root(ViewModelTimingArea, {}), 1));
    }

    Application app;
    SharedPtr<Overlay> root;
};

// Model(CheckBox) 정의 하나와 그 checked를 names CheckBox에 executions로 거는 에셋을 Compile한다.
Result<WidgetTemplate> ViewModelTimingCompile(ViewModelBench& bench, Allocator& allocator,
                                              Span<const StringView> names,
                                              Span<const ViewModelExecution> executions) noexcept {
    ViewModelTimingAsset made(bench);
    if (!made.IsValid() || !ViewModelDefine<CheckBoxWidget>(bench, made.data, ViewModelTestId(201),
                                                            "Model", ViewModelCreation::Manual)) {
        return Result<WidgetTemplate>::Failure(ErrorCode::NotFound);
    }

    for (usize index = 0; index < names.Size(); ++index) {
        const ObjectHandle box = made.Add(GeneratedType<CheckBoxWidget>::Id(), names[index]);
        if (box.IsNull()) {
            return Result<WidgetTemplate>::Failure(ErrorCode::NotFound);
        }

        const Guid checked = ViewModelField(bench, box, "checked");
        auto bound = ViewModelBind(bench, made.data,
                                   {.id = ViewModelTestId(202 + index),
                                    .source = ViewModelTestId(201),
                                    .sourceField = checked,
                                    .widget = ViewModelStableId(bench, box),
                                    .targetField = checked,
                                    .execution = executions[index]});
        if (!bound) {
            return Result<WidgetTemplate>::Failure(bound.Error());
        }
    }

    return ViewModelCompile(bench, made.asset, allocator);
}

} // namespace

// 지연 결합은 통지가 여럿이어도 배치 전에 한 번, 그때 값으로 돈다(UE AddDelayedBinding). Auto는 한
// 필드 결합이라 즉시다(UE DelayedWhenSharedElseImmediate). Construct의 첫 실행은 지연이어도 바로다.
TEST(UiWidget_ViewModelDelayedRunsOnceBeforeLayout) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const StringView names[] = {"late", "auto"};
    const ViewModelExecution executions[] = {ViewModelExecution::Delayed, ViewModelExecution::Auto};
    auto compiled = ViewModelTimingCompile(bench, allocator, names, executions);
    REQUIRE(compiled);
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle model = ViewModelMakeBox(bench, keep, true);
    REQUIRE(!model.IsNull());
    ViewModelTimingScreen screen;
    REQUIRE(ViewModelTimingMake(bench, compiled.Value(), "DelayedScreen", model, screen));
    CHECK(ViewModelTimingChecked(bench, screen, "late"));
    CHECK(ViewModelTimingChecked(bench, screen, "auto"));
    ViewModelTimingWindow window(allocator);
    REQUIRE(window.Attach(screen.element));
    REQUIRE(window.Layout());

    const ObjectHandle late = ViewModelTimingFind(bench, screen, "late");
    const Guid checked = ViewModelField(bench, late, "checked");
    int32 lateNotifies = 0;
    auto counted = bench.objects.TrySubscribe(
        bench.access, late, NotifyTarget{checked},
        FieldChangeDelegate::CreateLambda(
            [&lateNotifies](ObjectHandle, Guid) noexcept { ++lateNotifies; }));
    REQUIRE(counted);
    ViewModelTimingSet(bench, model, false);
    ViewModelTimingSet(bench, model, true);
    ViewModelTimingSet(bench, model, false);
    CHECK(!ViewModelTimingChecked(bench, screen, "auto"));
    CHECK(ViewModelTimingChecked(bench, screen, "late"));
    CHECK(ViewModelTimingPending(bench, screen) == 1);
    CHECK(lateNotifies == 0);

    REQUIRE(window.Layout());
    CHECK(!ViewModelTimingChecked(bench, screen, "late"));
    CHECK(lateNotifies == 1);
    CHECK(ViewModelTimingPending(bench, screen) == 0);
    REQUIRE(window.Layout());
    CHECK(lateNotifies == 1);
    CHECK(warnings.UiWarnings() == 0);
    CHECK(bench.objects.Unsubscribe(bench.access, counted.Value()));
    window.Detach(*screen.element);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
    REQUIRE(owner);
    owner.Value().Get().Value()->ReleaseElements();
}

// 매 프레임 결합은 통지를 구독하지 않고 배치마다 한 번 소스 값을 쓴다 — 통지 없이 대상이 바뀌어도
// 다음 배치가 되돌린다. 트리에서 떼면 멈추고 다시 붙이면 다시 돈다.
TEST(UiWidget_ViewModelTickRunsEveryLayoutWhileAttached) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const StringView names[] = {"poll"};
    const ViewModelExecution executions[] = {ViewModelExecution::Tick};
    auto compiled = ViewModelTimingCompile(bench, allocator, names, executions);
    REQUIRE(compiled);
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle model = ViewModelMakeBox(bench, keep, true);
    REQUIRE(!model.IsNull());
    ViewModelTimingScreen screen;
    REQUIRE(ViewModelTimingMake(bench, compiled.Value(), "TickScreen", model, screen));
    CHECK(ViewModelTimingChecked(bench, screen, "poll"));
    {
        auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
        REQUIRE(owner);
        // Tick 결합은 구독하지 않는다.
        CHECK(ViewModelActive(bench, *owner.Value().Get().Value()) == 0);
    }

    ViewModelTimingWindow window(allocator);
    REQUIRE(window.Attach(screen.element));
    REQUIRE(window.Layout());
    const ObjectHandle poll = ViewModelTimingFind(bench, screen, "poll");
    // 모델이 바뀌어도 배치 전까지는 그대로다.
    ViewModelTimingSet(bench, model, false);
    CHECK(ViewModelTimingChecked(bench, screen, "poll"));
    REQUIRE(window.Layout());
    CHECK(!ViewModelTimingChecked(bench, screen, "poll"));

    // 대상을 직접 바꿔도 배치마다 소스 값으로 돌아온다.
    for (int32 frame = 0; frame < 3; ++frame) {
        ViewModelTimingSet(bench, poll, true);
        REQUIRE(window.Layout());
        CHECK(!ViewModelTimingChecked(bench, screen, "poll"));
    }

    // 뗀 동안은 돌지 않는다.
    window.Detach(*screen.element);
    ViewModelTimingSet(bench, poll, true);
    REQUIRE(window.Layout());
    REQUIRE(window.Layout());
    CHECK(ViewModelTimingChecked(bench, screen, "poll"));

    // 다시 붙이면 그 배치에서 돈다.
    REQUIRE(window.Attach(screen.element));
    REQUIRE(window.Layout());
    CHECK(!ViewModelTimingChecked(bench, screen, "poll"));
    CHECK(warnings.UiWarnings() == 0);
    window.Detach(*screen.element);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
    REQUIRE(owner);
    owner.Value().Get().Value()->ReleaseElements();
}

// 트리에 붙지 않은 위젯의 지연 결합은 기다리다가 FlushDelayed나 붙은 뒤 첫 배치에서 돈다.
// Destruct는 기다리는 결합을 버린다(UE RemoveDelayedBindings).
TEST(UiWidget_ViewModelDelayedWaitsOffTree) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const StringView names[] = {"late"};
    const ViewModelExecution executions[] = {ViewModelExecution::Delayed};
    auto compiled = ViewModelTimingCompile(bench, allocator, names, executions);
    REQUIRE(compiled);
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle model = ViewModelMakeBox(bench, keep, false);
    REQUIRE(!model.IsNull());
    ViewModelTimingScreen screen;
    REQUIRE(ViewModelTimingMake(bench, compiled.Value(), "OffTreeScreen", model, screen));
    ViewModelTimingWindow window(allocator);
    // 붙지 않은 채 배치가 돌아도 기다린다.
    ViewModelTimingSet(bench, model, true);
    REQUIRE(window.Layout());
    CHECK(!ViewModelTimingChecked(bench, screen, "late"));
    CHECK(ViewModelTimingPending(bench, screen) == 1);
    CHECK(ViewModelTimingModels(bench, screen, [&](WidgetViewModels* models) noexcept {
              return models ? models->FlushDelayed(bench.objects) : IndexNone;
          }) == 1);
    CHECK(ViewModelTimingChecked(bench, screen, "late"));
    CHECK(ViewModelTimingPending(bench, screen) == 0);

    ViewModelTimingSet(bench, model, false);
    CHECK(ViewModelTimingPending(bench, screen) == 1);
    REQUIRE(window.Attach(screen.element));
    REQUIRE(window.Layout());
    CHECK(!ViewModelTimingChecked(bench, screen, "late"));
    CHECK(ViewModelTimingPending(bench, screen) == 0);

    // 떼고 바꾼 뒤 Destruct하면 기다리던 결합은 버려진다.
    window.Detach(*screen.element);
    ViewModelTimingSet(bench, model, true);
    CHECK(ViewModelTimingPending(bench, screen) == 1);
    {
        auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
        REQUIRE(owner);
        owner.Value().Get().Value()->ReleaseElements();
    }

    CHECK(ViewModelTimingPending(bench, screen) == 0);
    CHECK(!ViewModelTimingChecked(bench, screen, "late"));
    CHECK(warnings.UiWarnings() == 0);
}

// 지연 결합이 부른 다른 인스턴스의 지연 결합은 같은 배치에 돈다. 이 배치에 이미 돈 결합으로
// 돌아오는 사슬은 다음 배치로 넘긴다(UE MVVMBindingSubsystem.cpp —
// AllDelayedBindingsExecutedThisFrame).
TEST(UiWidget_ViewModelDelayedChainsWithinOneLayout) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const StringView names[] = {"late"};
    const ViewModelExecution executions[] = {ViewModelExecution::Delayed};
    auto compiled = ViewModelTimingCompile(bench, allocator, names, executions);
    REQUIRE(compiled);
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle model = ViewModelMakeBox(bench, keep, false);
    REQUIRE(!model.IsNull());
    // first의 late를 second의 Model로 쓴다: model → first.late → second.late.
    ViewModelTimingScreen first;
    REQUIRE(ViewModelTimingMake(bench, compiled.Value(), "FirstScreen", model, first));
    const ObjectHandle relay = ViewModelTimingFind(bench, first, "late");
    REQUIRE(!relay.IsNull());
    ViewModelTimingScreen second;
    REQUIRE(ViewModelTimingMake(bench, compiled.Value(), "SecondScreen", relay, second));
    ViewModelTimingWindow window(allocator);
    REQUIRE(window.Attach(first.element));
    REQUIRE(window.Attach(second.element));
    REQUIRE(window.Layout());
    ViewModelTimingSet(bench, model, true);
    REQUIRE(window.Layout());
    CHECK(ViewModelTimingChecked(bench, first, "late"));
    CHECK(ViewModelTimingChecked(bench, second, "late"));
    CHECK(ViewModelTimingPending(bench, first) == 0);
    CHECK(ViewModelTimingPending(bench, second) == 0);
    window.Detach(*first.element);
    window.Detach(*second.element);
    ViewModelTimingScreen* const detached[] = {&second, &first};
    for (ViewModelTimingScreen* screen : detached) {
        auto owner =
            bench.objects.ResolveForWrite<UserWidget>(bench.access, screen->owner.Handle());
        REQUIRE(owner);
        owner.Value().Get().Value()->ReleaseElements();
    }

    // 한 인스턴스 안의 순환(wide → narrow 자르기 → wide)은 이 배치에 돈 결합으로 돌아와 다음
    // 배치에 돈다 — 재귀가 아니라 경고가 없다.
    ViewModelTimingAsset made(bench);
    REQUIRE(made.IsValid());
    const ObjectHandle wide = made.Add(GeneratedType<SliderWidget>::Id(), "wide");
    const ObjectHandle narrow = made.Add(GeneratedType<SliderWidget>::Id(), "narrow");
    REQUIRE(!wide.IsNull() && !narrow.IsNull());
    constexpr float NarrowMaximum = 0.5f;
    {
        auto slider = bench.objects.ResolveForWrite<SliderWidget>(bench.access, narrow);
        REQUIRE(slider);
        REQUIRE(slider.Value().Get().Value()->SetRange(0.0f, NarrowMaximum));
    }

    const Guid value = ViewModelField(bench, wide, "value");
    REQUIRE(ViewModelBind(bench, made.data,
                          {.id = ViewModelTestId(221),
                           .sourceKind = ViewModelSourceKind::Widget,
                           .source = ViewModelStableId(bench, wide),
                           .sourceField = value,
                           .widget = ViewModelStableId(bench, narrow),
                           .targetField = value,
                           .execution = ViewModelExecution::Delayed}));
    REQUIRE(ViewModelBind(bench, made.data,
                          {.id = ViewModelTestId(222),
                           .sourceKind = ViewModelSourceKind::Widget,
                           .source = ViewModelStableId(bench, narrow),
                           .sourceField = value,
                           .widget = ViewModelStableId(bench, wide),
                           .targetField = value,
                           .execution = ViewModelExecution::Delayed}));
    auto cycle = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(cycle);
    ViewModelTimingScreen loop;
    REQUIRE(ViewModelTimingMake(bench, cycle.Value(), "LoopScreen", {}, loop));
    REQUIRE(window.Attach(loop.element));
    REQUIRE(window.Layout());
    const ObjectHandle wideLive = ViewModelTimingFind(bench, loop, "wide");
    const ObjectHandle narrowLive = ViewModelTimingFind(bench, loop, "narrow");
    {
        auto slider = bench.objects.ResolveForWrite<SliderWidget>(bench.access, wideLive);
        REQUIRE(slider);
        REQUIRE(slider.Value().Get().Value()->SetValue(0.8f));
    }

    REQUIRE(window.Layout());
    // wide → narrow(0.5) → wide(0.5) — wide → narrow는 이 배치에 이미 돌아 다음 배치로 남는다.
    CHECK(ViewModelTimingPending(bench, loop) == 1);
    {
        auto first = bench.objects.Resolve<SliderWidget>(bench.access, wideLive);
        auto second = bench.objects.Resolve<SliderWidget>(bench.access, narrowLive);
        REQUIRE(first && second);
        CHECK(first.Value().Get().Value()->Value() == NarrowMaximum);
        CHECK(second.Value().Get().Value()->Value() == NarrowMaximum);
    }

    REQUIRE(window.Layout());
    CHECK(ViewModelTimingPending(bench, loop) == 0);
    CHECK(warnings.UiWarnings() == 0);
    window.Detach(*loop.element);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, loop.owner.Handle());
    REQUIRE(owner);
    owner.Value().Get().Value()->ReleaseElements();
}

} // namespace rocks::ui
