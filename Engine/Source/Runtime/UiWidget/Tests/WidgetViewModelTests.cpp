#include "WarningCapture.h"
#include "ViewModelTestSupport.h"
#include <TestSupport/Test.h>

// ViewModel 정의·소스·확장 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md
// 53.5.1절 — UH1a1: 수동·CreateInstance 소스, 위젯·자기 소스, 교체, null 소스, 파생 병합, 확장
// API).
namespace rocks::ui {
namespace {

// 인스턴스의 WidgetViewModels 문맥 자손 수다.
usize ViewModelContextChildren(ViewModelBench& bench, const UserWidget& screen) noexcept {
    const ObjectHandle extension =
        screen.FindExtension(bench.objects, GeneratedType<WidgetViewModels>::Id());
    auto models = bench.objects.Resolve<WidgetViewModels>(bench.access, extension);
    return models ? models.Value().Get().Value()->ContextChildCount() : 0;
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
    const uint64 twiceIds[] = {45, 46};
    for (const uint64 low : twiceIds) {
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

// 정의 검사(RUI1013, 53.5.1절 10항): 생성 방식 자료가 비었거나(모음 이름·경로·해석기 클래스)
// 해석기 클래스가 Abstract·해석기가 아니면 거절하고, Abstract 클래스의 CreateInstance도 거절한다.
// 문맥 정의는 Compile되지만 설정할 수 없다.
TEST(UiWidget_ViewModelDefinitionChecks) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    // fill이 정의를 고친 뒤 Compile이 실패하고 진단이 RUI1013인지 본다(오류 코드는 error에).
    const auto compileWith = [&](auto fill, ErrorCode& error) noexcept {
        const ObjectHandle asset = ViewModelMakeAsset(bench);
        const ObjectHandle data = ViewModelData(bench, asset);
        ViewModelDefinition definition(bench.objects.ObjectAllocator());
        if (asset.IsNull() || data.IsNull() ||
            !ViewModelFill<CheckBoxWidget>(definition, ViewModelTestId(51), "Model",
                                           ViewModelCreation::Manual)) {
            return false;
        }

        fill(definition);
        if (!ViewModelAddDefinition(bench, data, definition)) {
            return false;
        }

        WidgetCompileDiagnostic diagnostic(allocator);
        auto compiled = ViewModelCompile(bench, asset, allocator, &diagnostic);
        if (compiled) {
            return false;
        }

        error = compiled.Error();
        return diagnostic.code == WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid;
    };

    ErrorCode error = ErrorCode::NotReady;
    CHECK(compileWith(
        [](ViewModelDefinition& definition) noexcept {
            definition.creation = ViewModelCreation::GlobalCollection;
        },
        error));
    CHECK(error == ErrorCode::InvalidArgument);
    CHECK(compileWith(
        [](ViewModelDefinition& definition) noexcept {
            definition.creation = ViewModelCreation::PropertyPath;
        },
        error));
    CHECK(error == ErrorCode::InvalidArgument);
    CHECK(compileWith(
        [](ViewModelDefinition& definition) noexcept {
            definition.creation = ViewModelCreation::Resolver;
        },
        error));
    CHECK(error == ErrorCode::InvalidArgument);
    CHECK(compileWith(
        [](ViewModelDefinition& definition) noexcept {
            definition.creation = ViewModelCreation::Resolver;
            definition.resolver = ClassRef<ViewModelResolver>::Of<ViewModelResolver>();
        },
        error));
    CHECK(error == ErrorCode::Unsupported);
    CHECK(compileWith(
        [](ViewModelDefinition& definition) noexcept {
            definition.creation = ViewModelCreation::Resolver;
            definition.resolver = ClassRef<ViewModelResolver>(GeneratedType<CheckBoxWidget>::Id());
        },
        error));
    CHECK(error == ErrorCode::TypeMismatch);
    CHECK(compileWith(
        [](ViewModelDefinition& definition) noexcept {
            definition.type = GeneratedType<Widget>::Id();
            definition.creation = ViewModelCreation::CreateInstance;
        },
        error));
    CHECK(error == ErrorCode::Unsupported);

    // 문맥은 Compile되고 늘 설정 불가다(settable을 켜도).
    const ObjectHandle asset = ViewModelMakeAsset(bench);
    REQUIRE(!ViewModelConstruct(bench, asset, GeneratedType<CheckBoxWidget>::Id(), "display", true)
                 .IsNull());
    const ObjectHandle data = ViewModelData(bench, asset);
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, data, ViewModelTestId(52), "Shared",
                                            ViewModelCreation::Context, true));
    auto compiled = ViewModelCompile(bench, asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "ContextOnly");
    REQUIRE(instance);
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle model = ViewModelMakeBox(bench, keep, true);
    REQUIRE(!model.IsNull());
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    CHECK(owner.Value().Get().Value()->SetViewModel(bench.objects, "Shared", model).Error() ==
          ErrorCode::InvalidArgument);
}

// 전역 모음(53.5.1절 10항 — UE UMVVMViewModelCollectionObject·HandleViewModelCollectionChanged):
// 가장 가까운 모음에서 (클래스, 이름)으로 찾고, Construct된 동안 더하기·빼기를 따라가며, 수동으로
// 설정한 정의는 따라가지 않는다. Destruct는 구독을 푼다.
TEST(UiWidget_ViewModelGlobalCollectionFollowsChanges) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ViewModelOneDisplay parts = ViewModelMakeOneDisplay(bench);
    REQUIRE(!parts.display.IsNull() && !parts.data.IsNull());
    ViewModelDefinition definition(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(definition, ViewModelTestId(61), "Party",
                                          ViewModelCreation::GlobalCollection, true));
    REQUIRE(definition.collectionName.TryAssign("PartyEntry"));
    definition.followCollection = true;
    REQUIRE(ViewModelAddDefinition(bench, parts.data, definition));
    REQUIRE(ViewModelBind(bench, parts.data,
                          {.id = ViewModelTestId(62),
                           .source = ViewModelTestId(61),
                           .sourceField = parts.checked,
                           .widget = ViewModelStableId(bench, parts.display),
                           .targetField = parts.checked}));
    auto compiled = ViewModelCompile(bench, parts.asset, allocator);
    REQUIRE(compiled);

