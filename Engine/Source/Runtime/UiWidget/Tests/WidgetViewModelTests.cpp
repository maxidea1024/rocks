#include "WarningCapture.h"
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Extensions/UserWidgetExtension.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>

// ViewModel 정의·소스·확장 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md
// 53.5.1절 — UH1a1: 수동·CreateInstance 소스, 위젯·자기 소스, 교체, null 소스, 파생 병합, 확장
// API).
namespace rocks::ui {

namespace {

// 정의·결합 id다(시험마다 low만 바꾼다).
constexpr uint64 ViewModelTestIdHigh = 0x564D54455354ull;

constexpr Guid ViewModelTestId(uint64 low) noexcept {
    return Guid{ViewModelTestIdHigh, low};
}

struct ViewModelBench {
    explicit ViewModelBench(Allocator& allocator) noexcept
        : types(allocator), modules(types, allocator), objects(allocator, types, {0x564D5442, 1}),
          keep(allocator), access(objects.OwnerAccess()), scope(access) {
    }

    TypeRegistry types;
    ModuleRegistration modules;
    ObjectRegistry objects;
    Array<RootRef<WidgetAsset>> keep;
    ObjectAccessContext access;
    ObjectAccessScope scope;
};

// 새 WidgetAsset(트리 포함)이다.
ObjectHandle ViewModelMakeAsset(ViewModelBench& bench) noexcept {
    auto made =
        bench.objects.NewObject<WidgetAsset>(bench.access, GeneratedType<WidgetAsset>::Id());
    if (!made) {
        return {};
    }

    auto asset = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, made.Value().Handle());
    if (!asset || !asset.Value().Get().Value()->Initialize(bench.objects)) {
        return {};
    }

    const ObjectHandle handle = made.Value().Handle();
    return bench.keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

// asset 트리에 type의 name Widget을 만든다. root가 참이면 트리 root로 세운다.
ObjectHandle ViewModelConstruct(ViewModelBench& bench, ObjectHandle asset, TypeId type,
                                StringView name, bool root) noexcept {
    auto owner = bench.objects.Resolve<WidgetAsset>(bench.access, asset);
    if (!owner) {
        return {};
    }

    auto tree = bench.objects.ResolveForWrite<WidgetTree>(bench.access,
                                                          owner.Value().Get().Value()->Tree());
    if (!tree) {
        return {};
    }

    auto made = tree.Value().Get().Value()->ConstructWidget(bench.objects, type, name);
    if (!made) {
        return {};
    }

    if (root && !tree.Value().Get().Value()->SetRoot(bench.objects, made.Value().Handle())) {
        return {};
    }

    return made.Value().Handle();
}

Guid ViewModelStableId(ViewModelBench& bench, ObjectHandle widget) noexcept {
    auto borrowed = bench.objects.Resolve<Widget>(bench.access, widget);
    return borrowed ? borrowed.Value().Get().Value()->StableId() : Guid{};
}

// object의 도구 이름 field의 필드 id다.
Guid ViewModelField(ViewModelBench& bench, ObjectHandle object, StringView field) noexcept {
    PropertyPathBuffer path;
    if (!ParsePropertyPath(bench.objects, bench.access, object, field, path)) {
        return {};
    }

    return path.steps[0].fieldId;
}

// asset의 ViewModel 자료를 만든다.
ObjectHandle ViewModelData(ViewModelBench& bench, ObjectHandle asset) noexcept {
    auto owner = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, asset);
    if (!owner) {
        return {};
    }

