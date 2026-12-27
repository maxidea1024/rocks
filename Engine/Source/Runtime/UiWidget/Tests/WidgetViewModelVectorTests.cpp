#include "ViewModelTestSupport.h"
#include "WarningCapture.h"
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixturePlayer.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureStats.generated.h>

// 칸 넷짜리 struct(LinearColor·Vec4) ViewModel 결합 시험이다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 6항 c): 색·여백이 첫 실행·통지·소스 교체·경로 끝
// 교체·지연 실행으로 위젯에 들어가고, Compile이 방향·Notify·대상·형식을 검사한다.
namespace rocks::ui {

namespace {

using ui_widget_fixture::ViewModelFixturePlayer;
using ui_widget_fixture::ViewModelFixtureStats;

// 결합·정의 id의 low 시작이다.
constexpr uint64 ViewModelVectorIdBase = 601;
constexpr Vec2 ViewModelVectorArea{200, 200};
constexpr LinearColor ViewModelVectorRed{0.8f, 0.1f, 0.2f, 1.0f};
constexpr LinearColor ViewModelVectorGreen{0.1f, 0.7f, 0.3f, 0.5f};
constexpr LinearColor ViewModelVectorBlue{0.2f, 0.3f, 0.9f, 0.25f};

bool ViewModelVectorRegister(ViewModelBench& bench) noexcept {
    return RegisterWidgetTypes(bench.modules) &&
           generated::UiWidgetTestFixtures::RegisterModuleTypes(bench.modules);
}

// 형식 type의 이름 name 필드 id다(없으면 빈 값).
Guid ViewModelVectorField(ViewModelBench& bench, TypeId type, StringView name) noexcept {
    auto lease = bench.types.Acquire(type);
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

Guid ViewModelVectorStatsField(ViewModelBench& bench, StringView name) noexcept {
    return ViewModelVectorField(bench, GeneratedType<ViewModelFixtureStats>::Id(), name);
}

// 새 Stats 모델이다(tone은 통지 없이 정한다). keep이 쥔다.
ObjectHandle ViewModelVectorStats(ViewModelBench& bench, Array<RootRef<Object>>& keep,
                                  LinearColor tone) noexcept {
    auto made =
        bench.objects.NewObject<Object>(bench.access, GeneratedType<ViewModelFixtureStats>::Id());
    if (!made) {
        return {};
    }

    const ObjectHandle handle = made.Value().Handle();
    auto stats = bench.objects.ResolveForWrite<ViewModelFixtureStats>(bench.access, handle);
    if (!stats) {
        return {};
    }

    stats.Value().Get().Value()->tone = tone;
    return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

// stats의 tone을 바꾸고 알린다.
bool ViewModelVectorSetTone(ViewModelBench& bench, ObjectHandle stats, LinearColor tone) noexcept {
    {
        auto model = bench.objects.ResolveForWrite<ViewModelFixtureStats>(bench.access, stats);
        if (!model) {
            return false;
        }

        model.Value().Get().Value()->tone = tone;
    }

    return static_cast<bool>(bench.objects.Notify(
        bench.access, stats, NotifyTarget{ViewModelVectorStatsField(bench, "tone")}));
}

// stats의 margin을 바꾸고 알린다.
bool ViewModelVectorSetMargin(ViewModelBench& bench, ObjectHandle stats, Vec4 margin) noexcept {
    {
        auto model = bench.objects.ResolveForWrite<ViewModelFixtureStats>(bench.access, stats);
        if (!model) {
            return false;
        }

        model.Value().Get().Value()->margin = margin;
    }

    return static_cast<bool>(bench.objects.Notify(
        bench.access, stats, NotifyTarget{ViewModelVectorStatsField(bench, "margin")}));
}

// player의 stats 참조를 바꾼다(통지가 난다).
bool ViewModelVectorSetStats(ViewModelBench& bench, ObjectHandle player,
                             ObjectHandle stats) noexcept {
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::ObjectReference;
    value.reference = stats;
    const PathStep step{
        ViewModelVectorField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "stats")};
    return static_cast<bool>(
        PathWrite(bench.objects, bench.access, player, PropertyPath{{&step, 1}}, value));
}

LinearColor ViewModelVectorTint(ViewModelBench& bench, ObjectHandle image) noexcept {
    auto widget = bench.objects.Resolve<ImageWidget>(bench.access, image);
    return widget ? widget.Value().Get().Value()->Tint() : LinearColor{};
}

// 테두리 위젯의 색과 여백이다.
struct ViewModelVectorBorder {
    LinearColor tint{};
    Vec4 padding{};
};

ViewModelVectorBorder ViewModelVectorReadBorder(ViewModelBench& bench,
                                                ObjectHandle border) noexcept {
    ViewModelVectorBorder read;
    auto widget = bench.objects.Resolve<BorderWidget>(bench.access, border);
    if (widget) {
        read.tint = widget.Value().Get().Value()->Tint();
        read.padding = widget.Value().Get().Value()->Padding();
    }

    return read;
}

// 인스턴스의 지연 결합을 지금 실행하고 그 수를 준다.
usize ViewModelVectorFlush(ViewModelBench& bench, ObjectHandle owner) noexcept {
    ObjectHandle extension{};
    {
        auto screen = bench.objects.Resolve<UserWidget>(bench.access, owner);
        if (!screen) {
            return IndexNone;
        }

        extension = screen.Value().Get().Value()->FindExtension(
            bench.objects, GeneratedType<WidgetViewModels>::Id());
    }

    auto models = bench.objects.ResolveForWrite<WidgetViewModels>(bench.access, extension);
    return models ? models.Value().Get().Value()->FlushDelayed(bench.objects) : IndexNone;
}

// 인스턴스 owner에 이름 name의 ViewModel을 넣는다(빌림은 안에서 끝난다).
bool ViewModelVectorSetModel(ViewModelBench& bench, ObjectHandle owner, StringView name,
                             ObjectHandle model) noexcept {
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, owner);
    return screen && static_cast<bool>(
                         screen.Value().Get().Value()->SetViewModel(bench.objects, name, model));
}

// 인스턴스 owner의 Element다. 받은 쪽이 ViewModelVectorRelease 뒤까지 쥔다(트리는 약하게만 쥔다).
SharedPtr<Element> ViewModelVectorTake(ViewModelBench& bench, ObjectHandle owner) noexcept {
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, owner);
    if (!screen) {
        return {};
    }