    auto collectionRef = bench.objects.NewObject<ViewModelCollection>(
        bench.access, GeneratedType<ViewModelCollection>::Id());
    REQUIRE(collectionRef);
    const ObjectHandle collectionHandle = collectionRef.Value().Handle();
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle first = ViewModelMakeBox(bench, keep, true);
    const ObjectHandle second = ViewModelMakeBox(bench, keep, false);
    REQUIRE(!first.IsNull() && !second.IsNull());
    const TypeId boxType = GeneratedType<CheckBoxWidget>::Id();
    const auto collectionDo = [&](auto action) noexcept {
        auto collection =
            bench.objects.ResolveForWrite<ViewModelCollection>(bench.access, collectionHandle);
        return collection ? action(*collection.Value().Get().Value())
                          : Result<void>::Failure(collection.Error());
    };

    // 모음 API의 오류.
    auto progress = bench.objects.NewObject<ProgressBarWidget>(
        bench.access, GeneratedType<ProgressBarWidget>::Id());
    REQUIRE(progress);
    CHECK(collectionDo([&](ViewModelCollection& collection) noexcept {
              return collection.Add(bench.objects, boxType, "", first);
          }).Error() == ErrorCode::InvalidArgument);
    CHECK(collectionDo([&](ViewModelCollection& collection) noexcept {
              return collection.Add(bench.objects, boxType, "Wrong", progress.Value().Handle());
          }).Error() == ErrorCode::TypeMismatch);
    CHECK(collectionDo([&](ViewModelCollection& collection) noexcept {
              return collection.Remove(bench.objects, boxType, "PartyEntry");
          }).Error() == ErrorCode::NotFound);

