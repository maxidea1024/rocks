#include "ViewModelTestSupport.h"
#include "WarningCapture.h"
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Controls/SliderWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelConversions.generated.h>
#include <UiWidgetTestFixtures/UiWidgetTestFixtures.module.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureMath.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixturePlayer.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureScreen.generated.h>
#include <UiWidgetTestFixtures/ViewModelFixtureStats.generated.h>

// ViewModel 변환 함수 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md
// 53.5.3절 7항 — UH1c3). 결합의 소스 쪽을 변환 함수 하나로 바꾸고, 인자마다 소스 경로나 상수를
// 준다. 경로 인자가 바뀔 때마다 변환을 다시 실행해 대상에 쓴다.
namespace rocks::ui {

namespace {

using ui_widget_fixture::ViewModelFixtureMath;
using ui_widget_fixture::ViewModelFixturePlayer;
using ui_widget_fixture::ViewModelFixtureScreen;
using ui_widget_fixture::ViewModelFixtureStats;

constexpr Vec2 ViewModelConvertArea{200, 200};
// 결합·정의 id의 low 시작이다(정의 First·Second·Player·Box, 결합은 그 뒤).
constexpr uint64 ViewModelConvertIdBase = 401;
constexpr Guid ViewModelConvertFirst = ViewModelTestId(ViewModelConvertIdBase);
constexpr Guid ViewModelConvertSecond = ViewModelTestId(ViewModelConvertIdBase + 1);
constexpr Guid ViewModelConvertPlayer = ViewModelTestId(ViewModelConvertIdBase + 2);
constexpr Guid ViewModelConvertBox = ViewModelTestId(ViewModelConvertIdBase + 3);
constexpr uint64 ViewModelConvertBindingBase = ViewModelConvertIdBase + 10;

// 형식 type의 이름 field의 필드 id다(없으면 빈 값).
Guid ViewModelConvertField(ViewModelBench& bench, TypeId type, StringView name) noexcept {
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

// 형식 type의 이름 function의 함수 id다(없으면 빈 값).
Guid ViewModelConvertFunction(ViewModelBench& bench, TypeId type, StringView name) noexcept {
    auto found = bench.types.FindFunctionByName(type, name);
    return found ? found.Value().Schema().id : Guid{};
}

Guid ViewModelConvertHealth(ViewModelBench& bench) noexcept {
    return ViewModelConvertField(bench, GeneratedType<ViewModelFixtureStats>::Id(), "health");
}

// 인자 하나의 서술이다: constant면 text 상수, 아니면 kind 소스(정의면 source)에서 player·stats
// 단계(빈 값은 건너뜀)를 지난 field다.
struct ViewModelConvertSpec {
    bool constant = false;
    StringView text{};
    ViewModelSourceKind kind = ViewModelSourceKind::Definition;
    Guid source{};
    Guid player{};
    Guid stats{};
    Guid field{};
};

ViewModelConvertSpec ViewModelConvertConstant(StringView text) noexcept {
    return {.constant = true, .text = text};
}

ViewModelConvertSpec ViewModelConvertPath(Guid source, Guid field, Guid stats = {}) noexcept {
    return {.source = source, .stats = stats, .field = field};
}

// 자기(컨트롤러) 소스의 player → stats → field 인자다(선택 소스가 아니다).
ViewModelConvertSpec ViewModelConvertSelf(Guid player, Guid stats, Guid field) noexcept {
    return {.kind = ViewModelSourceKind::Self, .player = player, .stats = stats, .field = field};
}

// fixture 모델 객체를 만든다(keep이 쥔다).
ObjectHandle ViewModelConvertNew(ViewModelBench& bench, Array<RootRef<Object>>& keep,
                                 TypeId type) noexcept {
    auto made = bench.objects.NewObject<Object>(bench.access, type);
    if (!made) {
        return {};
    }

    const ObjectHandle handle = made.Value().Handle();
    return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

bool ViewModelConvertWrite(ViewModelBench& bench, ObjectHandle object, Guid field,
                           const FieldValue& value) noexcept {
    const PathStep step{field};
    return static_cast<bool>(
        PathWrite(bench.objects, bench.access, object, PropertyPath{{&step, 1}}, value));
}

bool ViewModelConvertSetHealth(ViewModelBench& bench, ObjectHandle stats, float health) noexcept {
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::Float32;
    value.float32 = health;
    return ViewModelConvertWrite(bench, stats, ViewModelConvertHealth(bench), value);
}

bool ViewModelConvertSetStats(ViewModelBench& bench, ObjectHandle player,
                              ObjectHandle stats) noexcept {
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::ObjectReference;
    value.reference = stats;
    return ViewModelConvertWrite(
        bench, player,
        ViewModelConvertField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "stats"), value);
}

// 대상 위젯 하나(트리 root)와 컨트롤러 ViewModelFixtureScreen을 가진 에셋의 재료다. 정의
// First·Second(Stats)·Player·Box(CheckBox)는 모두 Manual이다.
struct ViewModelConvertAsset {
    ViewModelConvertAsset(ViewModelBench& owner, TypeId targetType) noexcept : bench(owner) {
        asset = ViewModelMakeAsset(bench);
        target = ViewModelConstruct(bench, asset, targetType, "target", true);
        data = ViewModelData(bench, asset);
        auto edited = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, asset);
        ready = !asset.IsNull() && !target.IsNull() && !data.IsNull() && edited;
        if (ready) {
            edited.Value().Get().Value()->SetController(
                ClassRef<UserWidget>(GeneratedType<ViewModelFixtureScreen>::Id()));
        }

        ready = ready &&
                ViewModelDefine<ViewModelFixtureStats>(bench, data, ViewModelConvertFirst, "First",
                                                       ViewModelCreation::Manual) &&
                ViewModelDefine<ViewModelFixtureStats>(bench, data, ViewModelConvertSecond,
                                                       "Second", ViewModelCreation::Manual) &&
                ViewModelDefine<ViewModelFixturePlayer>(bench, data, ViewModelConvertPlayer,
                                                        "Player", ViewModelCreation::Manual) &&
                ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelConvertBox, "Box",
                                                ViewModelCreation::Manual);
    }

