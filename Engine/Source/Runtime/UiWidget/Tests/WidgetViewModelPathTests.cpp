#include "ViewModelTestSupport.h"
#include "WarningCapture.h"
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixturePlayer.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureScreen.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureStats.generated.h>

// ViewModel 긴 소스 경로 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md
// 53.5.3절 6항 — UH1c2). 결합 Player의 stats → health를 Slider value에 건다. 중간 객체(stats)가
// 바뀌면 끝 구독이 새 객체로 옮겨 가고, 옛 끝 필드 통지는 결합을 부르지 않는다.
namespace rocks::ui {

namespace {

using ui_widget_fixture::ViewModelFixturePlayer;
using ui_widget_fixture::ViewModelFixtureScreen;
using ui_widget_fixture::ViewModelFixtureStats;

constexpr Vec2 ViewModelPathArea{200, 200};
// 결합·정의 id의 low 시작이다.
constexpr uint64 ViewModelPathIdBase = 301;

// 형식 type의 이름 field의 필드 id다(없으면 빈 값).
Guid ViewModelPathField(ViewModelBench& bench, TypeId type, StringView name) noexcept {
    auto lease = bench.types.Acquire(type);
    if (!lease) {
        return {};
    }

    for (const auto& field : lease.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

// fixture 모델 객체를 만든다(keep이 쥔다).
ObjectHandle ViewModelPathNew(ViewModelBench& bench, Array<RootRef<Object>>& keep,
                              TypeId type) noexcept {
    auto made = bench.objects.NewObject<Object>(bench.access, type);
    if (!made) {
        return {};
    }

    const ObjectHandle handle = made.Value().Handle();
    return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

// object의 field에 value를 경로 쓰기로 쓴다(최상위 필드 통지가 난다 — CN1b).
bool ViewModelPathWrite(ViewModelBench& bench, ObjectHandle object, Guid field,
                        const FieldValue& value) noexcept {
    const PathStep step{field};
    return static_cast<bool>(
        PathWrite(bench.objects, bench.access, object, PropertyPath{{&step, 1}}, value));
}

bool ViewModelPathSetHealth(ViewModelBench& bench, ObjectHandle stats, float health) noexcept {
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::Float32;
    value.float32 = health;
    return ViewModelPathWrite(
        bench, stats,
        ViewModelPathField(bench, GeneratedType<ViewModelFixtureStats>::Id(), "health"), value);
}

// object(형식 type)의 객체 참조 field를 target으로 바꾼다.
bool ViewModelPathSetReference(ViewModelBench& bench, ObjectHandle object, TypeId type,
                               StringView field, ObjectHandle target) noexcept {
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::ObjectReference;
    value.reference = target;
    return ViewModelPathWrite(bench, object, ViewModelPathField(bench, type, field), value);
}

float ViewModelPathHealth(ViewModelBench& bench, ObjectHandle stats) noexcept {
    auto read = bench.objects.Resolve<ViewModelFixtureStats>(bench.access, stats);
    return read ? read.Value().Get().Value()->health : -1.0f;
}

// 결합 하나(Player의 path → health를 meter value에)를 가진 에셋의 재료다.
struct ViewModelPathAsset {
    explicit ViewModelPathAsset(ViewModelBench& owner) noexcept : bench(owner) {
        asset = ViewModelMakeAsset(bench);
        meter = ViewModelConstruct(bench, asset, GeneratedType<SliderWidget>::Id(), "meter", true);
        data = ViewModelData(bench, asset);
    }

    bool IsValid() const noexcept {
        return !asset.IsNull() && !meter.IsNull() && !data.IsNull();
    }

    // Player 정의(Manual)와 결합을 더한다. path는 Player에서 읽는 단계 이름이다.
    Result<void> Bind(Span<const StringView> path, ViewModelBindingMode mode,
                      ViewModelExecution execution = ViewModelExecution::Immediate,
                      StringView field = "health") noexcept {
        if (auto defined = ViewModelDefine<ViewModelFixturePlayer>(
                bench, data, ViewModelTestId(ViewModelPathIdBase), "Player",
                ViewModelCreation::Manual);
            !defined) {
            return defined;
        }

        ViewModelBinding binding{.id = ViewModelTestId(ViewModelPathIdBase + 1),
                                 .source = ViewModelTestId(ViewModelPathIdBase),
                                 .sourceField = {},
                                 .widget = ViewModelStableId(bench, meter),
                                 .targetField = ViewModelField(bench, meter, "value"),
                                 .mode = mode,
                                 .execution = execution};
        // 빈 이름은 빈 칸이다(형식은 그대로 — 빈 칸 뒤 단계 시험).
        TypeId type = GeneratedType<ViewModelFixturePlayer>::Id();
        for (usize index = 0; index < path.Size(); ++index) {
            if (path[index].IsEmpty()) {
                continue;
            }

            binding.sourcePath[index] = ViewModelPathField(bench, type, path[index]);
            type = GeneratedType<ViewModelFixtureStats>::Id();
        }

        binding.sourceField = ViewModelPathField(bench, type, field);
        return ViewModelBind(bench, data, binding);
    }

    ViewModelBench& bench;
    ObjectHandle asset{};
    ObjectHandle meter{};
    ObjectHandle data{};
};

// 만든 인스턴스와 그 Element다(UserWidget 빌림은 돌려주기 전에 놓는다).
struct ViewModelPathScreen {
    RootRef<UserWidget> owner;
    SharedPtr<Element> element;
};

bool ViewModelPathMake(ViewModelBench& bench, const WidgetTemplate& compiled, StringView definition,
                       ObjectHandle model, ViewModelPathScreen& out) noexcept {
    auto instance = compiled.Instantiate(bench.objects, {}, "PathScreen");
    if (!instance) {
        return false;
    }

    out.owner = Move(instance.Value());
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, out.owner.Handle());
    if (!screen) {
        return false;
    }

    if (!model.IsNull() &&
        !screen.Value().Get().Value()->SetViewModel(bench.objects, definition, model)) {
        return false;
    }

    auto element = screen.Value().Get().Value()->TakeElement(bench.objects);
    if (!element) {
        return false;
    }

    out.element = Move(element.Value());
    return true;
}

ObjectHandle ViewModelPathMeter(ViewModelBench& bench, const ViewModelPathScreen& screen) noexcept {
    auto owner = bench.objects.Resolve<UserWidget>(bench.access, screen.owner.Handle());
    return owner ? ViewModelFind(bench, *owner.Value().Get().Value(), "meter") : ObjectHandle{};
}

float ViewModelPathValue(ViewModelBench& bench, const ViewModelPathScreen& screen) noexcept {
    auto slider =
        bench.objects.Resolve<SliderWidget>(bench.access, ViewModelPathMeter(bench, screen));
    return slider ? slider.Value().Get().Value()->Value() : -1.0f;
}

void ViewModelPathRelease(ViewModelBench& bench, ViewModelPathScreen& screen) noexcept {
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
    if (owner) {
        owner.Value().Get().Value()->ReleaseElements();
    }
}

usize ViewModelPathActive(ViewModelBench& bench, const ViewModelPathScreen& screen) noexcept {
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
    return owner ? ViewModelActive(bench, *owner.Value().Get().Value()) : IndexNone;
}

// Player 하나와 health가 다른 Stats 둘이다(Player.stats = first).
struct ViewModelPathModels {
    explicit ViewModelPathModels(ViewModelBench& bench, Allocator& allocator) noexcept
        : keep(allocator) {
        player = ViewModelPathNew(bench, keep, GeneratedType<ViewModelFixturePlayer>::Id());
        first = ViewModelPathNew(bench, keep, GeneratedType<ViewModelFixtureStats>::Id());
        second = ViewModelPathNew(bench, keep, GeneratedType<ViewModelFixtureStats>::Id());
        ready = !player.IsNull() && !first.IsNull() && !second.IsNull() &&
                ViewModelPathSetHealth(bench, first, 0.25f) &&
                ViewModelPathSetHealth(bench, second, 0.5f) &&
                ViewModelPathSetReference(
                    bench, player, GeneratedType<ViewModelFixturePlayer>::Id(), "stats", first);
    }

    Array<RootRef<Object>> keep;
    ObjectHandle player{};
    ObjectHandle first{};
    ObjectHandle second{};
    bool ready = false;
};

bool ViewModelPathRegister(ViewModelBench& bench) noexcept {
    return RegisterWidgetTypes(bench.modules) &&
           generated::UiWidgetTestFixtures::RegisterModuleTypes(bench.modules);
}

// 컨트롤러를 ViewModelFixtureScreen으로 두고 자기(Self) 소스의 세 단계 경로(player → stats →
// health) 결합 id를 meter value에 건다.
bool ViewModelSelfPathBind(ViewModelBench& bench, ViewModelPathAsset& made, uint64 id,
                           ViewModelBindingMode mode, ViewModelExecution execution) noexcept {
    const TypeId screenType = GeneratedType<ViewModelFixtureScreen>::Id();
    {
        auto asset = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, made.asset);
        if (!asset) {
            return false;
        }

        asset.Value().Get().Value()->SetController(ClassRef<UserWidget>(screenType));
    }

    ViewModelBinding binding{.id = ViewModelTestId(id),
                             .sourceKind = ViewModelSourceKind::Self,
                             .sourceField = ViewModelPathField(
                                 bench, GeneratedType<ViewModelFixtureStats>::Id(), "health"),
                             .widget = ViewModelStableId(bench, made.meter),
                             .targetField = ViewModelField(bench, made.meter, "value"),
                             .mode = mode,
                             .execution = execution};
    binding.sourcePath[0] = ViewModelPathField(bench, screenType, "player");
    binding.sourcePath[1] =
        ViewModelPathField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "stats");
    return static_cast<bool>(ViewModelBind(bench, made.data, binding));
}

// 화면 인스턴스를 만들어 Construct 전에 컨트롤러의 player를 채우고 요소를 꺼낸다.
bool ViewModelSelfPathMake(ViewModelBench& bench, const WidgetTemplate& compiled,
                           ObjectHandle player, ViewModelPathScreen& out) noexcept {
    auto instance = compiled.Instantiate(bench.objects, {}, "SelfPathScreen");
    if (!instance) {
        return false;
    }

    out.owner = Move(instance.Value());
    if (!ViewModelPathSetReference(bench, out.owner.Handle(),
                                   GeneratedType<ViewModelFixtureScreen>::Id(), "player", player)) {
        return false;
    }

    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, out.owner.Handle());
    if (!owner) {
        return false;
    }