    auto instance = compiled.Value().Instantiate(bench.objects, {}, "PartyScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    screen.SetViewModelCollection(collectionHandle);
    CHECK(screen.ViewModelCollectionHandle() == collectionHandle);
    // 트리 안 위젯에서도 가장 가까운 UserWidget의 모음을 찾는다.
    const ObjectHandle shown = ViewModelFind(bench, screen, "display");
    CHECK(UserWidget::NearestViewModelCollection(bench.objects, shown) == collectionHandle);

    // 아직 항목이 없다: 찾지 못함 Warning 하나와 결합 null Warning 하나다.
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    CHECK(warnings.UiWarnings() == 2);
    CHECK(!ViewModelIsChecked(bench, shown));

    REQUIRE(collectionDo([&](ViewModelCollection& collection) noexcept {
        return collection.Add(bench.objects, boxType, "PartyEntry", first);
    }));
    CHECK(collectionDo([&](ViewModelCollection& collection) noexcept {
              return collection.Add(bench.objects, boxType, "PartyEntry", second);
          }).Error() == ErrorCode::AlreadyExists);
    CHECK(ViewModelIsChecked(bench, shown));
    auto found = screen.ViewModel(bench.objects, "Party");
    REQUIRE(found);
    CHECK(found.Value() == first);
    CHECK(ViewModelActive(bench, screen) == 1);

    // 빼면 소스가 비고 대상 값은 그대로다(선택이 아니라 결합 Warning이 다시 하나).
    REQUIRE(collectionDo([&](ViewModelCollection& collection) noexcept {
        return collection.Remove(bench.objects, boxType, "PartyEntry");
    }));
    auto removed = screen.ViewModel(bench.objects, "Party");
    REQUIRE(removed);
    CHECK(removed.Value().IsNull());
    CHECK(ViewModelActive(bench, screen) == 0);
    CHECK(ViewModelIsChecked(bench, shown));
    CHECK(warnings.UiWarnings() == 3);

    // 수동으로 설정하면 모음 변화를 따라가지 않는다(UE bSetManually).
    REQUIRE(screen.SetViewModel(bench.objects, "Party", second));
    CHECK(!ViewModelIsChecked(bench, shown));
    REQUIRE(collectionDo([&](ViewModelCollection& collection) noexcept {
        return collection.Add(bench.objects, boxType, "PartyEntry", first);
    }));
    auto kept = screen.ViewModel(bench.objects, "Party");
    REQUIRE(kept);
    CHECK(kept.Value() == second);

    // Destruct는 구독을 푼다.
    screen.ReleaseElements();
    {
        auto collection =
            bench.objects.Resolve<ViewModelCollection>(bench.access, collectionHandle);
        REQUIRE(collection);
        CHECK(collection.Value().Get().Value()->Count() == 1);
    }

    {
        auto collection =
            bench.objects.ResolveForWrite<ViewModelCollection>(bench.access, collectionHandle);
        REQUIRE(collection);
        CHECK(!collection.Value().Get().Value()->OnChanged().IsBound());
    }

    CHECK(warnings.UiWarnings() == 3);
}

// 속성 경로(53.5.1절 10항): UserWidget에서 객체 참조 단계를 따라가 끝 객체를 소스로 쓴다. 객체
// 참조가 아닌 단계는 Warning과 null이다. 해석기(UE UMVVMViewModelContextResolver)는 Construct마다
// Resolve하고 Destruct·수동 덮기 때 Release하며, 다른 클래스를 돌려주면 버린다.
TEST(UiWidget_ViewModelPropertyPathAndResolver) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    auto resolverType = RegisterNativeClass<ViewModelTestResolver>(bench.types);
    REQUIRE(resolverType);
    ViewModelResolverCalls() = {};
    test::WarningCapture warnings;
    REQUIRE(warnings.started);