    auto created = owner.Value().Get().Value()->CreateExtension(
        bench.objects, GeneratedType<ViewModelAssetData>::Id());
    return created ? created.Value().Handle() : ObjectHandle{};
}

template <class Model>
Result<void> ViewModelDefine(ViewModelBench& bench, ObjectHandle data, Guid id, StringView name,
                             ViewModelCreation creation, bool settable = false) noexcept {
    auto models = bench.objects.ResolveForWrite<ViewModelAssetData>(bench.access, data);
    if (!models) {
        return Result<void>::Failure(models.Error());
    }

    ViewModelDefinition definition(bench.objects.ObjectAllocator());
    if (auto named = definition.name.TryAssign(name); !named) {
        return named;
    }

    definition.id = id;
    definition.type = GeneratedType<Model>::Id();
    definition.creation = creation;
    definition.settable = settable;
    return models.Value().Get().Value()->AddDefinition(definition);
}

Result<void> ViewModelBind(ViewModelBench& bench, ObjectHandle data,
                           const ViewModelBinding& binding) noexcept {
    auto models = bench.objects.ResolveForWrite<ViewModelAssetData>(bench.access, data);
    return models ? models.Value().Get().Value()->AddBinding(binding)
                  : Result<void>::Failure(models.Error());
}

Result<WidgetTemplate> ViewModelCompile(ViewModelBench& bench, ObjectHandle asset,
                                        Allocator& allocator,
                                        WidgetCompileDiagnostic* diagnostic = nullptr) noexcept {
    auto owner = bench.objects.Resolve<WidgetAsset>(bench.access, asset);
    if (!owner) {
        return Result<WidgetTemplate>::Failure(owner.Error());
    }

    return owner.Value().Get().Value()->Compile(bench.objects, allocator, nullptr, diagnostic);
}

// 인스턴스 트리에서 name Widget이다.
ObjectHandle ViewModelFind(ViewModelBench& bench, const UserWidget& screen,
                           StringView name) noexcept {
    auto tree = bench.objects.Resolve<WidgetTree>(bench.access, screen.Tree());
    if (!tree) {
        return {};
    }

    auto found = tree.Value().Get().Value()->FindWidget(bench.objects, name);
    return found ? found.Value() : ObjectHandle{};
}

// 인스턴스의 WidgetViewModels 구독 수다.
usize ViewModelActive(ViewModelBench& bench, UserWidget& screen) noexcept {
    const ObjectHandle extension =
        screen.FindExtension(bench.objects, GeneratedType<WidgetViewModels>::Id());
    auto models = bench.objects.Resolve<WidgetViewModels>(bench.access, extension);
    return models ? models.Value().Get().Value()->ActiveBindingCount() : 0;
}

} // namespace

// CreateInstance 소스는 Construct마다 새 객체이고 Destruct가 비운다. settable이 아니면 바꿀 수
// 없고, 수동 소스의 오류는 셋이다(NotFound·InvalidArgument·TypeMismatch). 비어 있는 수동 소스는
// 선택이라 경고가 없다(UE MVVMViewBlueprintCompiler.cpp 2781–2785행).
TEST(UiWidget_ViewModelCreateInstanceRenewsPerConstruct) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle display =
        ViewModelConstruct(bench, asset, GeneratedType<CheckBoxWidget>::Id(), "display", true);
    REQUIRE(!display.IsNull());
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!data.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelTestId(1), "Auto",
                                            ViewModelCreation::CreateInstance));
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelTestId(2), "Manual",
                                            ViewModelCreation::Manual));
    const Guid checked = ViewModelField(bench, display, "checked");
    const Guid enabled = ViewModelField(bench, display, "enabled");
    const Guid target = ViewModelStableId(bench, display);
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(3),
                           .source = ViewModelTestId(1),
                           .sourceField = checked,
                           .widget = target,
                           .targetField = enabled}));
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(4),
                           .source = ViewModelTestId(2),
                           .sourceField = checked,
                           .widget = target,
                           .targetField = checked}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "AutoScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto other = bench.objects.NewObject<ProgressBarWidget>(bench.access,
                                                            GeneratedType<ProgressBarWidget>::Id());
    REQUIRE(other);
    CHECK(screen.SetViewModel(bench.objects, "Auto", {}).Error() == ErrorCode::InvalidArgument);
    CHECK(screen.SetViewModel(bench.objects, "Manual", other.Value().Handle()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(screen.SetViewModel(bench.objects, "Missing", {}).Error() == ErrorCode::NotFound);
    auto before = screen.ViewModel(bench.objects, "Auto");
    REQUIRE(before);
    CHECK(before.Value().IsNull());

    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    auto first = screen.ViewModel(bench.objects, "Auto");
    REQUIRE(first);
    REQUIRE(!first.Value().IsNull());
    const ObjectHandle shown = ViewModelFind(bench, screen, "display");
    auto box = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, shown);
    REQUIRE(box);
    CHECK(!box.Value().Get().Value()->IsEnabled());
    {
        auto model = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, first.Value());
        REQUIRE(model);
        model.Value().Get().Value()->SetChecked(true);
    }

    CHECK(box.Value().Get().Value()->IsEnabled());
    CHECK(ViewModelActive(bench, screen) == 1);
    CHECK(warnings.UiWarnings() == 0);

    screen.ReleaseElements();
    auto cleared = screen.ViewModel(bench.objects, "Auto");
    REQUIRE(cleared);
    CHECK(cleared.Value().IsNull());
    CHECK(ViewModelActive(bench, screen) == 0);
    auto again = screen.TakeElement(bench.objects);
    REQUIRE(again);
    auto second = screen.ViewModel(bench.objects, "Auto");
    REQUIRE(second);
    CHECK(!second.Value().IsNull() && second.Value() != first.Value());
    CHECK(!box.Value().Get().Value()->IsEnabled());
    screen.ReleaseElements();
    CHECK(warnings.UiWarnings() == 0);
}