    auto taken = screen.Value().Get().Value()->TakeElement(bench.objects);
    return taken ? Move(taken.Value()) : SharedPtr<Element>{};
}

ObjectHandle ViewModelVectorFind(ViewModelBench& bench, ObjectHandle owner,
                                 StringView name) noexcept {
    auto screen = bench.objects.Resolve<UserWidget>(bench.access, owner);
    return screen ? ViewModelFind(bench, *screen.Value().Get().Value(), name) : ObjectHandle{};
}

usize ViewModelVectorActive(ViewModelBench& bench, ObjectHandle owner) noexcept {
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, owner);
    return screen ? ViewModelActive(bench, *screen.Value().Get().Value()) : IndexNone;
}

void ViewModelVectorRelease(ViewModelBench& bench, ObjectHandle owner) noexcept {
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, owner);
    if (screen) {
        screen.Value().Get().Value()->ReleaseElements();
    }
}

} // namespace

// 경로 결합(player.stats → tone)이 이미지 색을 바꾼다: 첫 실행, 통지 즉시, 끝 객체 교체(옛 객체의
// 통지는 무시), 빈 끝은 그대로, 다시 채우면 새 값. 같은 경로의 지연 결합(margin → 테두리 여백)은 끝
// 객체를 바꿔도 지연 실행 때 새 값이 된다.
TEST(UiWidget_ViewModelColorFollowsPath) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelVectorRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle frame =
        ViewModelConstruct(bench, asset, GeneratedType<BorderWidget>::Id(), "frame", true);
    const ObjectHandle swatch =
        ViewModelConstruct(bench, asset, GeneratedType<ImageWidget>::Id(), "swatch", false);
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!frame.IsNull() && !swatch.IsNull() && !data.IsNull());
    {
        auto border = bench.objects.ResolveForWrite<BorderWidget>(bench.access, frame);
        REQUIRE(border);
        REQUIRE(border.Value().Get().Value()->SetContent(bench.objects, swatch));
    }

    REQUIRE(ViewModelDefine<ViewModelFixturePlayer>(
        bench, data, ViewModelTestId(ViewModelVectorIdBase), "Player", ViewModelCreation::Manual));
    ViewModelBinding binding{.id = ViewModelTestId(ViewModelVectorIdBase + 1),
                             .source = ViewModelTestId(ViewModelVectorIdBase),
                             .sourceField = ViewModelVectorStatsField(bench, "tone"),
                             .widget = ViewModelStableId(bench, swatch),
                             .targetField = ViewModelField(bench, swatch, "tint")};
    binding.sourcePath[0] =
        ViewModelVectorField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "stats");
    REQUIRE(ViewModelBind(bench, data, binding));
    binding.id = ViewModelTestId(ViewModelVectorIdBase + 2);
    binding.sourceField = ViewModelVectorStatsField(bench, "margin");
    binding.widget = ViewModelStableId(bench, frame);
    binding.targetField = ViewModelField(bench, frame, "padding");
    binding.execution = ViewModelExecution::Delayed;
    REQUIRE(ViewModelBind(bench, data, binding));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);

    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle first = ViewModelVectorStats(bench, keep, ViewModelVectorRed);
    const ObjectHandle second = ViewModelVectorStats(bench, keep, ViewModelVectorGreen);
    auto player =
        bench.objects.NewObject<Object>(bench.access, GeneratedType<ViewModelFixturePlayer>::Id());
    REQUIRE(player && !first.IsNull() && !second.IsNull());
    const ObjectHandle model = player.Value().Handle();
    REQUIRE(ViewModelVectorSetStats(bench, model, first));
    constexpr Vec4 Margin{4, 3, 2, 1};
    REQUIRE(ViewModelVectorSetMargin(bench, second, Margin));

    auto instance = compiled.Value().Instantiate(bench.objects, {}, "ColorScreen");
    REQUIRE(instance);
    const ObjectHandle owner = instance.Value().Handle();
    REQUIRE(ViewModelVectorSetModel(bench, owner, "Player", model));
    const SharedPtr<Element> element = ViewModelVectorTake(bench, owner);
    REQUIRE(element);
    const ObjectHandle image = ViewModelVectorFind(bench, owner, "swatch");
    const ObjectHandle border = ViewModelVectorFind(bench, owner, "frame");
    // 결합마다 단계 구독 하나와 끝 구독 하나다.
    CHECK(ViewModelVectorActive(bench, owner) == 4);

    CHECK(ViewModelVectorTint(bench, image) == ViewModelVectorRed);
    REQUIRE(ViewModelVectorSetTone(bench, first, ViewModelVectorBlue));
    CHECK(ViewModelVectorTint(bench, image) == ViewModelVectorBlue);

    REQUIRE(ViewModelVectorSetStats(bench, model, second));
    CHECK(ViewModelVectorTint(bench, image) == ViewModelVectorGreen);
    // Construct의 첫 실행이 넣은 first의 여백(0)이다. 바뀐 끝의 여백은 지연 실행 때 온다.
    CHECK(ViewModelVectorReadBorder(bench, border).padding == Vec4{});
    CHECK(ViewModelVectorFlush(bench, owner) == 1);
    CHECK(ViewModelVectorReadBorder(bench, border).padding == Margin);
    REQUIRE(ViewModelVectorSetTone(bench, first, ViewModelVectorRed));
    CHECK(ViewModelVectorTint(bench, image) == ViewModelVectorGreen);

    REQUIRE(ViewModelVectorSetStats(bench, model, {}));
    CHECK(ViewModelVectorTint(bench, image) == ViewModelVectorGreen);
    REQUIRE(ViewModelVectorSetStats(bench, model, first));
    CHECK(ViewModelVectorTint(bench, image) == ViewModelVectorRed);
    ViewModelVectorRelease(bench, owner);
    CHECK(ViewModelVectorActive(bench, owner) == 0);
    CHECK(warnings.UiWarnings() == 0);
}