    // 결합 하나(대상 targetField)와 그 변환 owner::function(arguments)을 더한다. binding은 결합
    // 번호(ViewModelConvertBindingBase부터), sourceField는 결합 자기 소스 필드(보통 비운다)다.
    Result<void> Convert(usize binding, StringView targetField, TypeId owner, Guid function,
                         Span<const ViewModelConvertSpec> arguments,
                         ViewModelBindingMode mode = ViewModelBindingMode::OneWay,
                         ViewModelExecution execution = ViewModelExecution::Immediate,
                         Guid sourceField = {}) noexcept {
        const Guid id = ViewModelTestId(ViewModelConvertBindingBase + binding);
        if (auto bound = ViewModelBind(bench, data,
                                       {.id = id,
                                        .sourceField = sourceField,
                                        .widget = ViewModelStableId(bench, target),
                                        .targetField = ViewModelField(bench, target, targetField),
                                        .mode = mode,
                                        .execution = execution});
            !bound) {
            return bound;
        }

        return AddConversion(id, owner, function, arguments);
    }

    // 결합 id에 변환을 더한다(결합이 없어도 — RUI1012 시험).
    Result<void> AddConversion(Guid binding, TypeId owner, Guid function,
                               Span<const ViewModelConvertSpec> arguments) noexcept {
        Allocator& allocator = bench.objects.ObjectAllocator();
        ViewModelConversion conversion(allocator);
        conversion.binding = binding;
        conversion.owner = owner;
        conversion.function = function;
        for (const auto& spec : arguments) {
            ViewModelConversionArgument argument(allocator);
            argument.constant = spec.constant;
            argument.sourceKind = spec.kind;
            argument.source = spec.source;
            argument.sourceField = spec.field;
            Result<void> filled = argument.constantText.TryAssign(spec.text);
            if (filled && spec.player != Guid{}) {
                filled = argument.sourcePath.TryPushBack(spec.player);
            }

            if (filled && spec.stats != Guid{}) {
                filled = argument.sourcePath.TryPushBack(spec.stats);
            }

            if (filled) {
                filled = conversion.arguments.TryPushBack(Move(argument));
            }

            if (!filled) {
                return filled;
            }
        }

        auto models = bench.objects.ResolveForWrite<ViewModelAssetData>(bench.access, data);
        return models ? models.Value().Get().Value()->AddConversion(conversion)
                      : Result<void>::Failure(models.Error());
    }

    ViewModelBench& bench;
    ObjectHandle asset{};
    ObjectHandle target{};
    ObjectHandle data{};
    bool ready = false;
};

// 만든 인스턴스와 그 Element다(UserWidget 빌림은 돌려주기 전에 놓는다).
struct ViewModelConvertScreen {
    RootRef<UserWidget> owner;
    SharedPtr<Element> element;
};

// 정의 이름·소스 짝이다(빈 handle은 설정하지 않는다).
struct ViewModelConvertSource {
    StringView name;
    ObjectHandle model;
};

// 글꼴 서비스 대신 원문 패턴을 클러스터 하나로 셰이핑한다(TextLabel 대상 변환 시험용 — 표시
// 결과가 아니라 위젯의 Text 값을 비교한다).
class ViewModelConvertShaper final : public TextShaper {
public:
    Result<void> Shape(TextLabel& label, const Text& value, float size) noexcept override {
        const StringView source = value.SourcePattern();
        const text::TextCluster clusters[] = {{.byteEnd = source.ByteCount(), .advance = size}};
        return label.SetShapedText(source, clusters, {}, size, false);
    }
};

// 화면 인스턴스를 만들어 정의 소스를 넣고 요소를 꺼낸다.
// 살아 있는 화면과 겹치지 않게 name을 다르게 준다. shaper가 있으면 화면 WidgetTree에 둔다.
bool ViewModelConvertMake(ViewModelBench& bench, const WidgetTemplate& compiled,
                          Span<const ViewModelConvertSource> sources, ViewModelConvertScreen& out,
                          StringView name = "ConvertScreen",
                          const SharedPtr<TextShaper>& shaper = {}) noexcept {
    auto instance = compiled.Instantiate(bench.objects, {}, name);
    if (!instance) {
        return false;
    }

    out.owner = Move(instance.Value());
    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, out.owner.Handle());
    if (!screen) {
        return false;
    }