    auto element = owner.Value().Get().Value()->TakeElement(bench.objects);
    if (!element) {
        return false;
    }

    out.element = Move(element.Value());
    return true;
}

} // namespace

// 두 단계 경로(stats → health): 첫 실행, 끝 필드 변경, 중간 객체 교체 즉시 새 값, 옛 끝 필드는
// 결합을 부르지 않음, 빈 참조는 실행 없음(Manual 정의는 늘 선택이라 알리지 않는다 — 53.5.1절 2항),
// 다시 채우면 실행(UE EvaluateSource).
TEST(UiWidget_ViewModelSourcePathFollowsIntermediateObject) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelPathAsset made(bench);
    REQUIRE(made.IsValid());
    const StringView path[] = {"stats"};
    REQUIRE(made.Bind(path, ViewModelBindingMode::OneWay));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelPathModels models(bench, allocator);
    REQUIRE(models.ready);
    ViewModelPathScreen screen;
    REQUIRE(ViewModelPathMake(bench, compiled.Value(), "Player", models.player, screen));
    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    // 단계 구독 하나와 끝 구독 하나다.
    CHECK(ViewModelPathActive(bench, screen) == 2);

    const ObjectHandle meter = ViewModelPathMeter(bench, screen);
    const Guid value = ViewModelField(bench, meter, "value");
    int32 applied = 0;
    auto counted = bench.objects.TrySubscribe(
        bench.access, meter, NotifyTarget{value},
        FieldChangeDelegate::CreateLambda([&applied](ObjectHandle, Guid) noexcept { ++applied; }));
    REQUIRE(counted);
    REQUIRE(ViewModelPathSetHealth(bench, models.first, 0.3f));
    CHECK(ViewModelPathValue(bench, screen) == 0.3f);
    CHECK(applied == 1);

    const TypeId player = GeneratedType<ViewModelFixturePlayer>::Id();
    REQUIRE(ViewModelPathSetReference(bench, models.player, player, "stats", models.second));
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    CHECK(applied == 2);
    REQUIRE(ViewModelPathSetHealth(bench, models.first, 0.9f));
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    CHECK(applied == 2);
    REQUIRE(ViewModelPathSetHealth(bench, models.second, 0.7f));
    CHECK(ViewModelPathValue(bench, screen) == 0.7f);
    CHECK(ViewModelPathActive(bench, screen) == 2);
    CHECK(warnings.UiWarnings() == 0);

    REQUIRE(ViewModelPathSetReference(bench, models.player, player, "stats", {}));
    CHECK(ViewModelPathValue(bench, screen) == 0.7f);
    CHECK(warnings.UiWarnings() == 0);
    // 끝이 없으면 단계 구독만 남는다.
    CHECK(ViewModelPathActive(bench, screen) == 1);
    REQUIRE(ViewModelPathSetReference(bench, models.player, player, "stats", models.second));
    REQUIRE(ViewModelPathSetReference(bench, models.player, player, "stats", {}));
    CHECK(warnings.UiWarnings() == 0);
    REQUIRE(ViewModelPathSetReference(bench, models.player, player, "stats", models.first));
    CHECK(ViewModelPathValue(bench, screen) == 0.9f);
    CHECK(bench.objects.Unsubscribe(bench.access, counted.Value()));
    ViewModelPathRelease(bench, screen);
    CHECK(ViewModelPathActive(bench, screen) == 0);
}