// 정의 필드에 바로 거는 결합 둘(색은 지연, 여백은 즉시)이다. 지연은 FlushDelayed에서 그때 값으로 한
// 번 돌고, 소스를 바꾸면 둘 다 새 값이 되며, setter가 거부한 음수 여백은 Warning과 옛 값이다.
TEST(UiWidget_ViewModelVectorDelayedAndMargin) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelVectorRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle frame =
        ViewModelConstruct(bench, asset, GeneratedType<BorderWidget>::Id(), "frame", true);
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!frame.IsNull() && !data.IsNull());
    REQUIRE(ViewModelDefine<ViewModelFixtureStats>(bench, data,
                                                   ViewModelTestId(ViewModelVectorIdBase), "Stats",
                                                   ViewModelCreation::Manual, true));
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(ViewModelVectorIdBase + 1),
                           .source = ViewModelTestId(ViewModelVectorIdBase),
                           .sourceField = ViewModelVectorStatsField(bench, "tone"),
                           .widget = ViewModelStableId(bench, frame),
                           .targetField = ViewModelField(bench, frame, "tint"),
                           .execution = ViewModelExecution::Delayed}));
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(ViewModelVectorIdBase + 2),
                           .source = ViewModelTestId(ViewModelVectorIdBase),
                           .sourceField = ViewModelVectorStatsField(bench, "margin"),
                           .widget = ViewModelStableId(bench, frame),
                           .targetField = ViewModelField(bench, frame, "padding")}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);

    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle first = ViewModelVectorStats(bench, keep, ViewModelVectorRed);
    const ObjectHandle second = ViewModelVectorStats(bench, keep, ViewModelVectorGreen);
    REQUIRE(!first.IsNull() && !second.IsNull());
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "MarginScreen");
    REQUIRE(instance);
    const ObjectHandle owner = instance.Value().Handle();
    REQUIRE(ViewModelVectorSetModel(bench, owner, "Stats", first));
    const SharedPtr<Element> element = ViewModelVectorTake(bench, owner);
    REQUIRE(element);
    const ObjectHandle border = ViewModelVectorFind(bench, owner, "frame");

    // Construct의 첫 실행은 지연 결합도 바로다.
    CHECK(ViewModelVectorReadBorder(bench, border).tint == ViewModelVectorRed);
    CHECK(ViewModelVectorReadBorder(bench, border).padding == Vec4{});

    constexpr Vec4 Margin{1, 2, 3, 4};
    REQUIRE(ViewModelVectorSetMargin(bench, first, Margin));
    CHECK(ViewModelVectorReadBorder(bench, border).padding == Margin);
    REQUIRE(ViewModelVectorSetTone(bench, first, ViewModelVectorGreen));
    REQUIRE(ViewModelVectorSetTone(bench, first, ViewModelVectorBlue));
    CHECK(ViewModelVectorReadBorder(bench, border).tint == ViewModelVectorRed);
    CHECK(ViewModelVectorFlush(bench, owner) == 1);
    CHECK(ViewModelVectorReadBorder(bench, border).tint == ViewModelVectorBlue);
    CHECK(warnings.UiWarnings() == 0);

    constexpr Vec4 Negative{-1, 0, 0, 0};
    REQUIRE(ViewModelVectorSetMargin(bench, first, Negative));
    CHECK(ViewModelVectorReadBorder(bench, border).padding == Margin);
    CHECK(warnings.UiWarnings() == 1);

    REQUIRE(ViewModelVectorSetModel(bench, owner, "Stats", second));
    CHECK(ViewModelVectorReadBorder(bench, border).tint == ViewModelVectorGreen);
    CHECK(ViewModelVectorReadBorder(bench, border).padding == Vec4{});
    ViewModelVectorRelease(bench, owner);
    CHECK(warnings.UiWarnings() == 1);
}