    if (shaper) {
        auto tree = bench.objects.ResolveForWrite<WidgetTree>(bench.access,
                                                              screen.Value().Get().Value()->Tree());
        if (!tree) {
            return false;
        }

        tree.Value().Get().Value()->SetTextShaper(shaper);
    }

    for (const auto& source : sources) {
        if (!source.model.IsNull() &&
            !screen.Value().Get().Value()->SetViewModel(bench.objects, source.name, source.model)) {
            return false;
        }
    }

    auto element = screen.Value().Get().Value()->TakeElement(bench.objects);
    if (!element) {
        return false;
    }

    out.element = Move(element.Value());
    return true;
}

// 화면 인스턴스를 만들어 Construct 전에 컨트롤러의 player를 채우고 요소를 꺼낸다(자기 소스
// 인자 시험용).
bool ViewModelConvertMakeSelf(ViewModelBench& bench, const WidgetTemplate& compiled,
                              ObjectHandle player, ViewModelConvertScreen& out) noexcept {
    auto instance = compiled.Instantiate(bench.objects, {}, "SelfConvertScreen");
    if (!instance) {
        return false;
    }

    out.owner = Move(instance.Value());
    FieldValue value(bench.objects.ObjectAllocator());
    value.kind = ValueKind::ObjectReference;
    value.reference = player;
    if (!ViewModelConvertWrite(
            bench, out.owner.Handle(),
            ViewModelConvertField(bench, GeneratedType<ViewModelFixtureScreen>::Id(), "player"),
            value)) {
        return false;
    }

    auto screen = bench.objects.ResolveForWrite<UserWidget>(bench.access, out.owner.Handle());
    if (!screen) {
        return false;
    }

    auto element = screen.Value().Get().Value()->TakeElement(bench.objects);
    if (!element) {
        return false;
    }

    out.element = Move(element.Value());
    return true;
}

ObjectHandle ViewModelConvertTarget(ViewModelBench& bench,
                                    const ViewModelConvertScreen& screen) noexcept {
    auto owner = bench.objects.Resolve<UserWidget>(bench.access, screen.owner.Handle());
    return owner ? ViewModelFind(bench, *owner.Value().Get().Value(), "target") : ObjectHandle{};
}

float ViewModelConvertValue(ViewModelBench& bench, const ViewModelConvertScreen& screen) noexcept {
    auto slider =
        bench.objects.Resolve<SliderWidget>(bench.access, ViewModelConvertTarget(bench, screen));
    return slider ? slider.Value().Get().Value()->Value() : -1.0f;
}

usize ViewModelConvertActive(ViewModelBench& bench, const ViewModelConvertScreen& screen) noexcept {
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
    return owner ? ViewModelActive(bench, *owner.Value().Get().Value()) : IndexNone;
}

void ViewModelConvertRelease(ViewModelBench& bench, ViewModelConvertScreen& screen) noexcept {
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, screen.owner.Handle());
    if (owner) {
        owner.Value().Get().Value()->ReleaseElements();
    }
}

// health가 0.25·0.5인 Stats 둘과 stats = first인 Player다.
struct ViewModelConvertModels {
    ViewModelConvertModels(ViewModelBench& bench, Allocator& allocator) noexcept : keep(allocator) {
        first = ViewModelConvertNew(bench, keep, GeneratedType<ViewModelFixtureStats>::Id());
        second = ViewModelConvertNew(bench, keep, GeneratedType<ViewModelFixtureStats>::Id());
        player = ViewModelConvertNew(bench, keep, GeneratedType<ViewModelFixturePlayer>::Id());
        ready = !first.IsNull() && !second.IsNull() && !player.IsNull() &&
                ViewModelConvertSetHealth(bench, first, 0.25f) &&
                ViewModelConvertSetHealth(bench, second, 0.5f) &&
                ViewModelConvertSetStats(bench, player, first);
    }

    Array<RootRef<Object>> keep;
    ObjectHandle first{};
    ObjectHandle second{};
    ObjectHandle player{};
    bool ready = false;
};

bool ViewModelConvertRegister(ViewModelBench& bench) noexcept {
    return RegisterWidgetTypes(bench.modules) &&
           generated::UiWidgetTestFixtures::RegisterModuleTypes(bench.modules);
}

// 대상 field 통지 수를 센다.
struct ViewModelConvertCounter {
    ViewModelConvertCounter(ViewModelBench& owner, ObjectHandle target, StringView field) noexcept
        : bench(owner) {
        auto subscribed = bench.objects.TrySubscribe(
            bench.access, target, NotifyTarget{ViewModelField(bench, target, field)},
            FieldChangeDelegate::CreateLambda([this](ObjectHandle, Guid) noexcept { ++count; }));
        if (subscribed) {
            handle = subscribed.Value();
            ready = true;
        }
    }

    ~ViewModelConvertCounter() noexcept {
        if (ready) {
            (void)bench.objects.Unsubscribe(bench.access, handle);
        }
    }

