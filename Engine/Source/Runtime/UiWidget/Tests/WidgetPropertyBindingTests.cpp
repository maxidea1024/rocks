#include <Core/Memory/SystemAllocator.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/ViewModel/ViewModelResolver.generated.h>

namespace rocks::ui {

namespace {

constexpr Guid PropertyBindingModelId{0x50424D, 1};
constexpr Guid PropertyBindingEnabledId{0x50424D, 2};
constexpr Guid PropertyBindingCheckedId{0x50424D, 3};
constexpr Guid PropertyBindingStoredId{0x50424D, 4};

} // namespace

// 수동 소스(Manual) 정의의 결합은 저장·복원·Compile 뒤 Construct 때 한 번 실행하고, 양방향 결합은
// native setter 변경을 양쪽으로 따른다(53.5.1절 3항 — UE UMVVMView::Construct).
TEST(UiWidget_ManualViewModelBindsOnConstructAndTracksNativeSetters) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterWidgetTypes(registration));
    ObjectRegistry objects(allocator, types, {0x554957, 46});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);

    auto modelRef = objects.NewObject<CheckBoxWidget>(access, GeneratedType<CheckBoxWidget>::Id());
    auto assetRef = objects.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    REQUIRE(modelRef && assetRef);
    const auto modelHandle = modelRef.Value().Handle();
    auto asset = objects.ResolveForWrite<WidgetAsset>(access, assetRef.Value().Handle());
    REQUIRE(asset);
    auto* blueprint = asset.Value().Get().Value();
    REQUIRE(blueprint->Initialize(objects));
    auto tree = objects.ResolveForWrite<WidgetTree>(access, blueprint->Tree());
    REQUIRE(tree);
    auto* design = tree.Value().Get().Value();
    auto child = design->ConstructWidget(objects, GeneratedType<CheckBoxWidget>::Id(), "display");
    REQUIRE(child);
    REQUIRE(design->SetRoot(objects, child.Value().Handle()));
    auto widget = objects.Resolve<Widget>(access, child.Value().Handle());
    REQUIRE(widget);
    const auto id = widget.Value().Get().Value()->StableId();
    PropertyPathBuffer checked, enabled;
    REQUIRE(ParsePropertyPath(objects, access, modelHandle, "checked", checked));
    REQUIRE(ParsePropertyPath(objects, access, child.Value().Handle(), "enabled", enabled));
    {
        auto data = blueprint->CreateExtension(objects, GeneratedType<ViewModelAssetData>::Id());
        REQUIRE(data);
        CHECK(
            blueprint->CreateExtension(objects, GeneratedType<ViewModelAssetData>::Id()).Error() ==
            ErrorCode::AlreadyExists);
        auto models = objects.ResolveForWrite<ViewModelAssetData>(access, data.Value().Handle());
        REQUIRE(models);
        ViewModelDefinition definition(allocator);
        definition.id = PropertyBindingModelId;
        REQUIRE(definition.name.TryAssign("Model"));
        definition.type = GeneratedType<CheckBoxWidget>::Id();
        REQUIRE(models.Value().Get().Value()->AddDefinition(definition));
        // 생성 방식 자료 필드도 저장·복원된다(53.5.4절 14항 — UH1a2에서 더한 필드).
        ViewModelDefinition stored(allocator);
        stored.id = PropertyBindingStoredId;
        REQUIRE(stored.name.TryAssign("Stored"));
        stored.type = GeneratedType<CheckBoxWidget>::Id();
        stored.creation = ViewModelCreation::GlobalCollection;
        stored.optional = true;
        stored.settable = true;
        stored.followCollection = true;
        REQUIRE(stored.collectionName.TryAssign("Party"));
        REQUIRE(stored.path.TryPushBack(checked.steps[0].fieldId));
        stored.resolver = ClassRef<ViewModelResolver>::Of<ViewModelResolver>();
        REQUIRE(models.Value().Get().Value()->AddDefinition(stored));
        REQUIRE(models.Value().Get().Value()->AddBinding({.id = PropertyBindingEnabledId,
                                                          .source = PropertyBindingModelId,
                                                          .sourceField = checked.steps[0].fieldId,
                                                          .widget = id,
                                                          .targetField = enabled.steps[0].fieldId,
                                                          .mode = ViewModelBindingMode::TwoWay}));
        REQUIRE(models.Value().Get().Value()->AddBinding({.id = PropertyBindingCheckedId,
                                                          .source = PropertyBindingModelId,
                                                          .sourceField = checked.steps[0].fieldId,
                                                          .widget = id,
                                                          .targetField = checked.steps[0].fieldId,
                                                          .mode = ViewModelBindingMode::OneTime}));
        CHECK(models.Value().Get().Value()->AddBinding({.id = PropertyBindingCheckedId}).Error() ==
              ErrorCode::AlreadyExists);
    }

    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Include;
    auto archive = SaveObjectGraph(allocator, objects, access, assetRef.Value().Handle(), options);
    REQUIRE(archive);
    ObjectRegistry game(allocator, types, {0x554957, 48});
    const auto runtimeAccess = game.OwnerAccess();
    ObjectAccessScope runtimeScope(runtimeAccess);
    auto restored = LoadObjectGraph(allocator, game, types, runtimeAccess, archive.Value().View());
    REQUIRE(restored);
    auto runtimeAsset = game.ResolveForWrite<WidgetAsset>(runtimeAccess, restored.Value().Handle());
    REQUIRE(runtimeAsset);
    CHECK(runtimeAsset.Value().Get().Value()->Extensions().Size() == 1);
    {
        auto data = game.Resolve<ViewModelAssetData>(
            runtimeAccess, runtimeAsset.Value().Get().Value()->Extensions()[0]);
        REQUIRE(data);
        const Span<const ViewModelDefinition> definitions =
            data.Value().Get().Value()->Definitions();
        REQUIRE(definitions.Size() == 2);
        const ViewModelDefinition& back = definitions[1];
        CHECK(back.id == PropertyBindingStoredId && back.name.View() == "Stored");
        CHECK(back.creation == ViewModelCreation::GlobalCollection);
        CHECK(back.optional && back.settable && back.followCollection);
        CHECK(back.collectionName.View() == "Party");
        CHECK(back.path.Size() == 1 && back.path[0] == checked.steps[0].fieldId);
        CHECK(back.resolver.Id() == GeneratedType<ViewModelResolver>::Id());
    }
    auto compiled = runtimeAsset.Value().Get().Value()->Compile(game, allocator);
    REQUIRE(compiled);
    auto runtimeModel =
        game.NewObject<CheckBoxWidget>(runtimeAccess, GeneratedType<CheckBoxWidget>::Id());
    REQUIRE(runtimeModel);
    auto modelObject =
        game.ResolveForWrite<CheckBoxWidget>(runtimeAccess, runtimeModel.Value().Handle());
    REQUIRE(modelObject);
    auto* actualModel = modelObject.Value().Get().Value();
    auto instance = compiled.Value().Instantiate(game, {}, "Screen");
    REQUIRE(instance);
    auto second = compiled.Value().Instantiate(game, {}, "SecondScreen");
    REQUIRE(second);
    auto other = game.ResolveForWrite<UserWidget>(runtimeAccess, second.Value().Handle());
    REQUIRE(other);
    REQUIRE(other.Value().Get().Value()->SetViewModel(game, "Model", actualModel->Handle()));
    CHECK(
        other.Value().Get().Value()->SetViewModel(game, "Missing", actualModel->Handle()).Error() ==
        ErrorCode::NotFound);
    auto otherRoot = other.Value().Get().Value()->TakeElement(game);
    REQUIRE(otherRoot);
    auto* otherTarget = otherRoot.Value()->ChildAt(0);
    REQUIRE(otherTarget);
    auto owner = game.ResolveForWrite<UserWidget>(runtimeAccess, instance.Value().Handle());
    REQUIRE(owner);
    auto* screen = owner.Value().Get().Value();
    REQUIRE(screen->SetViewModel(game, "Model", actualModel->Handle()));
    auto current = screen->ViewModel(game, "Model");
    REQUIRE(current);
    CHECK(current.Value() == actualModel->Handle());
    auto live = screen->TakeElement(game);
    REQUIRE(live);
    Element* target = live.Value()->ChildAt(0);
    REQUIRE(target);
    CHECK(!target->IsEnabled());
    CHECK(!otherTarget->IsEnabled());
    actualModel->SetChecked(true);
    CHECK(target->IsEnabled());
    CHECK(otherTarget->IsEnabled());
    auto childTree = game.Resolve<WidgetTree>(runtimeAccess, screen->Tree());
    REQUIRE(childTree);
    auto targetWidget = game.ResolveForWrite<CheckBoxWidget>(
        runtimeAccess, childTree.Value().Get().Value()->RootWidget());
    REQUIRE(targetWidget);
    CHECK(!targetWidget.Value().Get().Value()->IsChecked());
    targetWidget.Value().Get().Value()->SetEnabled(false);
    CHECK(!actualModel->IsChecked());
    CHECK(!otherTarget->IsEnabled());
    actualModel->SetChecked(true);
    CHECK(target->IsEnabled());
    // TakeElement를 부른 쪽이 명시 ReleaseElements로 OnDestruct 짝을 맞춘다(앱에 붙지 않은
    // Element는 미룬 통지를 전할 곳이 없다 — Docs/Design/UiToolkit 21.4절).
    screen->ReleaseElements();
    other.Value().Get().Value()->ReleaseElements();
    // Destruct 뒤에는 구독이 없다 — 모델이 바뀌어도 떨어진 Element는 따라오지 않는다.
    actualModel->SetChecked(false);
    CHECK(target->IsEnabled());
}

} // namespace rocks::ui