// Construct 뒤 소스를 바꾸면 새 소스의 결합을 한 번 실행하고 옛 소스 통지는 더 오지 않는다(UE
// UMVVMView::SetViewModel). 빈 handle은 소스를 비우고 대상 값을 그대로 둔다.
TEST(UiWidget_ViewModelReplacementMovesSubscription) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle display =
        ViewModelConstruct(bench, asset, GeneratedType<CheckBoxWidget>::Id(), "display", true);
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!display.IsNull() && !data.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelTestId(11), "Model",
                                            ViewModelCreation::Manual));
    const Guid checked = ViewModelField(bench, display, "checked");
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(12),
                           .source = ViewModelTestId(11),
                           .sourceField = checked,
                           .widget = ViewModelStableId(bench, display),
                           .targetField = checked}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "SwapScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto oldRef =
        bench.objects.NewObject<CheckBoxWidget>(bench.access, GeneratedType<CheckBoxWidget>::Id());
    auto newRef =
        bench.objects.NewObject<CheckBoxWidget>(bench.access, GeneratedType<CheckBoxWidget>::Id());
    REQUIRE(oldRef && newRef);
    auto oldModel =
        bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, oldRef.Value().Handle());
    auto newModel =
        bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, newRef.Value().Handle());
    REQUIRE(oldModel && newModel);
    newModel.Value().Get().Value()->SetChecked(true);
    REQUIRE(screen.SetViewModel(bench.objects, "Model", oldRef.Value().Handle()));
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    auto box = bench.objects.ResolveForWrite<CheckBoxWidget>(
        bench.access, ViewModelFind(bench, screen, "display"));
    REQUIRE(box);
    CHECK(!box.Value().Get().Value()->IsChecked());

    REQUIRE(screen.SetViewModel(bench.objects, "Model", newRef.Value().Handle()));
    CHECK(box.Value().Get().Value()->IsChecked());
    oldModel.Value().Get().Value()->SetChecked(true);
    newModel.Value().Get().Value()->SetChecked(false);
    CHECK(!box.Value().Get().Value()->IsChecked());
    oldModel.Value().Get().Value()->SetChecked(false);
    oldModel.Value().Get().Value()->SetChecked(true);
    CHECK(!box.Value().Get().Value()->IsChecked());
    CHECK(ViewModelActive(bench, screen) == 1);

    REQUIRE(screen.SetViewModel(bench.objects, "Model", {}));
    CHECK(ViewModelActive(bench, screen) == 0);
    newModel.Value().Get().Value()->SetChecked(true);
    CHECK(!box.Value().Get().Value()->IsChecked());
    // 수동 소스는 선택이라 비워도 경고가 없다.
    CHECK(warnings.UiWarnings() == 0);
    screen.ReleaseElements();
}