    // 필드 id: UserWidget.widgetTree → WidgetTree.rootWidget(= display).
    auto probe = bench.objects.NewObject<UserWidget>(bench.access, GeneratedType<UserWidget>::Id(),
                                                     {}, "PathProbe");
    REQUIRE(probe);
    const Guid treeField = ViewModelField(bench, probe.Value().Handle(), "widgetTree");
    const Guid focusField = ViewModelField(bench, probe.Value().Handle(), "focusable");
    const ViewModelOneDisplay parts = ViewModelMakeOneDisplay(bench);
    REQUIRE(!parts.display.IsNull() && !parts.data.IsNull());
    ObjectHandle assetTree;
    {
        auto asset = bench.objects.Resolve<WidgetAsset>(bench.access, parts.asset);
        REQUIRE(asset);
        assetTree = asset.Value().Get().Value()->Tree();
    }

    const Guid rootField = ViewModelField(bench, assetTree, "rootWidget");
    REQUIRE(treeField != Guid{} && rootField != Guid{} && focusField != Guid{});

    ViewModelDefinition byPath(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(byPath, ViewModelTestId(71), "Root",
                                          ViewModelCreation::PropertyPath));
    REQUIRE(byPath.path.TryPushBack(treeField));
    REQUIRE(byPath.path.TryPushBack(rootField));
    REQUIRE(ViewModelAddDefinition(bench, parts.data, byPath));
    ViewModelDefinition bad(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(bad, ViewModelTestId(72), "Bad",
                                          ViewModelCreation::PropertyPath, false));
    REQUIRE(bad.path.TryPushBack(focusField));
    bad.optional = true;
    REQUIRE(ViewModelAddDefinition(bench, parts.data, bad));
    ViewModelDefinition resolved(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(resolved, ViewModelTestId(73), "Resolved",
                                          ViewModelCreation::Resolver, true));
    resolved.resolver = ClassRef<ViewModelResolver>(ObjectTypeIdOf<ViewModelTestResolver>());
    REQUIRE(ViewModelAddDefinition(bench, parts.data, resolved));

    // 경로 소스의 checked → display enabled, 해석기 소스의 checked → display checked.
    const Guid enabled = ViewModelField(bench, parts.display, "enabled");
    const Guid target = ViewModelStableId(bench, parts.display);
    REQUIRE(ViewModelBind(bench, parts.data,
                          {.id = ViewModelTestId(74),
                           .source = ViewModelTestId(71),
                           .sourceField = parts.checked,
                           .widget = target,
                           .targetField = enabled}));
    REQUIRE(ViewModelBind(bench, parts.data,
                          {.id = ViewModelTestId(75),
                           .source = ViewModelTestId(73),
                           .sourceField = parts.checked,
                           .widget = target,
                           .targetField = parts.checked}));
    auto compiled = ViewModelCompile(bench, parts.asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "PathScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    const ObjectHandle shown = ViewModelFind(bench, screen, "display");
    auto byPathSource = screen.ViewModel(bench.objects, "Root");
    REQUIRE(byPathSource);
    CHECK(byPathSource.Value() == shown);
    // 객체 참조가 아닌 단계: Warning 하나, 선택이라 결합 Warning은 없다(결합도 없다).
    auto badSource = screen.ViewModel(bench.objects, "Bad");
    REQUIRE(badSource);
    CHECK(badSource.Value().IsNull());
    CHECK(warnings.UiWarnings() == 1);
    CHECK(ViewModelResolverCalls().resolves == 1);
    auto firstResolved = screen.ViewModel(bench.objects, "Resolved");
    REQUIRE(firstResolved);
    REQUIRE(!firstResolved.Value().IsNull());
    CHECK(!ViewModelIsChecked(bench, shown));
    {
        auto model =
            bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, firstResolved.Value());
        REQUIRE(model);
        model.Value().Get().Value()->SetChecked(true);
    }

    CHECK(ViewModelIsChecked(bench, shown));

