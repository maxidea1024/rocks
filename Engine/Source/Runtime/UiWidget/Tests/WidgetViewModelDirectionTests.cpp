#include "ViewModelTestSupport.h"
#include "WarningCapture.h"
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>

// ViewModel 결합 방향·재귀·스레드
// 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.2절 7항 — UH1b1).
namespace rocks::ui {

namespace {

// asset 트리 root(VerticalBox)에 type의 name Widget을 더한다.
ObjectHandle ViewModelDirectionAdd(ViewModelBench& bench, ObjectHandle asset, ObjectHandle column,
                                   TypeId type, StringView name) noexcept {
    const ObjectHandle made = ViewModelConstruct(bench, asset, type, name, false);
    auto panel = bench.objects.ResolveForWrite<VerticalBoxWidget>(bench.access, column);
    if (made.IsNull() || !panel || !panel.Value().Get().Value()->AddChild(bench.objects, made)) {
        return {};
    }

    return made;
}

// 인스턴스 트리의 name CheckBox가 Check된 상태인지다.
bool ViewModelDirectionChecked(ViewModelBench& bench, const UserWidget& screen,
                               StringView name) noexcept {
    return ViewModelIsChecked(bench, ViewModelFind(bench, screen, name));
}

// 인스턴스 트리의 name CheckBox를 바꾼다.
void ViewModelDirectionCheck(ViewModelBench& bench, const UserWidget& screen, StringView name,
                             bool checked) noexcept {
    auto box = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access,
                                                             ViewModelFind(bench, screen, name));
    if (box) {
        box.Value().Get().Value()->SetChecked(checked);
    }
}

// display 하나와 Manual 정의 Model(CheckBox)에 sourceField → targetField 결합(mode) 하나를 둔
// 에셋의 Compile 오류다(성공이면 None). code에는 진단 코드를 적는다.
ErrorCode
ViewModelDirectionCompileError(ViewModelBench& bench, Allocator& allocator, StringView sourceField,
                               StringView targetField,
                               ViewModelBindingMode mode = ViewModelBindingMode::OneWayToSource,
                               WidgetCompileDiagnosticCode* code = nullptr) noexcept {
    const ViewModelOneDisplay made = ViewModelMakeOneDisplay(bench);
    if (made.display.IsNull() || made.data.IsNull() ||
        !ViewModelDefine<CheckBoxWidget>(bench, made.data, ViewModelTestId(1), "Model",
                                         ViewModelCreation::Manual)) {
        return ErrorCode::NotFound;
    }

    auto bound = ViewModelBind(bench, made.data,
                               {.id = ViewModelTestId(2),
                                .source = ViewModelTestId(1),
                                .sourceField = ViewModelField(bench, made.display, sourceField),
                                .widget = ViewModelStableId(bench, made.display),
                                .targetField = ViewModelField(bench, made.display, targetField),
                                .mode = mode});
    if (!bound) {
        return bound.Error();
    }

    WidgetCompileDiagnostic diagnostic(allocator);
    auto compiled = ViewModelCompile(bench, made.asset, allocator, &diagnostic);
    if (code != nullptr) {
        *code = diagnostic.code;
    }

    return compiled ? ErrorCode::None : compiled.Error();
}

// body를 다른 스레드에서 한 번 돌리고 끝날 때까지 기다린다.
template <class Body>
bool ViewModelDirectionRunElsewhere(Body& body) noexcept {
    platform::Thread thread;
    if (thread.Start([](void* context) noexcept { (*static_cast<Body*>(context))(); }, &body) !=
        platform::ThreadStatus::Success) {
        return false;
    }

    return thread.Join() == platform::ThreadStatus::Success;
}

} // namespace