// optional이 아닌 정의의 소스가 비면 결합을 실행하지 않고 결합마다 한 번 Warning이다(UE
// MVVMView.cpp 697–713행).
TEST(UiWidget_ViewModelEmptyRequiredSourceWarnsOnce) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle display =
        ViewModelConstruct(bench, asset, GeneratedType<CheckBoxWidget>::Id(), "display", true);
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!display.IsNull() && !data.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelTestId(21), "Model",
                                            ViewModelCreation::CreateInstance, true));
    const Guid checked = ViewModelField(bench, display, "checked");
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(22),
                           .source = ViewModelTestId(21),
                           .sourceField = checked,
                           .widget = ViewModelStableId(bench, display),
                           .targetField = checked}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "EmptyScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    CHECK(warnings.UiWarnings() == 0);
    REQUIRE(screen.SetViewModel(bench.objects, "Model", {}));
    CHECK(warnings.UiWarnings() == 1);
    CHECK(ViewModelActive(bench, screen) == 0);
    screen.ReleaseElements();
    // 다시 Construct하면 CreateInstance가 새 소스를 만든다(경고 없음).
    auto again = screen.TakeElement(bench.objects);
    REQUIRE(again);
    CHECK(warnings.UiWarnings() == 1);
    CHECK(ViewModelActive(bench, screen) == 1);
    screen.ReleaseElements();
}

// 트리 위젯 소스와 자기(UserWidget) 소스도 결합한다(UE 위젯·자기 소스 — 53.5.1절 2항).
TEST(UiWidget_ViewModelWidgetAndSelfSources) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    const ObjectHandle frame =
        ViewModelConstruct(bench, asset, GeneratedType<BorderWidget>::Id(), "frame", true);
    const ObjectHandle display =
        ViewModelConstruct(bench, asset, GeneratedType<CheckBoxWidget>::Id(), "display", false);
    REQUIRE(!frame.IsNull() && !display.IsNull());
    {
        auto border = bench.objects.ResolveForWrite<BorderWidget>(bench.access, frame);
        REQUIRE(border);
        REQUIRE(border.Value().Get().Value()->SetContent(bench.objects, display));
    }

    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(!data.IsNull());
    const Guid enabled = ViewModelField(bench, display, "enabled");
    const Guid checked = ViewModelField(bench, display, "checked");
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(31),
                           .sourceKind = ViewModelSourceKind::Widget,
                           .source = ViewModelStableId(bench, frame),
                           .sourceField = enabled,
                           .widget = ViewModelStableId(bench, display),
                           .targetField = enabled}));
    REQUIRE(ViewModelBind(bench, data,
                          {.id = ViewModelTestId(32),
                           .sourceKind = ViewModelSourceKind::Self,
                           .sourceField = enabled,
                           .widget = ViewModelStableId(bench, display),
                           .targetField = checked}));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "SourceScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    auto box = bench.objects.ResolveForWrite<CheckBoxWidget>(
        bench.access, ViewModelFind(bench, screen, "display"));
    auto border = bench.objects.ResolveForWrite<BorderWidget>(
        bench.access, ViewModelFind(bench, screen, "frame"));
    REQUIRE(box && border);
    CHECK(box.Value().Get().Value()->IsEnabled());
    CHECK(box.Value().Get().Value()->IsChecked());
    border.Value().Get().Value()->SetEnabled(false);
    CHECK(!box.Value().Get().Value()->IsEnabled());
    screen.SetEnabled(false);
    CHECK(!box.Value().Get().Value()->IsChecked());
    CHECK(ViewModelActive(bench, screen) == 2);
    screen.ReleaseElements();
}