    ViewModelConvertCounter(const ViewModelConvertCounter&) = delete;
    ViewModelConvertCounter& operator=(const ViewModelConvertCounter&) = delete;

    ViewModelBench& bench;
    FieldNotifyHandle handle{};
    int32 count = 0;
    bool ready = false;
};

} // namespace

// 인자 둘(First.health + Second.health)의 Sum → Slider value: 첫 실행, 인자 하나가 바뀔 때마다 다시
// 실행(즉시), 구독은 인자마다 하나, 해체 뒤 0.
TEST(UiWidget_ViewModelConversionFollowsEachArgument) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelConvertAsset made(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(made.ready);
    const Guid health = ViewModelConvertHealth(bench);
    const ViewModelConvertSpec sum[] = {ViewModelConvertPath(ViewModelConvertFirst, health),
                                        ViewModelConvertPath(ViewModelConvertSecond, health)};
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    REQUIRE(made.Convert(0, "value", math, ViewModelConvertFunction(bench, math, "Sum"), sum));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelConvertModels models(bench, allocator);
    REQUIRE(models.ready);
    const ViewModelConvertSource sources[] = {{"First", models.first}, {"Second", models.second}};
    ViewModelConvertScreen screen;
    REQUIRE(ViewModelConvertMake(bench, compiled.Value(), sources, screen));
    CHECK(ViewModelConvertValue(bench, screen) == 0.75f);
    CHECK(ViewModelConvertActive(bench, screen) == 2);

    ViewModelConvertCounter applied(bench, ViewModelConvertTarget(bench, screen), "value");
    REQUIRE(applied.ready);
    REQUIRE(ViewModelConvertSetHealth(bench, models.first, 0.125f));
    CHECK(ViewModelConvertValue(bench, screen) == 0.625f);
    CHECK(applied.count == 1);
    REQUIRE(ViewModelConvertSetHealth(bench, models.second, 0.25f));
    CHECK(ViewModelConvertValue(bench, screen) == 0.375f);
    CHECK(applied.count == 2);
    CHECK(warnings.UiWarnings() == 0);
    ViewModelConvertRelease(bench, screen);
    CHECK(ViewModelConvertActive(bench, screen) == 0);
}

// Auto 결합의 경로 인자가 둘이면 지연이다(53.5.3절 7항 — UE 공유 판정): 두 인자가 다 바뀌어도
// 배치 전에 한 번, 그때 값으로 돈다.
TEST(UiWidget_ViewModelConversionAutoWithTwoArgumentsIsDelayed) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelConvertAsset made(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(made.ready);
    const Guid health = ViewModelConvertHealth(bench);
    const ViewModelConvertSpec sum[] = {ViewModelConvertPath(ViewModelConvertFirst, health),
                                        ViewModelConvertPath(ViewModelConvertSecond, health)};
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    REQUIRE(made.Convert(0, "value", math, ViewModelConvertFunction(bench, math, "Sum"), sum,
                         ViewModelBindingMode::OneWay, ViewModelExecution::Auto));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelConvertModels models(bench, allocator);
    REQUIRE(models.ready);
    const ViewModelConvertSource sources[] = {{"First", models.first}, {"Second", models.second}};
    ViewModelConvertScreen screen;
    REQUIRE(ViewModelConvertMake(bench, compiled.Value(), sources, screen));
    CHECK(ViewModelConvertValue(bench, screen) == 0.75f);
    Application app(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    REQUIRE(root.Value()->TryAddChild(screen.element));
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.PrepareLayout(Geometry::Root(ViewModelConvertArea, {}), 1));
    };

    REQUIRE(layout());
    ViewModelConvertCounter applied(bench, ViewModelConvertTarget(bench, screen), "value");
    REQUIRE(applied.ready);
    REQUIRE(ViewModelConvertSetHealth(bench, models.first, 0.125f));
    REQUIRE(ViewModelConvertSetHealth(bench, models.second, 0.25f));
    CHECK(ViewModelConvertValue(bench, screen) == 0.75f);
    CHECK(applied.count == 0);
    REQUIRE(layout());
    CHECK(ViewModelConvertValue(bench, screen) == 0.375f);
    CHECK(applied.count == 1);
    CHECK(warnings.UiWarnings() == 0);
    (void)root.Value()->RemoveChild(*screen.element);
    ViewModelConvertRelease(bench, screen);
}