// 방향 넷: OneTime은 Construct 때 한 번, OneWay는 모델 → 대상, TwoWay는 양쪽(메아리 없이 모델 통지
// 한 번), OneWayToSource는 Construct 때 실행하지 않고 대상 → 모델만이다(UE
// MVVMViewBlueprintCompiler.cpp 3428행 — 첫 실행은 → 대상 결합만).
TEST(UiWidget_ViewModelDirectionsMoveValuesEachWay) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle column =
        ViewModelConstruct(bench, asset, GeneratedType<VerticalBoxWidget>::Id(), "column", true);
    REQUIRE(!column.IsNull());
    const StringView names[] = {"once", "follow", "both", "report"};
    const ViewModelBindingMode modes[] = {
        ViewModelBindingMode::OneTime, ViewModelBindingMode::OneWay, ViewModelBindingMode::TwoWay,
        ViewModelBindingMode::OneWayToSource};
    ObjectHandle widgets[4];
    for (usize index = 0; index < 4; ++index) {
        widgets[index] = ViewModelDirectionAdd(bench, asset, column,
                                               GeneratedType<CheckBoxWidget>::Id(), names[index]);
        REQUIRE(!widgets[index].IsNull());
    }

    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!data.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelTestId(101), "Model",
                                            ViewModelCreation::Manual));
    const Guid checked = ViewModelField(bench, widgets[0], "checked");
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(ViewModelBind(bench, data,
                              {.id = ViewModelTestId(102 + index),
                               .source = ViewModelTestId(101),
                               .sourceField = checked,
                               .widget = ViewModelStableId(bench, widgets[index]),
                               .targetField = checked,
                               .mode = modes[index]}));
    }

    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "DirectionScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle model = ViewModelMakeBox(bench, keep, true);
    REQUIRE(!model.IsNull());
    REQUIRE(screen.SetViewModel(bench.objects, "Model", model));
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    CHECK(ViewModelDirectionChecked(bench, screen, "once"));
    CHECK(ViewModelDirectionChecked(bench, screen, "follow"));
    CHECK(ViewModelDirectionChecked(bench, screen, "both"));
    // OneWayToSource는 첫 실행이 없다 — 대상도 모델도 그대로다.
    CHECK(!ViewModelDirectionChecked(bench, screen, "report"));
    CHECK(ViewModelIsChecked(bench, model));
    // OneWay 하나·TwoWay 둘·OneWayToSource 하나다(OneTime은 구독이 없다).
    CHECK(ViewModelActive(bench, screen) == 4);

    int32 notifies = 0;
    auto counted =
        bench.objects.TrySubscribe(bench.access, model, NotifyTarget{checked},
                                   FieldChangeDelegate::CreateLambda(
                                       [&notifies](ObjectHandle, Guid) noexcept { ++notifies; }));
    REQUIRE(counted);
    auto box = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, model);
    REQUIRE(box);
    box.Value().Get().Value()->SetChecked(false);
    CHECK(notifies == 1);
    CHECK(ViewModelDirectionChecked(bench, screen, "once"));
    CHECK(!ViewModelDirectionChecked(bench, screen, "follow"));
    CHECK(!ViewModelDirectionChecked(bench, screen, "both"));
    CHECK(!ViewModelDirectionChecked(bench, screen, "report"));

    // TwoWay 대상 변경은 모델에 한 번 쓰고 되돌아오지 않는다.
    ViewModelDirectionCheck(bench, screen, "both", true);
    CHECK(notifies == 2);
    CHECK(ViewModelIsChecked(bench, model));
    CHECK(ViewModelDirectionChecked(bench, screen, "follow"));
    CHECK(!ViewModelDirectionChecked(bench, screen, "report"));

    // OneWayToSource 대상 변경은 모델에 쓴다(같은 값이면 모델 통지가 없다).
    ViewModelDirectionCheck(bench, screen, "report", true);
    CHECK(notifies == 2);
    ViewModelDirectionCheck(bench, screen, "report", false);
    CHECK(notifies == 3);
    CHECK(!ViewModelIsChecked(bench, model));
    CHECK(!ViewModelDirectionChecked(bench, screen, "follow"));
    CHECK(!ViewModelDirectionChecked(bench, screen, "both"));
    CHECK(ViewModelDirectionChecked(bench, screen, "once"));
    CHECK(warnings.UiWarnings() == 0);
    CHECK(bench.objects.Unsubscribe(bench.access, counted.Value()));
    screen.ReleaseElements();
    CHECK(ViewModelActive(bench, screen) == 0);
}