    // Destruct는 해석기 소스를 한 번 Release하고, 다음 Construct는 다시 Resolve한다.
    screen.ReleaseElements();
    CHECK(ViewModelResolverCalls().releases == 1);
    CHECK(ViewModelResolverCalls().lastReleased == firstResolved.Value());
    auto again = screen.TakeElement(bench.objects);
    REQUIRE(again);
    CHECK(ViewModelResolverCalls().resolves == 2);
    auto secondResolved = screen.ViewModel(bench.objects, "Resolved");
    REQUIRE(secondResolved);
    CHECK(!secondResolved.Value().IsNull() && secondResolved.Value() != firstResolved.Value());

    // 수동 설정이 해석기 소스를 덮으면 먼저 Release한다. 수동 소스는 Destruct가 Release하지 않는다.
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle manual = ViewModelMakeBox(bench, keep, false);
    REQUIRE(screen.SetViewModel(bench.objects, "Resolved", manual));
    CHECK(ViewModelResolverCalls().releases == 2);
    CHECK(ViewModelResolverCalls().lastReleased == secondResolved.Value());
    screen.ReleaseElements();
    CHECK(ViewModelResolverCalls().releases == 2);

    // 다른 클래스를 돌려주면 버린다(수동을 풀어 다시 해석기로).
    REQUIRE(screen.SetViewModel(bench.objects, "Resolved", {}));
    ViewModelResolverCalls().wrongClass = true;
    auto third = screen.TakeElement(bench.objects);
    REQUIRE(third);
    auto rejected = screen.ViewModel(bench.objects, "Resolved");
    REQUIRE(rejected);
    CHECK(rejected.Value().IsNull());
    CHECK(ViewModelResolverCalls().resolves == 3);
    // 경로 Warning 셋(Construct 세 번) + 다른 클래스 하나 + 결합 null 하나.
    CHECK(warnings.UiWarnings() == 5);
    screen.ReleaseElements();
    CHECK(ViewModelResolverCalls().releases == 2);
    ViewModelResolverCalls() = {};
}