// 상수 인자(Scale(First.health, "2") — 경로 인자 하나라 Auto는 즉시)와 컨트롤러 멤버 함수
// (Half(First.health) — 대상은 그 UserWidget).
TEST(UiWidget_ViewModelConversionConstantAndMember) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const Guid health = ViewModelConvertHealth(bench);
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    const TypeId screenType = GeneratedType<ViewModelFixtureScreen>::Id();
    ViewModelConvertModels models(bench, allocator);
    REQUIRE(models.ready);
    const ViewModelConvertSource sources[] = {{"First", models.first}};

    ViewModelConvertAsset scaled(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(scaled.ready);
    const ViewModelConvertSpec scale[] = {ViewModelConvertPath(ViewModelConvertFirst, health),
                                          ViewModelConvertConstant("2")};
    REQUIRE(scaled.Convert(0, "value", math, ViewModelConvertFunction(bench, math, "Scale"), scale,
                           ViewModelBindingMode::OneWay, ViewModelExecution::Auto));
    auto scaledTemplate = ViewModelCompile(bench, scaled.asset, allocator);
    REQUIRE(scaledTemplate);
    ViewModelConvertScreen scaledScreen;
    REQUIRE(ViewModelConvertMake(bench, scaledTemplate.Value(), sources, scaledScreen));
    CHECK(ViewModelConvertValue(bench, scaledScreen) == 0.5f);

    ViewModelConvertAsset halved(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(halved.ready);
    const ViewModelConvertSpec half[] = {ViewModelConvertPath(ViewModelConvertFirst, health)};
    REQUIRE(halved.Convert(0, "value", screenType,
                           ViewModelConvertFunction(bench, screenType, "Half"), half));
    auto halvedTemplate = ViewModelCompile(bench, halved.asset, allocator);
    REQUIRE(halvedTemplate);
    ViewModelConvertScreen halvedScreen;
    REQUIRE(
        ViewModelConvertMake(bench, halvedTemplate.Value(), sources, halvedScreen, "HalvedScreen"));
    CHECK(ViewModelConvertValue(bench, halvedScreen) == 0.125f);

    REQUIRE(ViewModelConvertSetHealth(bench, models.first, 0.375f));
    CHECK(ViewModelConvertValue(bench, scaledScreen) == 0.75f);
    CHECK(ViewModelConvertValue(bench, halvedScreen) == 0.1875f);
    CHECK(warnings.UiWarnings() == 0);
    ViewModelConvertRelease(bench, scaledScreen);
    ViewModelConvertRelease(bench, halvedScreen);
}

// 긴 경로 인자(Scale(Player.stats.health, "2")): 중간 객체를 바꾸면 새 끝 값으로 다시 실행하고, 옛
// 끝 필드 변경은 변환을 부르지 않는다.
TEST(UiWidget_ViewModelConversionLongPathArgument) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelConvertAsset made(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(made.ready);
    const Guid stats =
        ViewModelConvertField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "stats");
    const ViewModelConvertSpec scale[] = {
        ViewModelConvertPath(ViewModelConvertPlayer, ViewModelConvertHealth(bench), stats),
        ViewModelConvertConstant("2")};
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    REQUIRE(made.Convert(0, "value", math, ViewModelConvertFunction(bench, math, "Scale"), scale));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelConvertModels models(bench, allocator);
    REQUIRE(models.ready);
    const ViewModelConvertSource sources[] = {{"Player", models.player}};
    ViewModelConvertScreen screen;
    REQUIRE(ViewModelConvertMake(bench, compiled.Value(), sources, screen));
    CHECK(ViewModelConvertValue(bench, screen) == 0.5f);
    // 단계 구독 하나와 끝 구독 하나다.
    CHECK(ViewModelConvertActive(bench, screen) == 2);

    ViewModelConvertCounter applied(bench, ViewModelConvertTarget(bench, screen), "value");
    REQUIRE(applied.ready);
    REQUIRE(ViewModelConvertSetStats(bench, models.player, models.second));
    CHECK(ViewModelConvertValue(bench, screen) == 1.0f);
    CHECK(applied.count == 1);
    REQUIRE(ViewModelConvertSetHealth(bench, models.first, 0.125f));
    CHECK(applied.count == 1);
    REQUIRE(ViewModelConvertSetHealth(bench, models.second, 0.25f));
    CHECK(ViewModelConvertValue(bench, screen) == 0.5f);
    CHECK(applied.count == 2);
    CHECK(warnings.UiWarnings() == 0);
    ViewModelConvertRelease(bench, screen);
    CHECK(ViewModelConvertActive(bench, screen) == 0);
}

// 자기 소스 긴 경로 인자 둘(Sum(Self.player.stats.health, Self.player.stats.health)): 선택 소스가
// 아니라 끝이 비면 실행하지 않고 결합마다 한 번만 알린다(인자마다가 아니다 — 53.5.4절 11항).
// 다시 채우면 돌고, 또 비어도 다시 알리지 않는다.
TEST(UiWidget_ViewModelConversionEmptyArgumentWarnsOncePerBinding) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelConvertAsset made(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(made.ready);
    const Guid player =
        ViewModelConvertField(bench, GeneratedType<ViewModelFixtureScreen>::Id(), "player");
    const Guid stats =
        ViewModelConvertField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "stats");
    const Guid health = ViewModelConvertHealth(bench);
    const ViewModelConvertSpec both[] = {ViewModelConvertSelf(player, stats, health),
                                         ViewModelConvertSelf(player, stats, health)};
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    REQUIRE(made.Convert(0, "value", math, ViewModelConvertFunction(bench, math, "Sum"), both));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelConvertModels models(bench, allocator);
    REQUIRE(models.ready);
    REQUIRE(ViewModelConvertSetStats(bench, models.player, {}));
    ViewModelConvertScreen screen;
    REQUIRE(ViewModelConvertMakeSelf(bench, compiled.Value(), models.player, screen));
    CHECK(warnings.UiWarnings() == 1);
    CHECK(ViewModelConvertValue(bench, screen) == 0.0f);

    REQUIRE(ViewModelConvertSetStats(bench, models.player, models.second));
    CHECK(ViewModelConvertValue(bench, screen) == 1.0f);
    REQUIRE(ViewModelConvertSetStats(bench, models.player, {}));
    CHECK(ViewModelConvertValue(bench, screen) == 1.0f);
    CHECK(warnings.UiWarnings() == 1);
    REQUIRE(ViewModelConvertSetStats(bench, models.player, models.first));
    CHECK(ViewModelConvertValue(bench, screen) == 0.5f);
    CHECK(warnings.UiWarnings() == 1);
    ViewModelConvertRelease(bench, screen);
}