// TwoWay 긴 경로: 대상 변경은 그때의 끝 객체에 쓴다(옛 끝 객체는 그대로다).
TEST(UiWidget_ViewModelSourcePathTwoWayWritesCurrentEnd) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelPathAsset made(bench);
    REQUIRE(made.IsValid());
    const StringView path[] = {"stats"};
    REQUIRE(made.Bind(path, ViewModelBindingMode::TwoWay));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelPathModels models(bench, allocator);
    REQUIRE(models.ready);
    ViewModelPathScreen screen;
    REQUIRE(ViewModelPathMake(bench, compiled.Value(), "Player", models.player, screen));
    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    const auto slide = [&](float value) noexcept {
        auto slider = bench.objects.ResolveForWrite<SliderWidget>(
            bench.access, ViewModelPathMeter(bench, screen));
        return slider && static_cast<bool>(slider.Value().Get().Value()->SetValue(value));
    };

    REQUIRE(slide(0.6f));
    CHECK(ViewModelPathHealth(bench, models.first) == 0.6f);
    REQUIRE(ViewModelPathSetReference(
        bench, models.player, GeneratedType<ViewModelFixturePlayer>::Id(), "stats", models.second));
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    REQUIRE(slide(0.2f));
    CHECK(ViewModelPathHealth(bench, models.second) == 0.2f);
    CHECK(ViewModelPathHealth(bench, models.first) == 0.6f);
    CHECK(warnings.UiWarnings() == 0);
    ViewModelPathRelease(bench, screen);
}