// 파생 에셋은 부모 확장 자료 뒤에 자기 자료를 합친다: 부모 정의를 자식 결합이 쓴다. 사슬 안의 정의
// 이름 충돌은 RUI1013, 없는 소스는 RUI1014, 같은 대상 필드 둘은 BindingInvalid다.
TEST(UiWidget_ViewModelDerivedAssetMergesExtensions) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    const ObjectHandle parent = ViewModelMakeAsset(bench);
    const ObjectHandle display =
        ViewModelConstruct(bench, parent, GeneratedType<CheckBoxWidget>::Id(), "display", true);
    const ObjectHandle parentData = ViewModelData(bench, parent);
    REQUIRE(!display.IsNull() && !parentData.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, parentData, ViewModelTestId(41), "Model",
                                            ViewModelCreation::Manual));
    const Guid checked = ViewModelField(bench, display, "checked");
    const Guid enabled = ViewModelField(bench, display, "enabled");
    const Guid target = ViewModelStableId(bench, display);

    // child가 asset의 부모를 parent로 정하고 ViewModel 자료를 만든다.
    const auto makeChild = [&]() noexcept -> ObjectHandle {
        const ObjectHandle child = ViewModelMakeAsset(bench);
        auto owner = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, child);
        if (!owner || !owner.Value().Get().Value()->SetParentAsset(bench.objects, parent)) {
            return {};
        }

        return child;
    };

    const ObjectHandle child = makeChild();
    REQUIRE(!child.IsNull());
    const ObjectHandle childData = ViewModelData(bench, child);
    REQUIRE(!childData.IsNull());
    REQUIRE(ViewModelBind(bench, childData,
                          {.id = ViewModelTestId(42),
                           .source = ViewModelTestId(41),
                           .sourceField = checked,
                           .widget = target,
                           .targetField = enabled}));
    auto compiled = ViewModelCompile(bench, child, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "DerivedScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto modelRef =
        bench.objects.NewObject<CheckBoxWidget>(bench.access, GeneratedType<CheckBoxWidget>::Id());
    REQUIRE(modelRef);
    REQUIRE(screen.SetViewModel(bench.objects, "Model", modelRef.Value().Handle()));
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    auto box = bench.objects.ResolveForWrite<CheckBoxWidget>(
        bench.access, ViewModelFind(bench, screen, "display"));
    REQUIRE(box);
    CHECK(!box.Value().Get().Value()->IsEnabled());
    {
        auto model =
            bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, modelRef.Value().Handle());
        REQUIRE(model);
        model.Value().Get().Value()->SetChecked(true);
    }

    CHECK(box.Value().Get().Value()->IsEnabled());
    screen.ReleaseElements();

    // 사슬 안 같은 이름 정의는 RUI1013이다.
    const ObjectHandle clash = makeChild();
    const ObjectHandle clashData = ViewModelData(bench, clash);
    REQUIRE(!clash.IsNull() && !clashData.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, clashData, ViewModelTestId(43), "Model",
                                            ViewModelCreation::Manual));
    WidgetCompileDiagnostic diagnostic(allocator);
    auto clashed = ViewModelCompile(bench, clash, allocator, &diagnostic);
    CHECK(!clashed && clashed.Error() == ErrorCode::AlreadyExists);
    CHECK(diagnostic.code == WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid);

    // 없는 소스 정의는 RUI1014다.
    const ObjectHandle missing = makeChild();
    const ObjectHandle missingData = ViewModelData(bench, missing);
    REQUIRE(!missing.IsNull() && !missingData.IsNull());
    REQUIRE(ViewModelBind(bench, missingData,
                          {.id = ViewModelTestId(44),
                           .source = ViewModelTestId(99),
                           .sourceField = checked,
                           .widget = target,
                           .targetField = enabled}));
    auto lost = ViewModelCompile(bench, missing, allocator, &diagnostic);
    CHECK(!lost && lost.Error() == ErrorCode::NotFound);
    CHECK(diagnostic.code == WidgetCompileDiagnosticCode::ViewModelSourceMissing);

    // 같은 대상 필드에 둘째 결합이면 BindingInvalid다.
    const ObjectHandle twice = makeChild();
    const ObjectHandle twiceData = ViewModelData(bench, twice);
    REQUIRE(!twice.IsNull() && !twiceData.IsNull());
    for (const uint64 low : {45ull, 46ull}) {
        REQUIRE(ViewModelBind(bench, twiceData,
                              {.id = ViewModelTestId(low),
                               .source = ViewModelTestId(41),
                               .sourceField = checked,
                               .widget = target,
                               .targetField = enabled}));
    }

    auto doubled = ViewModelCompile(bench, twice, allocator, &diagnostic);
    CHECK(!doubled && doubled.Error() == ErrorCode::AlreadyExists);
    CHECK(diagnostic.code == WidgetCompileDiagnosticCode::BindingInvalid);
}