// OneWayToSource 검사: 대상 필드가 Notify가 아니면 InvalidArgument, 소스에 쓸 수 없으면
// Unsupported다. 소스 Notify는 요구하지 않는다(53.5.2절 7항). 위젯 소스는 setter로 쓴다.
TEST(UiWidget_ViewModelToSourceChecksAndWidgetSource) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    CHECK(ViewModelDirectionCompileError(bench, allocator, "checked", "checked") ==
          ErrorCode::None);
    // indeterminate는 Notify도 setter도 없다. 둘 다 방향 위반 RUI1016이다(53.5.3절 5항).
    WidgetCompileDiagnosticCode code = WidgetCompileDiagnosticCode::None;
    CHECK(ViewModelDirectionCompileError(bench, allocator, "checked", "indeterminate",
                                         ViewModelBindingMode::OneWayToSource,
                                         &code) == ErrorCode::InvalidArgument);
    CHECK(code == WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid);
    CHECK(ViewModelDirectionCompileError(bench, allocator, "indeterminate", "checked",
                                         ViewModelBindingMode::OneWayToSource,
                                         &code) == ErrorCode::Unsupported);
    CHECK(code == WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid);

    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle column =
        ViewModelConstruct(bench, asset, GeneratedType<VerticalBoxWidget>::Id(), "column", true);
    REQUIRE(!column.IsNull());
    const ObjectHandle mirror =
        ViewModelDirectionAdd(bench, asset, column, GeneratedType<CheckBoxWidget>::Id(), "mirror");
    const ObjectHandle report =
        ViewModelDirectionAdd(bench, asset, column, GeneratedType<CheckBoxWidget>::Id(), "report");
    REQUIRE(!mirror.IsNull() && !report.IsNull());
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!data.IsNull());
    const Guid checked = ViewModelField(bench, mirror, "checked");
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(111),
                           .sourceKind = ViewModelSourceKind::Widget,
                           .source = ViewModelStableId(bench, mirror),
                           .sourceField = checked,
                           .widget = ViewModelStableId(bench, report),
                           .targetField = checked,
                           .mode = ViewModelBindingMode::OneWayToSource}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "MirrorScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    // 대상 → 소스만 간다: report 변경은 mirror setter로 가고, mirror 변경은 report에 오지 않는다.
    ViewModelDirectionCheck(bench, screen, "report", true);
    CHECK(ViewModelDirectionChecked(bench, screen, "mirror"));
    ViewModelDirectionCheck(bench, screen, "mirror", false);
    CHECK(ViewModelDirectionChecked(bench, screen, "report"));
    ViewModelDirectionCheck(bench, screen, "report", false);
    ViewModelDirectionCheck(bench, screen, "report", true);
    CHECK(ViewModelDirectionChecked(bench, screen, "mirror"));
    CHECK(warnings.UiWarnings() == 0);
    screen.ReleaseElements();
}

// 소스 필드가 Notify가 아니면 OneWay·TwoWay는 RUI1015 ViewModelNotifyMissing이고(UE는 경고 뒤
// 한 번만 실행 — Rocks는 오류, 53.5.3절 3·5항), 같은 결합을 OneTime으로 적으면 성공한다.
TEST(UiWidget_ViewModelNotifyMissingDiagnostic) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    WidgetCompileDiagnosticCode code = WidgetCompileDiagnosticCode::None;
    for (const ViewModelBindingMode mode :
         {ViewModelBindingMode::OneWay, ViewModelBindingMode::TwoWay}) {
        code = WidgetCompileDiagnosticCode::None;
        CHECK(ViewModelDirectionCompileError(bench, allocator, "indeterminate", "checked", mode,
                                             &code) == ErrorCode::InvalidArgument);
        CHECK(code == WidgetCompileDiagnosticCode::ViewModelNotifyMissing);
    }

    CHECK(ViewModelDirectionCompileError(bench, allocator, "indeterminate", "checked",
                                         ViewModelBindingMode::OneTime) == ErrorCode::None);
    CHECK(WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode::ViewModelNotifyMissing) ==
          StringView("ViewModelNotifyMissing"));
    CHECK(WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid) ==
          StringView("ViewModelBindingModeInvalid"));
}