// 지연 긴 경로: 중간 객체 교체와 끝 변경이 여럿이어도 배치 전에 한 번, 그때 값으로 돈다.
TEST(UiWidget_ViewModelSourcePathDelayedRunsBeforeLayout) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelPathAsset made(bench);
    REQUIRE(made.IsValid());
    const StringView path[] = {"stats"};
    REQUIRE(made.Bind(path, ViewModelBindingMode::OneWay, ViewModelExecution::Delayed));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelPathModels models(bench, allocator);
    REQUIRE(models.ready);
    ViewModelPathScreen screen;
    REQUIRE(ViewModelPathMake(bench, compiled.Value(), "Player", models.player, screen));
    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    Application app(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    REQUIRE(root.Value()->TryAddChild(screen.element));
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.PrepareLayout(Geometry::Root(ViewModelPathArea, {}), 1));
    };

    REQUIRE(layout());
    REQUIRE(ViewModelPathSetReference(
        bench, models.player, GeneratedType<ViewModelFixturePlayer>::Id(), "stats", models.second));
    REQUIRE(ViewModelPathSetHealth(bench, models.second, 0.75f));
    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    REQUIRE(layout());
    CHECK(ViewModelPathValue(bench, screen) == 0.75f);
    CHECK(warnings.UiWarnings() == 0);
    (void)root.Value()->RemoveChild(*screen.element);
    ViewModelPathRelease(bench, screen);
}