// 빈 인자 판정은 빈 인자 전부를 본다(53.5.4절 11항): 선택 정의 First가 빈 채로 필수 자기 소스
// 인자까지 비면 알린다(첫 빈 인자 First만 보고 넘기지 않는다).
TEST(UiWidget_ViewModelConversionEmptyRequiredAfterOptionalWarns) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelConvertAsset made(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(made.ready);
    const Guid player =
        ViewModelConvertField(bench, GeneratedType<ViewModelFixtureScreen>::Id(), "player");
    const Guid stats =
        ViewModelConvertField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "stats");
    const Guid health = ViewModelConvertHealth(bench);
    const ViewModelConvertSpec mixed[] = {ViewModelConvertPath(ViewModelConvertFirst, health),
                                          ViewModelConvertSelf(player, stats, health)};
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    REQUIRE(made.Convert(0, "value", math, ViewModelConvertFunction(bench, math, "Sum"), mixed));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelConvertModels models(bench, allocator);
    REQUIRE(models.ready);
    REQUIRE(ViewModelConvertSetStats(bench, models.player, models.second));
    ViewModelConvertScreen screen;
    REQUIRE(ViewModelConvertMakeSelf(bench, compiled.Value(), models.player, screen));
    // First만 비었다(선택 — 알리지 않는다).
    CHECK(warnings.UiWarnings() == 0);
    REQUIRE(ViewModelConvertSetStats(bench, models.player, {}));
    CHECK(warnings.UiWarnings() == 1);
    ViewModelConvertRelease(bench, screen);
}