// 정의 검사: UH1a2 생성 방식은 아직 Unsupported, Abstract 클래스의 CreateInstance도 Unsupported다
// (RUI1013).
TEST(UiWidget_ViewModelDefinitionChecks) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    const auto check = [&](ViewModelCreation creation, bool abstract) noexcept {
        const ObjectHandle asset = ViewModelMakeAsset(bench);
        const ObjectHandle data = ViewModelData(bench, asset);
        if (asset.IsNull() || data.IsNull()) {
            return false;
        }

        auto defined =
            abstract ? ViewModelDefine<Widget>(bench, data, ViewModelTestId(51), "Model", creation)
                     : ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelTestId(51), "Model",
                                                       creation);
        if (!defined) {
            return false;
        }

        WidgetCompileDiagnostic diagnostic(allocator);
        auto compiled = ViewModelCompile(bench, asset, allocator, &diagnostic);
        return !compiled && compiled.Error() == ErrorCode::Unsupported &&
               diagnostic.code == WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid;
    };

    CHECK(check(ViewModelCreation::GlobalCollection, false));
    CHECK(check(ViewModelCreation::PropertyPath, false));
    CHECK(check(ViewModelCreation::Resolver, false));
    CHECK(check(ViewModelCreation::Context, false));
    CHECK(check(ViewModelCreation::CreateInstance, true));
}

// 확장 API(UE AddExtension·GetExtension·RemoveExtension): 파생이 아닌 클래스는 TypeMismatch, 뗀
// 확장을 다시 떼면 NotFound, ViewModel 확장이 없으면 SetViewModel이 NotFound다.
TEST(UiWidget_UserWidgetExtensionApi) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    auto made = bench.objects.NewObject<UserWidget>(bench.access, GeneratedType<UserWidget>::Id(),
                                                    {}, "PlainScreen");
    REQUIRE(made);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, made.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    CHECK(screen.AddExtension(bench.objects, GeneratedType<CheckBoxWidget>::Id()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(screen.SetViewModel(bench.objects, "Model", {}).Error() == ErrorCode::NotFound);
    auto added = screen.AddExtension(bench.objects, GeneratedType<WidgetViewModels>::Id());
    REQUIRE(added);
    CHECK(screen.FindExtension(bench.objects, GeneratedType<UserWidgetExtension>::Id()) ==
          added.Value());
    CHECK(screen.Extensions().Size() == 1);
    auto second = screen.AddExtension(bench.objects, GeneratedType<WidgetViewModels>::Id());
    REQUIRE(second);
    CHECK(second.Value() != added.Value());
    REQUIRE(screen.RemoveExtension(bench.objects, added.Value()));
    CHECK(screen.RemoveExtension(bench.objects, added.Value()).Error() == ErrorCode::NotFound);
    CHECK(screen.Extensions().Size() == 1);
}

} // namespace rocks::ui