// Compile 검사(53.5.3절 6항): 단계 필드 없음 RUI1002, 객체 참조가 아님 RUI1003, Notify 아님
// RUI1015(OneTime은 성공), 빈 칸 뒤 값 RUI1012.
TEST(UiWidget_ViewModelSourcePathCompileChecks) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    const auto compileWith = [&](Span<const StringView> path, ViewModelBindingMode mode,
                                 WidgetCompileDiagnosticCode& code) noexcept {
        ViewModelPathAsset made(bench);
        if (!made.IsValid() || !made.Bind(path, mode)) {
            return ErrorCode::NotReady;
        }

        WidgetCompileDiagnostic diagnostic(allocator);
        auto compiled = ViewModelCompile(bench, made.asset, allocator, &diagnostic);
        code = diagnostic.code;
        return compiled ? ErrorCode::None : compiled.Error();
    };

    WidgetCompileDiagnosticCode code = WidgetCompileDiagnosticCode::None;
    const StringView missing[] = {"health"};
    CHECK(compileWith(missing, ViewModelBindingMode::OneWay, code) == ErrorCode::NotFound);
    CHECK(code == WidgetCompileDiagnosticCode::BindingFieldMissing);
    const StringView value[] = {"score"};
    CHECK(compileWith(value, ViewModelBindingMode::OneWay, code) == ErrorCode::TypeMismatch);
    CHECK(code == WidgetCompileDiagnosticCode::BindingTypeMismatch);
    const StringView quiet[] = {"quietStats"};
    CHECK(compileWith(quiet, ViewModelBindingMode::OneWay, code) == ErrorCode::InvalidArgument);
    CHECK(code == WidgetCompileDiagnosticCode::ViewModelNotifyMissing);
    CHECK(compileWith(quiet, ViewModelBindingMode::OneTime, code) == ErrorCode::None);
    const StringView gap[] = {"", "stats"};
    CHECK(compileWith(gap, ViewModelBindingMode::OneWay, code) == ErrorCode::InvalidArgument);
    CHECK(code == WidgetCompileDiagnosticCode::BindingInvalid);
}

// 자기(Self) 소스의 세 단계 경로(player → stats → health): 선택 소스가 아니라 끝이 빈 참조가 되면
// 결합마다 한 번 Warning하고 실행하지 않는다(53.5.3절 6항). 다시 채우면 실행한다.
TEST(UiWidget_ViewModelSourcePathWarnsOnceOnEmptyEnd) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelPathAsset made(bench);
    REQUIRE(made.IsValid());
    const TypeId screenType = GeneratedType<ViewModelFixtureScreen>::Id();
    const TypeId playerType = GeneratedType<ViewModelFixturePlayer>::Id();
    {
        auto asset = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, made.asset);
        REQUIRE(asset);
        asset.Value().Get().Value()->SetController(ClassRef<UserWidget>(screenType));
    }

    ViewModelBinding binding{.id = ViewModelTestId(ViewModelPathIdBase + 7),
                             .sourceKind = ViewModelSourceKind::Self,
                             .sourceField = ViewModelPathField(
                                 bench, GeneratedType<ViewModelFixtureStats>::Id(), "health"),
                             .widget = ViewModelStableId(bench, made.meter),
                             .targetField = ViewModelField(bench, made.meter, "value")};
    binding.sourcePath[0] = ViewModelPathField(bench, screenType, "player");
    binding.sourcePath[1] = ViewModelPathField(bench, playerType, "stats");
    REQUIRE(ViewModelBind(bench, made.data, binding));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelPathModels models(bench, allocator);
    REQUIRE(models.ready);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "SelfPathScreen");
    REQUIRE(instance);
    const ObjectHandle screenHandle = instance.Value().Handle();
    REQUIRE(ViewModelPathSetReference(bench, screenHandle, screenType, "player", models.player));
    ViewModelPathScreen screen;
    screen.owner = Move(instance.Value());
    {
        auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screenHandle);
        REQUIRE(owner);
        auto element = owner.Value().Get().Value()->TakeElement(bench.objects);
        REQUIRE(element);
        screen.element = Move(element.Value());
    }

    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    // 단계 구독 둘과 끝 구독 하나다.
    CHECK(ViewModelPathActive(bench, screen) == 3);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", {}));
    CHECK(warnings.UiWarnings() == 1);
    CHECK(ViewModelPathActive(bench, screen) == 2);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", models.second));
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", {}));
    CHECK(warnings.UiWarnings() == 1);
    // 첫 단계를 바꾸면 더 깊은 단계 구독도 새 객체로 옮긴다.
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle other = ViewModelPathNew(bench, keep, playerType);
    REQUIRE(!other.IsNull());
    REQUIRE(ViewModelPathSetReference(bench, other, playerType, "stats", models.first));
    REQUIRE(ViewModelPathSetReference(bench, screenHandle, screenType, "player", other));
    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", models.second));
    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    REQUIRE(ViewModelPathSetHealth(bench, models.first, 0.4f));
    CHECK(ViewModelPathValue(bench, screen) == 0.4f);
    CHECK(warnings.UiWarnings() == 1);
    ViewModelPathRelease(bench, screen);
}