// 문맥(53.5.1절 10항 — UE GetParentSupplyingSourceClass): 자손은 가장 가까운 조상 UserWidget의
// 같은 이름 소스를 쓰고, 조상이 소스를 바꾸면 따라간다. 자손이 먼저 Construct돼도 조상 설정 때
// 따라온다. 자손 Destruct는 조상 등록을 푼다. 제공하는 조상이 없으면 Warning이다.
TEST(UiWidget_ViewModelContextFollowsAncestor) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ViewModelOneDisplay parentParts = ViewModelMakeOneDisplay(bench);
    const ViewModelOneDisplay childParts = ViewModelMakeOneDisplay(bench);
    REQUIRE(!parentParts.data.IsNull() && !childParts.data.IsNull());
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, parentParts.data, ViewModelTestId(81), "Party",
                                            ViewModelCreation::Manual));
    REQUIRE(ViewModelDefine<CheckBoxWidget>(bench, childParts.data, ViewModelTestId(82), "Party",
                                            ViewModelCreation::Context));
    REQUIRE(ViewModelBind(bench, childParts.data,
                          {.id = ViewModelTestId(83),
                           .source = ViewModelTestId(82),
                           .sourceField = childParts.checked,
                           .widget = ViewModelStableId(bench, childParts.display),
                           .targetField = childParts.checked}));
    auto parentTemplate = ViewModelCompile(bench, parentParts.asset, allocator);
    auto childTemplate = ViewModelCompile(bench, childParts.asset, allocator);
    REQUIRE(parentTemplate && childTemplate);
    auto parentInstance = parentTemplate.Value().Instantiate(bench.objects, {}, "PartyParent");
    REQUIRE(parentInstance);
    const ObjectHandle parentHandle = parentInstance.Value().Handle();
    // 자손의 outer 사슬이 조상 UserWidget에 닿게 조상 아래에 만든다.
    auto childInstance =
        childTemplate.Value().Instantiate(bench.objects, parentHandle, "PartyChild");
    REQUIRE(childInstance);
    const ObjectHandle childHandle = childInstance.Value().Handle();
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle first = ViewModelMakeBox(bench, keep, true);
    const ObjectHandle second = ViewModelMakeBox(bench, keep, false);
    REQUIRE(!first.IsNull() && !second.IsNull());

    const auto withParent = [&](auto action) noexcept {
        auto parent = bench.objects.ResolveForWrite<UserWidget>(bench.access, parentHandle);
        return parent ? action(*parent.Value().Get().Value())
                      : Result<void>::Failure(parent.Error());
    };
    const auto withChild = [&](auto action) noexcept {
        auto child = bench.objects.ResolveForWrite<UserWidget>(bench.access, childHandle);
        return child ? action(*child.Value().Get().Value()) : Result<void>::Failure(child.Error());
    };
    const auto childSource = [&]() noexcept {
        auto child = bench.objects.Resolve<UserWidget>(bench.access, childHandle);
        if (!child) {
            return ObjectHandle{};
        }

        auto source = child.Value().Get().Value()->ViewModel(bench.objects, "Party");
        return source ? source.Value() : ObjectHandle{};
    };

    // 자손이 먼저 Construct된다: 조상 소스가 비어 있어 null(문맥은 선택이라 Warning 없음).
    ObjectHandle childShown;
    // Element는 ReleaseElements까지 쥔다(그냥 버리면 수명 Warning과 미룬 해체가 생긴다).
    SharedPtr<Element> childElement;
    REQUIRE(withChild([&](UserWidget& child) noexcept {
        auto element = child.TakeElement(bench.objects);
        childShown = ViewModelFind(bench, child, "display");
        if (element) {
            childElement = Move(element.Value());
        }

        return element ? Result<void>::Success() : Result<void>::Failure(element.Error());
    }));
    CHECK(childSource().IsNull());
    CHECK(warnings.UiWarnings() == 0);
    REQUIRE(withParent([&](UserWidget& parent) noexcept {
        return ViewModelContextChildren(bench, parent) == 1
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::NotFound);
    }));

    // 조상이 소스를 정하면·바꾸면 자손이 따라간다.
    REQUIRE(withParent([&](UserWidget& parent) noexcept {
        return parent.SetViewModel(bench.objects, "Party", first);
    }));
    CHECK(childSource() == first);
    CHECK(ViewModelIsChecked(bench, childShown));
    REQUIRE(withParent([&](UserWidget& parent) noexcept {
        return parent.SetViewModel(bench.objects, "Party", second);
    }));
    CHECK(childSource() == second);
    CHECK(!ViewModelIsChecked(bench, childShown));
    // 자손은 문맥 소스를 직접 바꿀 수 없다.
    CHECK(withChild([&](UserWidget& child) noexcept {
              return child.SetViewModel(bench.objects, "Party", first);
          }).Error() == ErrorCode::InvalidArgument);

    // 자손 Destruct는 등록을 풀고, 그 뒤 조상 변화는 오지 않는다.
    REQUIRE(withChild([&](UserWidget& child) noexcept {
        child.ReleaseElements();
        return Result<void>::Success();
    }));
    REQUIRE(withParent([&](UserWidget& parent) noexcept {
        return ViewModelContextChildren(bench, parent) == 0
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::AlreadyExists);
    }));
    REQUIRE(withParent([&](UserWidget& parent) noexcept {
        return parent.SetViewModel(bench.objects, "Party", first);
    }));
    CHECK(childSource().IsNull());

    // 다시 Construct하면 지금 조상 소스를 바로 받는다.
    REQUIRE(withChild([&](UserWidget& child) noexcept {
        auto element = child.TakeElement(bench.objects);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        childElement = Move(element.Value());
        return Result<void>::Success();
    }));
    CHECK(childSource() == first);
    CHECK(ViewModelIsChecked(bench, childShown));
    REQUIRE(withChild([&](UserWidget& child) noexcept {
        child.ReleaseElements();
        return Result<void>::Success();
    }));
    CHECK(warnings.UiWarnings() == 0);

    // 제공하는 조상이 없으면 Warning 하나다.
    auto orphan = childTemplate.Value().Instantiate(bench.objects, {}, "Orphan");
    REQUIRE(orphan);
    auto lone = bench.objects.ResolveForWrite<UserWidget>(bench.access, orphan.Value().Handle());
    REQUIRE(lone);
    auto loneElement = lone.Value().Get().Value()->TakeElement(bench.objects);
    REQUIRE(loneElement);
    CHECK(warnings.UiWarnings() == 1);
    lone.Value().Get().Value()->ReleaseElements();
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