// 상수 인자만 있는 변환(Scale("0.25", "2"))은 Tick이어도 Construct 때 한 번만 돈다(53.5.4절 12항)
// — 대상을 직접 바꿔도 배치가 되돌리지 않는다.
TEST(UiWidget_ViewModelConversionConstantOnlyTickRunsOnce) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    ViewModelConvertAsset made(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(made.ready);
    const ViewModelConvertSpec constants[] = {ViewModelConvertConstant("0.25"),
                                              ViewModelConvertConstant("2")};
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    REQUIRE(made.Convert(0, "value", math, ViewModelConvertFunction(bench, math, "Scale"),
                         constants, ViewModelBindingMode::OneWay, ViewModelExecution::Tick));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    ViewModelConvertScreen screen;
    REQUIRE(ViewModelConvertMake(bench, compiled.Value(), {}, screen));
    CHECK(ViewModelConvertValue(bench, screen) == 0.5f);
    Application app(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    REQUIRE(root.Value()->TryAddChild(screen.element));
    const auto layout = [&]() noexcept {
        return static_cast<bool>(app.PrepareLayout(Geometry::Root(ViewModelConvertArea, {}), 1));
    };

    REQUIRE(layout());
    ViewModelConvertCounter applied(bench, ViewModelConvertTarget(bench, screen), "value");
    REQUIRE(applied.ready);
    {
        auto slider = bench.objects.ResolveForWrite<SliderWidget>(
            bench.access, ViewModelConvertTarget(bench, screen));
        REQUIRE(slider);
        REQUIRE(slider.Value().Get().Value()->SetValue(0.125f));
    }

    CHECK(applied.count == 1);
    for (int32 frame = 0; frame < 3; ++frame) {
        REQUIRE(layout());
    }

    CHECK(ViewModelConvertValue(bench, screen) == 0.125f);
    CHECK(applied.count == 1);
    CHECK(warnings.UiWarnings() == 0);
    (void)root.Value()->RemoveChild(*screen.element);
    ViewModelConvertRelease(bench, screen);
}

// 기본 변환 모음(ViewModelConversions): Not(Box.checked) → checked, BoolToVisibility(Box.checked,
// Collapsed, Visible) → visibility(enum 상수), FloatToText(First.health) → TextLabel text.
TEST(UiWidget_ViewModelConversionDefaultLibrary) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const TypeId library = GeneratedType<ViewModelConversions>::Id();
    ViewModelConvertAsset made(bench, GeneratedType<CheckBoxWidget>::Id());
    REQUIRE(made.ready);
    const Guid checked = ViewModelField(bench, made.target, "checked");
    const ViewModelConvertSpec invert[] = {ViewModelConvertPath(ViewModelConvertBox, checked)};
    REQUIRE(made.Convert(0, "checked", library, ViewModelConvertFunction(bench, library, "Not"),
                         invert));
    const ViewModelConvertSpec shown[] = {ViewModelConvertPath(ViewModelConvertBox, checked),
                                          ViewModelConvertConstant("Collapsed"),
                                          ViewModelConvertConstant("Visible")};
    REQUIRE(made.Convert(1, "visibility", library,
                         ViewModelConvertFunction(bench, library, "BoolToVisibility"), shown));
    auto compiled = ViewModelCompile(bench, made.asset, allocator);
    REQUIRE(compiled);
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle box = ViewModelMakeBox(bench, keep, true);
    REQUIRE(!box.IsNull());
    const ViewModelConvertSource sources[] = {{"Box", box}};
    ViewModelConvertScreen screen;
    REQUIRE(ViewModelConvertMake(bench, compiled.Value(), sources, screen));
    const auto visibility = [&]() noexcept {
        auto widget =
            bench.objects.Resolve<Widget>(bench.access, ViewModelConvertTarget(bench, screen));
        return widget ? widget.Value().Get().Value()->GetVisibility() : Visibility::Hidden;
    };

    CHECK(!ViewModelIsChecked(bench, ViewModelConvertTarget(bench, screen)));
    CHECK(visibility() == Visibility::Collapsed);
    {
        auto model = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, box);
        REQUIRE(model);
        model.Value().Get().Value()->SetChecked(false);
    }

    CHECK(ViewModelIsChecked(bench, ViewModelConvertTarget(bench, screen)));
    CHECK(visibility() == Visibility::Visible);
    ViewModelConvertRelease(bench, screen);

    ViewModelConvertAsset label(bench, GeneratedType<TextLabelWidget>::Id());
    REQUIRE(label.ready);
    const ViewModelConvertSpec text[] = {
        ViewModelConvertPath(ViewModelConvertFirst, ViewModelConvertHealth(bench))};
    REQUIRE(label.Convert(0, "text", library,
                          ViewModelConvertFunction(bench, library, "FloatToText"), text));
    auto labelTemplate = ViewModelCompile(bench, label.asset, allocator);
    REQUIRE(labelTemplate);
    ViewModelConvertModels models(bench, allocator);
    REQUIRE(models.ready);
    const ViewModelConvertSource stats[] = {{"First", models.first}};
    ViewModelConvertScreen labelScreen;
    auto shaper = SharedPtr<ViewModelConvertShaper>::TryMake(allocator);
    REQUIRE(shaper);
    REQUIRE(ViewModelConvertMake(bench, labelTemplate.Value(), stats, labelScreen, "LabelScreen",
                                 shaper.Value()));
    const auto shows = [&](float value) noexcept {
        auto widget = bench.objects.Resolve<TextLabelWidget>(
            bench.access, ViewModelConvertTarget(bench, labelScreen));
        return widget && widget.Value().Get().Value()->GetText().IsIdentical(
                             ViewModelConversions::FloatToText(value));
    };

    CHECK(shows(0.25f));
    REQUIRE(ViewModelConvertSetHealth(bench, models.first, 0.5f));
    CHECK(shows(0.5f));
    CHECK(warnings.UiWarnings() == 0);
    ViewModelConvertRelease(bench, labelScreen);
}