// 자기 소스 세 단계 경로의 OneWayToSource: 끝이 빈 채로 Construct하면 한 번 알리고, 그 뒤 대상
// 변경(역방향 쓰기)은 쓸 곳이 없어도 다시 알리지 않는다(결합마다 한 번 — 53.5.4절 11항). 끝을
// 채우면 그 끝에 쓴다.
TEST(UiWidget_ViewModelSourcePathToSourceWarnsOnceOnEmptyEnd) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelPathAsset made(bench);
    REQUIRE(made.IsValid());
    REQUIRE(ViewModelSelfPathBind(bench, made, ViewModelPathIdBase + 8,
                                  ViewModelBindingMode::OneWayToSource,
                                  ViewModelExecution::Immediate));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelPathModels models(bench, allocator);
    REQUIRE(models.ready);
    const TypeId playerType = GeneratedType<ViewModelFixturePlayer>::Id();
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", {}));
    ViewModelPathScreen screen;
    REQUIRE(ViewModelSelfPathMake(bench, compiled.Value(), models.player, screen));
    CHECK(warnings.UiWarnings() == 1);
    const auto slide = [&](float value) noexcept {
        auto slider = bench.objects.ResolveForWrite<SliderWidget>(
            bench.access, ViewModelPathMeter(bench, screen));
        return slider && static_cast<bool>(slider.Value().Get().Value()->SetValue(value));
    };

    REQUIRE(slide(0.6f));
    REQUIRE(slide(0.7f));
    CHECK(warnings.UiWarnings() == 1);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", models.second));
    REQUIRE(slide(0.8f));
    CHECK(ViewModelPathHealth(bench, models.second) == 0.8f);
    CHECK(ViewModelPathHealth(bench, models.first) == 0.25f);
    CHECK(warnings.UiWarnings() == 1);
    ViewModelPathRelease(bench, screen);
}

// 자기 소스 세 단계 경로의 Tick: 끝이 비면 Construct 때 한 번만 알리고 매 배치는 조용히 넘긴다.
// 끝을 채우면 다음 배치에서 돈다.
TEST(UiWidget_ViewModelSourcePathTickWarnsOnceOnEmptyEnd) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelPathAsset made(bench);
    REQUIRE(made.IsValid());
    REQUIRE(ViewModelSelfPathBind(bench, made, ViewModelPathIdBase + 9,
                                  ViewModelBindingMode::OneWay, ViewModelExecution::Tick));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelPathModels models(bench, allocator);
    REQUIRE(models.ready);
    const TypeId playerType = GeneratedType<ViewModelFixturePlayer>::Id();
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", {}));
    ViewModelPathScreen screen;
    REQUIRE(ViewModelSelfPathMake(bench, compiled.Value(), models.player, screen));
    CHECK(warnings.UiWarnings() == 1);
    Application app(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    REQUIRE(root.Value()->TryAddChild(screen.element));
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.PrepareLayout(Geometry::Root(ViewModelPathArea, {}), 1));
    };

    for (int32 frame = 0; frame < 3; ++frame) {
        REQUIRE(layout());
    }

    CHECK(warnings.UiWarnings() == 1);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", models.second));
    REQUIRE(layout());
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", {}));
    REQUIRE(layout());
    REQUIRE(layout());
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    CHECK(warnings.UiWarnings() == 1);
    (void)root.Value()->RemoveChild(*screen.element);
    ViewModelPathRelease(bench, screen);
}