// 53.5.4절 리뷰 반영: Destruct 없이 다시 Construct되면 앞 상태를 먼저 정리한다(해석기 Release 짝),
// 같은 값 SetViewModel은 아무것도 하지 않는다(수동 표시 그대로 — 다음 Construct가 새로 만든다),
// CreateInstance에 optional을 주면 Compile이 거절한다.
TEST(UiWidget_ViewModelReconstructAndSameValueAndOptionalCreate) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    auto resolverType = RegisterNativeClass<ViewModelTestResolver>(bench.types);
    REQUIRE(resolverType);
    ViewModelResolverCalls() = {};
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ViewModelOneDisplay parts = ViewModelMakeOneDisplay(bench);
    REQUIRE(!parts.display.IsNull() && !parts.data.IsNull());
    ViewModelDefinition resolved(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(resolved, ViewModelTestId(901), "Resolved",
                                          ViewModelCreation::Resolver));
    resolved.resolver = ClassRef<ViewModelResolver>(ObjectTypeIdOf<ViewModelTestResolver>());
    REQUIRE(ViewModelAddDefinition(bench, parts.data, resolved));
    ViewModelDefinition created(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(created, ViewModelTestId(902), "Created",
                                          ViewModelCreation::CreateInstance, true));
    REQUIRE(ViewModelAddDefinition(bench, parts.data, created));
    REQUIRE(ViewModelBind(bench, parts.data,
                          {.id = ViewModelTestId(904),
                           .source = ViewModelTestId(902),
                           .sourceField = parts.checked,
                           .widget = ViewModelStableId(bench, parts.display),
                           .targetField = parts.checked}));
    auto compiled = ViewModelCompile(bench, parts.asset, allocator);
    REQUIRE(compiled);
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "ReconstructScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    CHECK(ViewModelResolverCalls().resolves == 1);
    auto firstCreated = screen.ViewModel(bench.objects, "Created");
    REQUIRE(firstCreated);
    REQUIRE(!firstCreated.Value().IsNull());

    // 앱에 붙은 적 없는 Element를 버리면 OnDestruct가 돌지 못한다(UiWidget Warning 하나). 다시
    // TakeElement하면 Construct가 앞 해석기 소스를 먼저 Release한다.
    element.Value().Reset();
    CHECK(warnings.UiWarnings() == 1);
    auto again = screen.TakeElement(bench.objects);
    REQUIRE(again);
    CHECK(ViewModelResolverCalls().resolves == 2);
    CHECK(ViewModelResolverCalls().releases == 1);

    // 같은 값으로 다시 설정해도 수동이 되지 않는다 — Destruct 뒤 다음 Construct가 새로 만든다.
    auto current = screen.ViewModel(bench.objects, "Created");
    REQUIRE(current);
    REQUIRE(screen.SetViewModel(bench.objects, "Created", current.Value()));
    screen.ReleaseElements();
    auto third = screen.TakeElement(bench.objects);
    REQUIRE(third);
    auto fresh = screen.ViewModel(bench.objects, "Created");
    REQUIRE(fresh);
    CHECK(!fresh.Value().IsNull() && fresh.Value() != current.Value());
    const ObjectHandle shown = ViewModelFind(bench, screen, "display");
    screen.ReleaseElements();
    CHECK(ViewModelResolverCalls().releases == ViewModelResolverCalls().resolves);
    // Destruct 뒤 구독이 실제로 풀렸다 — 만든 모델을 바꿔도 대상 값은 그대로다(동어반복인
    // ActiveBindingCount 대신 값으로 본다 — 53.5.4절 14항).
    {
        auto model = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, fresh.Value());
        REQUIRE(model);
        model.Value().Get().Value()->SetChecked(true);
    }

    CHECK(!ViewModelIsChecked(bench, shown));
    CHECK(warnings.UiWarnings() == 1);
    ViewModelResolverCalls() = {};

    // CreateInstance는 선택일 수 없다(UE 컴파일러 ensure(bIsOptional == false)).
    const ViewModelOneDisplay optionalParts = ViewModelMakeOneDisplay(bench);
    REQUIRE(!optionalParts.data.IsNull());
    ViewModelDefinition optional(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(optional, ViewModelTestId(903), "Optional",
                                          ViewModelCreation::CreateInstance));
    optional.optional = true;
    REQUIRE(ViewModelAddDefinition(bench, optionalParts.data, optional));
    WidgetCompileDiagnostic diagnostic(allocator);
    auto rejected = ViewModelCompile(bench, optionalParts.asset, allocator, &diagnostic);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(diagnostic.code == WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid);
}