// Compile 거절(53.5.3절 7항): RUI1017 다섯 경우(함수 없음 NotFound, 허용 함수가 아님 Unsupported,
// 인자 수 InvalidArgument, 형식 불일치 TypeMismatch, TwoWay·OneWayToSource InvalidArgument), 결합
// 소스 필드와 변환 함께·결합 없는 변환 RUI1012, 인자 소스 없음 RUI1014, 인자 필드·인자 중간 단계
// Notify 없음 RUI1015(OneTime은 성공). 자료 API는 빈 결합 id·같은 결합의 두 변환을 거절한다.
TEST(UiWidget_ViewModelConversionCompileChecks) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(ViewModelConvertRegister(bench));
    const TypeId math = GeneratedType<ViewModelFixtureMath>::Id();
    const TypeId screenType = GeneratedType<ViewModelFixtureScreen>::Id();
    const TypeId library = GeneratedType<ViewModelConversions>::Id();
    const Guid health = ViewModelConvertHealth(bench);
    const Guid quiet =
        ViewModelConvertField(bench, GeneratedType<ViewModelFixtureStats>::Id(), "quiet");
    const Guid sum = ViewModelConvertFunction(bench, math, "Sum");
    const ViewModelConvertSpec two[] = {ViewModelConvertPath(ViewModelConvertFirst, health),
                                        ViewModelConvertPath(ViewModelConvertSecond, health)};
    struct Case {
        TypeId owner;
        Guid function;
        Span<const ViewModelConvertSpec> arguments;
        ViewModelBindingMode mode = ViewModelBindingMode::OneWay;
        Guid sourceField{};
    };

    WidgetCompileDiagnosticCode code = WidgetCompileDiagnosticCode::None;
    const auto compileWith = [&](const Case& item) noexcept {
        ViewModelConvertAsset made(bench, GeneratedType<SliderWidget>::Id());
        if (!made.ready ||
            !made.Convert(0, "value", item.owner, item.function, item.arguments, item.mode,
                          ViewModelExecution::Immediate, item.sourceField)) {
            return ErrorCode::NotReady;
        }

        WidgetCompileDiagnostic diagnostic(allocator);
        auto compiled = ViewModelCompile(bench, made.asset, allocator, &diagnostic);
        code = diagnostic.code;
        return compiled ? ErrorCode::None : compiled.Error();
    };

    constexpr auto Invalid = WidgetCompileDiagnosticCode::ViewModelConversionInvalid;
    CHECK(compileWith({math, sum, two}) == ErrorCode::None);
    CHECK(compileWith({math, ViewModelTestId(999), two}) == ErrorCode::NotFound);
    CHECK(code == Invalid);
    const ViewModelConvertSpec one[] = {ViewModelConvertPath(ViewModelConvertFirst, health)};
    CHECK(compileWith({math, ViewModelConvertFunction(bench, math, "Twice"), one}) ==
          ErrorCode::Unsupported);
    CHECK(code == Invalid);
    CHECK(compileWith({math, ViewModelConvertFunction(bench, math, "Touch"), one}) ==
          ErrorCode::Unsupported);
    CHECK(code == Invalid);
    CHECK(compileWith({screenType, ViewModelConvertFunction(bench, screenType, "Bump"), one}) ==
          ErrorCode::Unsupported);
    CHECK(code == Invalid);
    CHECK(compileWith({math, sum, one}) == ErrorCode::InvalidArgument);
    CHECK(code == Invalid);
    const ViewModelConvertSpec word[] = {ViewModelConvertPath(ViewModelConvertFirst, health),
                                         ViewModelConvertConstant("abc")};
    CHECK(compileWith({math, sum, word}) == ErrorCode::TypeMismatch);
    CHECK(code == Invalid);
    CHECK(compileWith({library, ViewModelConvertFunction(bench, library, "Not"), one}) ==
          ErrorCode::TypeMismatch);
    CHECK(code == Invalid);
    CHECK(compileWith({library, ViewModelConvertFunction(bench, library, "FloatToText"), one}) ==
          ErrorCode::TypeMismatch);
    CHECK(code == Invalid);
    CHECK(compileWith({math, sum, two, ViewModelBindingMode::TwoWay}) ==
          ErrorCode::InvalidArgument);
    CHECK(code == Invalid);
    CHECK(compileWith({math, sum, two, ViewModelBindingMode::OneWayToSource}) ==
          ErrorCode::InvalidArgument);
    CHECK(code == Invalid);

    CHECK(compileWith({math, sum, two, ViewModelBindingMode::OneWay, health}) ==
          ErrorCode::InvalidArgument);
    CHECK(code == WidgetCompileDiagnosticCode::BindingInvalid);
    const ViewModelConvertSpec missing[] = {ViewModelConvertPath(ViewModelTestId(998), health),
                                            ViewModelConvertPath(ViewModelConvertSecond, health)};
    CHECK(compileWith({math, sum, missing}) == ErrorCode::NotFound);
    CHECK(code == WidgetCompileDiagnosticCode::ViewModelSourceMissing);
    const ViewModelConvertSpec silent[] = {ViewModelConvertPath(ViewModelConvertFirst, quiet),
                                           ViewModelConvertPath(ViewModelConvertSecond, health)};
    CHECK(compileWith({math, sum, silent}) == ErrorCode::InvalidArgument);
    CHECK(code == WidgetCompileDiagnosticCode::ViewModelNotifyMissing);
    CHECK(compileWith({math, sum, silent, ViewModelBindingMode::OneTime}) == ErrorCode::None);
    const Guid quietStats =
        ViewModelConvertField(bench, GeneratedType<ViewModelFixturePlayer>::Id(), "quietStats");
    const ViewModelConvertSpec hop[] = {
        ViewModelConvertPath(ViewModelConvertPlayer, health, quietStats),
        ViewModelConvertPath(ViewModelConvertSecond, health)};
    CHECK(compileWith({math, sum, hop}) == ErrorCode::InvalidArgument);
    CHECK(code == WidgetCompileDiagnosticCode::ViewModelNotifyMissing);
    CHECK(compileWith({math, sum, hop, ViewModelBindingMode::OneTime}) == ErrorCode::None);

    ViewModelConvertAsset orphan(bench, GeneratedType<SliderWidget>::Id());
    REQUIRE(orphan.ready);
    REQUIRE(orphan.AddConversion(ViewModelTestId(997), math, sum, two));
    CHECK(orphan.AddConversion(ViewModelTestId(997), math, sum, two).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(orphan.AddConversion(Guid{}, math, sum, two).Error() == ErrorCode::InvalidArgument);
    WidgetCompileDiagnostic diagnostic(allocator);
    auto compiled = ViewModelCompile(bench, orphan.asset, allocator, &diagnostic);
    CHECK(!compiled);
    CHECK(compiled.Error() == ErrorCode::NotFound);
    CHECK(diagnostic.code == WidgetCompileDiagnosticCode::BindingInvalid);
}

} // namespace rocks::ui