// 정의 경로(PropertyPath — player → stats)는 단계 통지가 오면 소스를 다시 정하고 결합을 옮긴다.
TEST(UiWidget_ViewModelDefinitionPathFollowsChange) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelPathRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelPathAsset made(bench);
    REQUIRE(made.IsValid());
    {
        auto asset = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, made.asset);
        REQUIRE(asset);
        asset.Value().Get().Value()->SetController(
            ClassRef<UserWidget>(GeneratedType<ViewModelFixtureScreen>::Id()));
    }

    const TypeId screenType = GeneratedType<ViewModelFixtureScreen>::Id();
    const TypeId playerType = GeneratedType<ViewModelFixturePlayer>::Id();
    ViewModelDefinition byPath(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<ViewModelFixtureStats>(byPath, ViewModelTestId(ViewModelPathIdBase + 5),
                                                 "Stats", ViewModelCreation::PropertyPath));
    REQUIRE(byPath.path.TryPushBack(ViewModelPathField(bench, screenType, "player")));
    REQUIRE(byPath.path.TryPushBack(ViewModelPathField(bench, playerType, "stats")));
    REQUIRE(ViewModelAddDefinition(bench, made.data, byPath));
    REQUIRE(ViewModelBind(bench, made.data,
                          {.id = ViewModelTestId(ViewModelPathIdBase + 6),
                           .source = ViewModelTestId(ViewModelPathIdBase + 5),
                           .sourceField = ViewModelPathField(
                               bench, GeneratedType<ViewModelFixtureStats>::Id(), "health"),
                           .widget = ViewModelStableId(bench, made.meter),
                           .targetField = ViewModelField(bench, made.meter, "value")}));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelPathModels models(bench, allocator);
    REQUIRE(models.ready);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "DefinitionScreen");
    REQUIRE(instance);
    const ObjectHandle screenHandle = instance.Value().Handle();
    // Construct 전에 컨트롤러의 player를 채운다(정의 경로는 Construct 때 처음 평가한다).
    REQUIRE(ViewModelPathSetReference(bench, screenHandle, screenType, "player", models.player));
    ViewModelPathScreen screen;
    screen.owner = Move(instance.Value());
    {
        auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screenHandle);
        REQUIRE(owner);
        auto element = owner.Value().Get().Value()->TakeElement(bench.objects);
        REQUIRE(element);
        screen.element = Move(element.Value());
    }

    CHECK(ViewModelPathValue(bench, screen) == 0.25f);
    REQUIRE(ViewModelPathSetReference(bench, models.player, playerType, "stats", models.second));
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    REQUIRE(ViewModelPathSetHealth(bench, models.first, 0.9f));
    CHECK(ViewModelPathValue(bench, screen) == 0.5f);
    REQUIRE(ViewModelPathSetHealth(bench, models.second, 0.6f));
    CHECK(ViewModelPathValue(bench, screen) == 0.6f);

    // 첫 단계(컨트롤러의 player)를 다른 Player로 바꿔도 따라간다.
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle other = ViewModelPathNew(bench, keep, playerType);
    REQUIRE(!other.IsNull());
    REQUIRE(ViewModelPathSetReference(bench, other, playerType, "stats", models.first));
    REQUIRE(ViewModelPathSetReference(bench, screenHandle, screenType, "player", other));
    CHECK(ViewModelPathValue(bench, screen) == 0.9f);
    CHECK(warnings.UiWarnings() == 0);
    ViewModelPathRelease(bench, screen);
}

} // namespace rocks::ui