// 모음 바뀜 따르기는 정의마다 고른다(UE bGlobalViewModelCollectionUpdate 기본 거짓 — 53.5.4절
// 2항): followCollection이 거짓이면 Construct 때 한 번 찾고, 그 뒤 더하기는 따라가지 않으며 모음을
// 구독하지 않는다.
TEST(UiWidget_ViewModelGlobalCollectionFollowIsOptIn) {
    SystemAllocator allocator;
    ViewModelBench bench(allocator);
    REQUIRE(RegisterWidgetTypes(bench.modules));
    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    const ViewModelOneDisplay parts = ViewModelMakeOneDisplay(bench);
    REQUIRE(!parts.display.IsNull() && !parts.data.IsNull());
    ViewModelDefinition definition(bench.objects.ObjectAllocator());
    REQUIRE(ViewModelFill<CheckBoxWidget>(definition, ViewModelTestId(911), "Party",
                                          ViewModelCreation::GlobalCollection));
    REQUIRE(definition.collectionName.TryAssign("PartyEntry"));
    definition.optional = true;
    REQUIRE(ViewModelAddDefinition(bench, parts.data, definition));
    auto compiled = ViewModelCompile(bench, parts.asset, allocator);
    REQUIRE(compiled);
    auto collectionRef = bench.objects.NewObject<ViewModelCollection>(
        bench.access, GeneratedType<ViewModelCollection>::Id());
    REQUIRE(collectionRef);
    const ObjectHandle collectionHandle = collectionRef.Value().Handle();
    Array<RootRef<Object>> keep(allocator);
    const ObjectHandle first = ViewModelMakeBox(bench, keep, true);
    REQUIRE(!first.IsNull());
    auto instance = compiled.Value().Instantiate(bench.objects, {}, "OptInScreen");
    REQUIRE(instance);
    auto owner = bench.objects.ResolveForWrite<UserWidget>(bench.access, instance.Value().Handle());
    REQUIRE(owner);
    UserWidget& screen = *owner.Value().Get().Value();
    screen.SetViewModelCollection(collectionHandle);
    auto element = screen.TakeElement(bench.objects);
    REQUIRE(element);
    {
        auto collection =
            bench.objects.ResolveForWrite<ViewModelCollection>(bench.access, collectionHandle);
        REQUIRE(collection);
        CHECK(!collection.Value().Get().Value()->OnChanged().IsBound());
        REQUIRE(collection.Value().Get().Value()->Add(
            bench.objects, GeneratedType<CheckBoxWidget>::Id(), "PartyEntry", first));
    }

    auto source = screen.ViewModel(bench.objects, "Party");
    REQUIRE(source);
    CHECK(source.Value().IsNull());
    // 다음 Construct는 다시 찾는다.
    screen.ReleaseElements();
    auto again = screen.TakeElement(bench.objects);
    REQUIRE(again);
    auto found = screen.ViewModel(bench.objects, "Party");
    REQUIRE(found);
    CHECK(found.Value() == first);
    screen.ReleaseElements();
}

} // namespace rocks::ui