// OneTime 여백은 첫 값만 받고 통지를 따르지 않다가 소스를 바꾸면 다시 한 번 돈다. Tick 색은 통지
// 없이 배치마다 소스 값을 쓴다.
TEST(UiWidget_ViewModelVectorOneTimeAndTick) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelVectorRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle frame =
        ViewModelConstruct(bench, asset, GeneratedType<BorderWidget>::Id(), "frame", true);
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!frame.IsNull() && !data.IsNull());
    REQUIRE(ViewModelDefine<ViewModelFixtureStats>(bench, data,
                                                   ViewModelTestId(ViewModelVectorIdBase), "Stats",
                                                   ViewModelCreation::Manual, true));
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(ViewModelVectorIdBase + 1),
                           .source = ViewModelTestId(ViewModelVectorIdBase),
                           .sourceField = ViewModelVectorStatsField(bench, "margin"),
                           .widget = ViewModelStableId(bench, frame),
                           .targetField = ViewModelField(bench, frame, "padding"),
                           .mode = ViewModelBindingMode::OneTime}));
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(ViewModelVectorIdBase + 2),
                           .source = ViewModelTestId(ViewModelVectorIdBase),
                           .sourceField = ViewModelVectorStatsField(bench, "tone"),
                           .widget = ViewModelStableId(bench, frame),
                           .targetField = ViewModelField(bench, frame, "tint"),
                           .execution = ViewModelExecution::Tick}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);

    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle first = ViewModelVectorStats(bench, keep, ViewModelVectorRed);
    const ObjectHandle second = ViewModelVectorStats(bench, keep, ViewModelVectorGreen);
    REQUIRE(!first.IsNull() && !second.IsNull());
    constexpr Vec4 FirstMargin{1, 2, 3, 4};
    constexpr Vec4 SecondMargin{5, 6, 7, 8};
    REQUIRE(ViewModelVectorSetMargin(bench, first, FirstMargin));
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "TickScreen");
    REQUIRE(instance);
    const ObjectHandle owner = instance.Value().Handle();
    REQUIRE(ViewModelVectorSetModel(bench, owner, "Stats", first));
    const SharedPtr<Element> element = ViewModelVectorTake(bench, owner);
    REQUIRE(element);
    const ObjectHandle border = ViewModelVectorFind(bench, owner, "frame");
    CHECK(ViewModelVectorReadBorder(bench, border).padding == FirstMargin);
    CHECK(ViewModelVectorReadBorder(bench, border).tint == ViewModelVectorRed);
    // 둘 다 통지를 구독하지 않는다.
    CHECK(ViewModelVectorActive(bench, owner) == 0);

    Application app(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    REQUIRE(root.Value()->TryAddChild(element));
    const Geometry area = Geometry::Root(ViewModelVectorArea, {});
    REQUIRE(app.PrepareLayout(area, 1));
    REQUIRE(ViewModelVectorSetMargin(bench, first, SecondMargin));
    REQUIRE(ViewModelVectorSetTone(bench, first, ViewModelVectorBlue));
    CHECK(ViewModelVectorReadBorder(bench, border).tint == ViewModelVectorRed);
    REQUIRE(app.PrepareLayout(area, 1));
    CHECK(ViewModelVectorReadBorder(bench, border).tint == ViewModelVectorBlue);
    CHECK(ViewModelVectorReadBorder(bench, border).padding == FirstMargin);

    REQUIRE(ViewModelVectorSetMargin(bench, second, SecondMargin));
    REQUIRE(ViewModelVectorSetModel(bench, owner, "Stats", second));
    CHECK(ViewModelVectorReadBorder(bench, border).padding == SecondMargin);
    CHECK(warnings.UiWarnings() == 0);
    (void)root.Value()->RemoveChild(*element);
    ViewModelVectorRelease(bench, owner);
    app.Shutdown();
    CHECK(warnings.UiWarnings() == 0);
}