// 결합이 자기 자신을 다시 부르는 순환(a → b의 범위 자르기 → a)은 들어온 결합을 Warning 한 번 후
// 건너뛴다(UE View/MVVMView.cpp 816–828행). 값이 같아 멈추는 연쇄는 경고가 없다.
TEST(UiWidget_ViewModelRecursiveBindingWarnsOnce) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    constexpr float NarrowMaximum = 0.5f;
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle column =
        ViewModelConstruct(bench, asset, GeneratedType<VerticalBoxWidget>::Id(), "column", true);
    REQUIRE(!column.IsNull());
    const ObjectHandle wide =
        ViewModelDirectionAdd(bench, asset, column, GeneratedType<SliderWidget>::Id(), "wide");
    const ObjectHandle narrow =
        ViewModelDirectionAdd(bench, asset, column, GeneratedType<SliderWidget>::Id(), "narrow");
    REQUIRE(!wide.IsNull() && !narrow.IsNull());
    {
        auto slider = bench.objects.ResolveForWrite<SliderWidget>(bench.access, narrow);
        REQUIRE(slider);
        REQUIRE(slider.Value().Get().Value()->SetRange(0.0f, NarrowMaximum));
    }

    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!data.IsNull());
    const Guid value = ViewModelField(bench, wide, "value");
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(121),
                           .sourceKind = ViewModelSourceKind::Widget,
                           .source = ViewModelStableId(bench, wide),
                           .sourceField = value,
                           .widget = ViewModelStableId(bench, narrow),
                           .targetField = value}));
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(122),
                           .sourceKind = ViewModelSourceKind::Widget,
                           .source = ViewModelStableId(bench, narrow),
                           .sourceField = value,
                           .widget = ViewModelStableId(bench, wide),
                           .targetField = value}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "CycleScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    auto first = bench.objects.ResolveForWrite<SliderWidget>(bench.access,
                                                             ViewModelFind(bench, screen, "wide"));
    auto second = bench.objects.ResolveForWrite<SliderWidget>(
        bench.access, ViewModelFind(bench, screen, "narrow"));
    REQUIRE(first && second);
    CHECK(warnings.UiWarnings() == 0);
    // 결합 guard의 Warning이다(연결 층 CycleDetected가 아니다 — 53.5.4절 8항).
    warnings.Watch("UiWidget.ViewModel", "(recursive view model binding)");

    // wide 0.8 → narrow 0.5(자름) → wide 0.5 → wide 통지가 실행 중인 첫 결합에 다시 들어온다.
    REQUIRE(first.Value().Get().Value()->SetValue(0.8f));
    CHECK(first.Value().Get().Value()->Value() == NarrowMaximum);
    CHECK(second.Value().Get().Value()->Value() == NarrowMaximum);
    CHECK(warnings.UiWarnings() == 1);
    CHECK(warnings.Watched() == 1);

    // 자르지 않는 값은 되돌아온 쓰기가 같은 값이라 통지가 없다.
    REQUIRE(first.Value().Get().Value()->SetValue(0.2f));
    CHECK(second.Value().Get().Value()->Value() == 0.2f);
    CHECK(warnings.UiWarnings() == 1);
    screen.ReleaseElements();
}

// 다른 스레드는 모델 setter에 닿지 못한다(WrongThread) — 통지도 결합 실행도 없다(53.5.2절 5항).
TEST(UiWidget_ViewModelWorkerSetterIsRefused) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ViewModelOneDisplay made = ViewModelMakeOneDisplay(bench);
    REQUIRE(!made.display.IsNull() && !made.data.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, made.data, ViewModelTestId(131), "Model",
                                            ViewModelCreation::Manual));
    REQUIRE(ViewModelBind(bench, made.data,
                          {.id = ViewModelTestId(132),
                           .source = ViewModelTestId(131),
                           .sourceField = made.checked,
                           .widget = ViewModelStableId(bench, made.display),
                           .targetField = made.checked}));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "WorkerScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle model = ViewModelMakeBox(bench, keep, false);
    REQUIRE(!model.IsNull());
    REQUIRE(screen.SetViewModel(bench.objects, "Model", model));
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);

    ErrorCode refused = ErrorCode::None;
    auto body = [&]() noexcept {
        auto borrowed =
            bench.objects.ResolveForWrite<CheckBoxWidget>(bench.objects.OwnerAccess(), model);
        if (!borrowed) {
            refused = borrowed.Error();
            return;
        }

        borrowed.Value().Get().Value()->SetChecked(true);
    };
    REQUIRE(ViewModelDirectionRunElsewhere(body));
    CHECK(refused == ErrorCode::WrongThread);
    CHECK(!ViewModelIsChecked(bench, model));
    CHECK(!ViewModelDirectionChecked(bench, screen, "display"));
    CHECK(warnings.UiWarnings() == 0);
    screen.ReleaseElements();
}

} // namespace rocks::ui