// Compile 검사: 방향은 OneWay·OneTime만, OneWay 소스는 Notify, 대상은 표에 있는 속성, 형식은 같아야
// 한다. OneTime은 Notify가 아닌 소스(다른 Border의 색)도 받는다.
TEST(UiWidget_ViewModelVectorCompileChecks) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelVectorRegister(bench));
    const auto compileWith = [&](TypeId targetType, StringView targetField, StringView sourceField,
                                 ViewModelBindingMode mode,
                                 WidgetCompileDiagnosticCode& code) noexcept {
        const ObjectHandle asset = ViewModelMakeAsset(bench);
        const ObjectHandle root =
            ViewModelConstruct(bench, asset, GeneratedType<BorderWidget>::Id(), "frame", true);
        const ObjectHandle target = ViewModelConstruct(bench, asset, targetType, "target", false);
        const ObjectHandle data = ViewModelData(bench, asset);
        if (root.IsNull() || target.IsNull() || data.IsNull()) {
            return ErrorCode::NotReady;
        }

        {
            auto frame = bench.objects.ResolveForWrite<BorderWidget>(bench.access, root);
            if (!frame || !frame.Value().Get().Value()->SetContent(bench.objects, target)) {
                return ErrorCode::NotReady;
            }
        }

        ViewModelBinding binding{.id = ViewModelTestId(ViewModelVectorIdBase + 1),
                                 .widget = ViewModelStableId(bench, target),
                                 .targetField = ViewModelField(bench, target, targetField),
                                 .mode = mode};
        if (sourceField == "tint") {
            binding.sourceKind = ViewModelSourceKind::Widget;
            binding.source = ViewModelStableId(bench, root);
            binding.sourceField = ViewModelField(bench, root, sourceField);
        } else {
            binding.source = ViewModelTestId(ViewModelVectorIdBase);
            binding.sourceField = ViewModelVectorStatsField(bench, sourceField);
        }

        if (!ViewModelDefine<ViewModelFixtureStats>(bench, data,
                                                    ViewModelTestId(ViewModelVectorIdBase), "Stats",
                                                    ViewModelCreation::Manual) ||
            !ViewModelBind(bench, data, binding)) {
            return ErrorCode::NotReady;
        }

        WidgetCompileDiagnostic diagnostic(allocator);
        auto compiled = ViewModelCompile(bench, asset, allocator, &diagnostic);
        code = diagnostic.code;
        return compiled ? ErrorCode::None : compiled.Error();
    };

    const TypeId image = GeneratedType<ImageWidget>::Id();
    const TypeId progress = GeneratedType<ProgressBarWidget>::Id();
    const struct {
        TypeId target;
        StringView targetField;
        StringView sourceField;
        ViewModelBindingMode mode;
        ErrorCode error;
        WidgetCompileDiagnosticCode code;
    } cases[] = {
        {image, "tint", "tone", ViewModelBindingMode::OneWay, ErrorCode::None,
         WidgetCompileDiagnosticCode::None},
        {image, "tint", "tone", ViewModelBindingMode::TwoWay, ErrorCode::InvalidArgument,
         WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid},
        {image, "tint", "tone", ViewModelBindingMode::OneWayToSource, ErrorCode::InvalidArgument,
         WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid},
        {image, "tint", "tint", ViewModelBindingMode::OneWay, ErrorCode::InvalidArgument,
         WidgetCompileDiagnosticCode::ViewModelNotifyMissing},
        {image, "tint", "tint", ViewModelBindingMode::OneTime, ErrorCode::None,
         WidgetCompileDiagnosticCode::None},
        {image, "tint", "margin", ViewModelBindingMode::OneWay, ErrorCode::TypeMismatch,
         WidgetCompileDiagnosticCode::BindingTypeMismatch},
        {progress, "fillColor", "tone", ViewModelBindingMode::OneWay, ErrorCode::Unsupported,
         WidgetCompileDiagnosticCode::BindingInvalid},
    };
    for (const auto& item : cases) {
        WidgetCompileDiagnosticCode code = WidgetCompileDiagnosticCode::None;
        CHECK(compileWith(item.target, item.targetField, item.sourceField, item.mode, code) ==
              item.error);
        CHECK(code == item.code);
    }
}

} // namespace rocks::ui
