#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "MaterialInstanceAssetBench.h"
#include "MaterialLayerNodeFixture.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Apply/MaterialApplyFlow.h"
#include "../Private/Functions/MaterialFunctionCreate.h"
#include "../Private/Functions/MaterialFunctionInstanceStandIn.h"
#include "../Private/Instances/MaterialInstanceEditing.h"
#include "../Private/Instances/MaterialInstanceErrors.h"
#include "../Private/Instances/MaterialInstanceWindow.h"
#include "../Private/Layers/MaterialLayerEdits.h"
#include "../Private/MaterialEditorCreate.h"
#include "../Private/Preview/MaterialEditorPreferences.h"
#include "../Private/Preview/MaterialPreview.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialInstanceObject.generated.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <Object/NativeClass.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Overlay.h>

// 머티리얼 인스턴스 창의 시험이다(Docs/Design/MaterialEditor 15.5절): 짓기와 놓기, Show Inactive,
// 부모가 없는 인스턴스, Save Sibling과 Save Child. 셸 렌더와 Inspector는 없다.
namespace material_instance_window_tests_file {

using namespace rocks;
using namespace material_instance_asset_test;
using editor::AssetDetailsArgs;
using editor::AssetDetailsContent;
using editor::AssetDetailsTargets;
using editor::AssetEditing;
using editor::AssetEditorArgs;
using editor::EditCommands;
using editor::EditDocuments;
using editor::MaterialInstanceWindow;
using editor::MaterialInstanceWindowArgs;
using editor::MaterialLayerSlot;

namespace {

struct WindowBench {
    WindowBench() noexcept
        : catalog(assets.env.allocator, assets.env.names), documents(assets.env.allocator),
          commands(assets.env.allocator, documents), extensions(assets.env.allocator),
          bindings(assets.env.allocator) {
        ok = assets.ok && Make();
    }

    ~WindowBench() {
        if (window) {
            window->Release();
        }

        window.Reset();
        details = {};
        editing.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = assets.env.allocator;
        auto edits =
            UniquePtr<AssetEditing>::TryMake(allocator, allocator, assets.Packages(), documents);
        auto text = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto set = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
        auto token = extensions.RegisterAssetDetails(
            {.make = editor::AssetDetailsFactory::CreateRaw(this, &WindowBench::MakeDetails)});
        if (!catalog.Initialize() || !edits || !edits.Value()->Start() || !text || !set || !token ||
            !set.Value()->Add(editor::MaterialInstanceEditorShowInactiveCommand,
                              Text::FromValue("Show Inactive"), Text::FromValue("Show Inactive")) ||
            !set.Value()->Add(editor::MaterialInstanceEditorPlatformStatsCommand,
                              Text::FromValue("Platform Stats"),
                              Text::FromValue("Platform Stats")) ||
            !set.Value()->Add(editor::MaterialInstanceEditorApplyCommand, Text::FromValue("Apply"),
                              Text::FromValue("Apply"))) {
            return false;
        }

        editing = Move(edits.Value());
        shaper = SharedPtr<ui::TextShaper>(text.Value());
        commandSet = Move(set.Value());
        details = Move(token.Value());
        instance = assets.MakeInstance(RockInstancePath, assets.rock);
        return !instance.IsNull();
    }

    Result<AssetDetailsContent> MakeDetails(const AssetDetailsArgs&) noexcept {
        Allocator& allocator = assets.env.allocator;
        auto element = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!element) {
            return Result<AssetDetailsContent>::Failure(element.Error());
        }

        AssetDetailsContent content;
        content.element = SharedPtr<ui::Element>(element.Value());
        content.release = Delegate<void()>::CreateLambda([this]() noexcept { ++releases; });
        content.retarget = Delegate<Result<void>(const AssetDetailsTargets&)>::CreateLambda(
            [](const AssetDetailsTargets&) noexcept { return Result<void>::Success(); });
        return Result<AssetDetailsContent>::Success(Move(content));
    }

    // asset의 창을 짓는다.
    Result<void> Open(AssetId asset) noexcept {
        // 패키지를 먼저 연다.
        const ObjectHandle object = assets.Open(asset);
        auto document = editing->OpenDocument(asset);
        if (!document) {
            return Result<void>::Failure(document.Error());
        }

        editor = {};
        editor.details.allocator = &assets.env.allocator;
        editor.details.document = document.Value();
        editor.details.commands = &commands;
        editor.details.object = object;
        editor.details.assets = &assets.Session();
        editor.details.shaper = shaper;
        editor.bindings = &bindings;
        auto made =
            SharedPtr<MaterialInstanceWindow>::TryMake(assets.env.allocator, assets.env.allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        window = Move(made.Value());
        return window->Build(Args());
    }

    MaterialInstanceWindowArgs Args() noexcept {
        return {.editor = &editor,
                .extensions = &extensions,
                .commandSet = commandSet,
                .catalog = &catalog,
                .preferences = &preferences,
                .target = material::MaterialTranslationTarget{},
                .openAsset = Delegate<void(TypeId, AssetId)>::CreateLambda(
                    [this](TypeId type, AssetId asset) noexcept {
                        openedType = type;
                        opened = asset;
                    })};
    }

    // 부모의 그래프를 새로 채운다. isBroken이면 결과 노드가 없다.
    bool FillRock(bool isBroken) noexcept {
        return assets.With<Material>(assets.rock, [&](Material& material) noexcept {
            material.graph.graphs.Clear();
            material.graph.mainGraph = Guid{};
            material.layout.graphs.Clear();
            if (!editor::FillNewMaterialGraph(catalog.Registry(), material.graph,
                                              material.layout)) {
                return false;
            }

            if (isBroken) {
                material.graph.graphs[0].nodes.Clear();
            }

            return true;
        }) && assets.Packages().MarkDirty(assets.rock);
    }

    InstanceAssetBench assets;
    MaterialCookCatalog catalog;
    EditDocuments documents;
    EditCommands commands;
    editor::ShellExtensions extensions;
    editor::MaterialEditorPreferences preferences;
    ui::BindingManager bindings;
    UniquePtr<AssetEditing> editing;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::CommandSet> commandSet;
    editor::ShellExtensionToken details;
    AssetEditorArgs editor;
    SharedPtr<MaterialInstanceWindow> window;
    AssetId instance{};
    TypeId openedType{};
    AssetId opened{};
    usize releases = 0;
    bool ok = false;
};

ui::Hyperlink* FindLink(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* link = ui::ElementCast<ui::Hyperlink>(root)) {
        return link;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ui::Hyperlink* found = FindLink(root->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

// 재료가 모자라면 짓지 않는다.
TEST(MaterialInstanceWindow_BuildNeedsItsParts) {
    WindowBench bench;
    REQUIRE(bench.ok);
    MaterialInstanceWindow window(bench.assets.env.allocator);
    CHECK(window.Build({}).Error() == ErrorCode::InvalidArgument);
    // 문서가 없는 편집기 인자다.
    CHECK(window.Build(bench.Args()).Error() == ErrorCode::InvalidArgument);
    CHECK(window.IsReleased() && !window.Docks() && !window.Commands());
}

// 미리보기와 세부 탭이 열린다. 놓으면 세부의 내용을 한 번만 놓고, 다시 놓아도 된다.
TEST(MaterialInstanceWindow_BuildsAndReleases) {
    WindowBench bench;
    REQUIRE(bench.ok && bench.FillRock(false) && bench.Open(bench.instance));
    REQUIRE(bench.window->Docks() && bench.window->Preview() && bench.window->Editing() != nullptr);
    const ui::DockManager& docks = *bench.window->Docks();
    CHECK(docks.IsOpen(editor::MaterialInstanceEditorViewportTab));
    CHECK(docks.IsOpen(editor::MaterialInstanceEditorDetailsTab));
    CHECK(docks.IsOpen(editor::MaterialInstanceEditorLayersTab));
    // 조명을 저장할 모듈이 없으면 그 탭도 없다.
    CHECK(!docks.IsOpen(editor::MaterialInstanceEditorPreviewSceneTab));
    CHECK(bench.window->Editing()->ListError() == ErrorCode::None);
    bench.window->Update();
    CHECK(bench.releases == 0);

    bench.window->Release();
    CHECK(bench.window->IsReleased() && bench.window->Editing() == nullptr &&
          bench.window->Details() == nullptr && bench.window->LayerDetails() == nullptr);
    // 세부와 레이어 탭이 하나씩이다.
    CHECK(bench.releases == 2 && !bench.window->NeedsFrames());
    bench.window->Release();
    bench.window->Update();
    CHECK(bench.releases == 2);
}

// 부모가 없어도 창은 열린다. 부모는 창에서 고친다.
TEST(MaterialInstanceWindow_OpensWithoutAParent) {
    WindowBench bench;
    REQUIRE(bench.ok);
    const AssetId orphan = bench.assets.MakeInstance("/Game/Rocks/MI_Orphan", {});
    REQUIRE(!orphan.IsNull() && bench.Open(orphan));
    bench.window->Update();
    CHECK(bench.window->Editing()->ListError() == ErrorCode::None);
    CHECK(bench.window->Editing()->Rows().IsEmpty());
}

// 함수 인스턴스의 창에는 적용이 있고 Platform Stats가 없다. Save Child는 이 인스턴스가 부모인 함수
// 인스턴스를 만든다.
TEST(MaterialInstanceWindow_OpensFunctionInstances) {
    WindowBench bench;
    REQUIRE(bench.ok);
    InstanceAssetBench& assets = bench.assets;
    const AssetId function = assets.MakeAsset<MaterialFunction>("/Game/Rocks/MF_Rock");
    REQUIRE(assets.With<MaterialFunction>(function, [&](MaterialFunction& value) noexcept {
        return editor::FillNewMaterialFunctionGraph(bench.catalog,
                                                    material::MaterialFunctionUsage::General,
                                                    value.graph, value.layout)
            .IsOk();
    }));
    const AssetId instance = assets.MakeInstance("/Game/Rocks/MFI_Rock", function);
    REQUIRE(!instance.IsNull() && bench.Open(instance));
    CHECK(bench.window->IsFunctionInstance() && bench.window->Applying());
    CHECK(bench.window->PlatformStats() == nullptr);
    CHECK(!bench.window->Docks()->IsOpen(editor::MaterialInstanceEditorPlatformStatsTab));
    CHECK(bench.window->Editing()->ListError() == ErrorCode::None);
    CHECK(bench.window->Editing()->StandIn()->FunctionAsset() == function);
    // 고친 것이 없어 적용할 것도 없다.
    CHECK(!bench.window->Commands()->IsEnabled(editor::MaterialInstanceEditorApplyCommand));
    bench.window->Update();

    const Result<AssetId> child = bench.window->SaveChildTo("/Game/Rocks/MFI_Child");
    REQUIRE(child);
    CHECK(assets.HasType("/Game/Rocks/MFI_Child", ObjectTypeIdOf<MaterialFunctionInstance>()));
    CHECK(assets.FunctionParentOf(child.Value()) == instance);
    const Result<AssetId> sibling = bench.window->SaveSiblingTo("/Game/Rocks/MFI_Sibling");
    REQUIRE(sibling);
    CHECK(assets.FunctionParentOf(sibling.Value()) == function);
    bench.window->Release();
    CHECK(!bench.window->Applying());

    // 머티리얼 인스턴스의 창에는 적용이 없다.
    REQUIRE(bench.Open(bench.instance));
    CHECK(!bench.window->IsFunctionInstance() && !bench.window->Applying());
    CHECK(!bench.window->Commands()->IsEnabled(editor::MaterialInstanceEditorApplyCommand));
}

// Show Inactive는 명령으로 켜고 끄며, 다음에 여는 창의 처음 값이 된다.
TEST(MaterialInstanceWindow_ShowInactiveIsKept) {
    WindowBench bench;
    REQUIRE(bench.ok && bench.Open(bench.instance));
    const Guid command = editor::MaterialInstanceEditorShowInactiveCommand;
    const ui::CommandList& commands = *bench.window->Commands();
    REQUIRE(!bench.window->ShowsInactive());
    CHECK(commands.IsEnabled(command) && !commands.IsChecked(command));
    REQUIRE(commands.Execute(command));
    CHECK(bench.window->ShowsInactive() && commands.IsChecked(command));

    const SharedPtr<ui::CommandList> kept = bench.window->Commands();
    bench.window->Release();
    CHECK(!kept->IsEnabled(command) && !kept->IsChecked(command));
    REQUIRE(bench.Open(bench.instance));
    CHECK(bench.window->ShowsInactive());
}

// Platform Stats는 닫혀 있고 명령으로 열고 닫는다. 형식을 읽지 못한 창에는 안내만 있다. 바뀐
// 것이 없으면 표를 다시 하지 않는다.
TEST(MaterialInstanceWindow_TogglesPlatformStats) {
    WindowBench bench;
    REQUIRE(bench.ok && bench.Open(bench.instance));
    const Guid command = editor::MaterialInstanceEditorPlatformStatsCommand;
    const ui::CommandList& commands = *bench.window->Commands();
    const ui::DockManager& docks = *bench.window->Docks();
    const editor::MaterialPlatformStatsPanel* panel = bench.window->PlatformStats();
    REQUIRE(panel != nullptr && panel->Tab() != nullptr);
    CHECK(panel->Stats() == nullptr && panel->Tab()->NoticeCount() == 1);
    CHECK(!docks.IsOpen(editor::MaterialInstanceEditorPlatformStatsTab));
    CHECK(commands.IsEnabled(command) && !commands.IsChecked(command));
    REQUIRE(commands.Execute(command));
    CHECK(docks.IsOpen(editor::MaterialInstanceEditorPlatformStatsTab));
    CHECK(commands.IsChecked(command) && panel->IsShown());
    REQUIRE(commands.Execute(command));
    CHECK(!docks.IsOpen(editor::MaterialInstanceEditorPlatformStatsTab) && !panel->IsShown());

    bench.window->Update();
    const uint64 revision = bench.window->Editing()->Revision();
    bench.window->Update();
    CHECK(bench.window->Editing()->Revision() == revision);
    bench.window->Release();
    CHECK(!panel->IsShown() && panel->Stats() == nullptr);
}

// 부모의 오류는 미리보기의 띠에 보이고 링크가 부모를 연다. 부모를 고치면 사라진다.
TEST(MaterialInstanceWindow_ShowsParentErrors) {
    WindowBench bench;
    REQUIRE(bench.ok && bench.FillRock(true) && bench.Open(bench.instance));
    editor::EditorPreviewViewport& viewport = *bench.window->Preview()->Viewport();
    CHECK(bench.window->NeedsFrames() && !viewport.IsAlertShown());
    bench.window->Update();
    REQUIRE(viewport.IsAlertShown());
    ui::Hyperlink* link = FindLink(&viewport);
    REQUIRE(link != nullptr);
    CHECK(link->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    CHECK(bench.opened == bench.assets.rock && bench.openedType == ObjectTypeIdOf<Material>());

    REQUIRE(bench.FillRock(false));
    bench.window->Update();
    CHECK(!viewport.IsAlertShown());
}

// 값을 끄는 동안에는 앞의 오류를 그대로 보인다.
TEST(MaterialInstanceWindow_KeepsTheErrorsWhileDragging) {
    WindowBench bench;
    REQUIRE(bench.ok && bench.FillRock(true) && bench.Open(bench.instance));
    editor::EditorPreviewViewport& viewport = *bench.window->Preview()->Viewport();
    editor::MaterialInstanceEditing& editing = *bench.window->Editing();
    bench.window->Update();
    REQUIRE(viewport.IsAlertShown());

    ObjectRegistry& objects = editing.Document().History().Registry();
    const ObjectHandle settings = editing.Settings();
    PropertyPathBuffer toggle;
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(objects, objects.OwnerAccess(), settings,
                              "overrideRefractionDepthBias", toggle));
    REQUIRE(
        ParsePropertyPath(objects, objects.OwnerAccess(), settings, "refractionDepthBias", path));
    // 덮지 않은 값은 끌 수 없다.
    editor::CommandHeader header;
    header.document = editing.Document().Id();
    header.expectedRevision = editor::AnyRevision;
    header.requestId = 4;
    FieldValue isOverridden(bench.assets.env.allocator);
    isOverridden.kind = ValueKind::Bool;
    isOverridden.boolean = true;
    REQUIRE(editing.Commands()
                .SetProperty(header, Span<const ObjectHandle>(&settings, 1), toggle.View(),
                             isOverridden, nullptr, "Override Bias")
                .IsSuccess());
    editing.Flush();
    header.requestId = 1;
    const editor::CommandResult begun = editing.Commands().BeginInteractive(
        header, Span<const ObjectHandle>(&settings, 1), path.View(), "Change Bias");
    REQUIRE(begun.IsSuccess());
    header.transactionId = begun.transactionId;
    header.requestId = 2;
    FieldValue bias(bench.assets.env.allocator);
    bias.kind = ValueKind::Float32;
    bias.float32 = 2.0f;
    REQUIRE(editing.Commands().UpdateInteractive(header, bias).IsSuccess());
    REQUIRE(bench.FillRock(false));
    bench.window->Update();
    CHECK(editing.IsDragging() && viewport.IsAlertShown());
    CHECK(bench.window->Errors()->HasWork(editing.Revision()));
    header.requestId = 3;
    REQUIRE(editing.Commands().CancelInteractive(header).IsSuccess());
    bench.window->Update();
    CHECK(!editing.IsDragging() && !viewport.IsAlertShown());
}

// Save Sibling은 같은 부모의 통째 복사, Save Child는 이 인스턴스가 부모이고 덮은 파라미터만 가진
// 새 인스턴스다. 차 있는 경로에는 만들지 않는다.
TEST(MaterialInstanceWindow_SavesSiblingAndChild) {
    WindowBench bench;
    REQUIRE(bench.ok && bench.assets.Override(bench.instance) && bench.Open(bench.instance));
    const Result<AssetId> sibling = bench.window->SaveSiblingTo("/Game/Rocks/MI_Sibling");
    REQUIRE(sibling);
    CHECK(bench.assets.ParentOf(sibling.Value()) == bench.assets.rock);
    CHECK(bench.assets.HasParameter(sibling.Value()) && bench.assets.HasTrait(sibling.Value()));

    const Result<AssetId> child = bench.window->SaveChildTo("/Game/Rocks/MI_Child");
    REQUIRE(child);
    CHECK(bench.assets.ParentOf(child.Value()) == bench.instance);
    CHECK(bench.assets.HasParameter(child.Value()) && !bench.assets.HasTrait(child.Value()));

    CHECK(bench.window->SaveSiblingTo("/Game/Rocks/MI_Child").Error() == ErrorCode::AlreadyExists);
    CHECK(bench.window->SaveChildTo("/Game/Rocks/MI_Sibling").Error() == ErrorCode::AlreadyExists);
    CHECK(bench.assets.scene.Entry("/Game/Rocks/MI_Child1") == nullptr);
    CHECK(bench.assets.scene.Entry("/Game/Rocks/MI_Sibling1") == nullptr);

    bench.window->Release();
    CHECK(bench.window->SaveSiblingTo("/Game/Rocks/MI_Late").Error() == ErrorCode::NotReady);
    CHECK(bench.window->SaveChildTo("/Game/Rocks/MI_Late").Error() == ErrorCode::NotReady);
}

namespace {

constexpr StringView ChildPath = "/Game/Rocks/ML_Moss_Inst";
constexpr Guid MossLayerId{0x4d4b, 1};

// 바탕 머티리얼에 같은 함수를 쓰는 레이어 둘을 두고 그 함수를 준다(실패하면 null이다). isLimited면
// 그 함수만 쓸 수 있는 Layer Stack이다.
AssetId AddMossLayers(WindowBench& bench, bool isLimited) noexcept {
    InstanceAssetBench& assets = bench.assets;
    if (!bench.ok || !bench.FillRock(false)) {
        return {};
    }

    const AssetId moss = assets.MakeAsset<MaterialFunction>("/Game/Rocks/ML_Moss");
    const bool isFilled =
        assets.With<MaterialFunction>(moss, [&](MaterialFunction& value) noexcept {
            value.usage = material::MaterialFunctionUsage::Layer;
            return editor::FillNewMaterialFunctionGraph(bench.catalog, value.usage, value.graph,
                                                        value.layout)
                .IsOk();
        });
    const material_layer_test::NodeLayer layers[] = {
        {editor::MaterialBackgroundLayerId, "Background", moss, {}},
        {MossLayerId, "Moss", moss, {}}};
    const ObjectHandle rock = assets.Open(assets.rock);
    const bool isAdded =
        isFilled &&
        (isLimited
             ? material_layer_test::AddLayerStackNode(assets.env, assets.Packages(), rock, layers,
                                                      moss)
             : material_layer_test::AddLayerNode(assets.env, assets.Packages(), rock, layers));
    return isAdded && assets.Packages().MarkDirty(assets.rock) ? moss : AssetId{};
}

} // namespace

// 레이어의 Save Child는 그 자리 함수의 인스턴스를 만들어 자리에 넣는다. undo는 자리만 되돌린다.
TEST(MaterialInstanceWindow_SavesALayerChild) {
    WindowBench bench;
    InstanceAssetBench& assets = bench.assets;
    const AssetId moss = AddMossLayers(bench, false);
    REQUIRE(!moss.IsNull() && bench.Open(bench.instance));
    editor::MaterialInstanceEditing& editing = *bench.window->Editing();
    REQUIRE(editing.Layers().own.layers.Size() == 2);

    // 빈 자리와 없는 레이어다.
    CHECK(
        bench.window->SaveLayerChildTo(ChildPath, MossLayerId, MaterialLayerSlot::Blend).Error() ==
        ErrorCode::NotFound);
    CHECK(bench.window->SaveLayerChildTo(ChildPath, Guid{1, 1}, MaterialLayerSlot::Layer).Error() ==
          ErrorCode::NotFound);
    CHECK(bench.window->SaveLayerChildTo(RockPath, MossLayerId, MaterialLayerSlot::Layer).Error() ==
          ErrorCode::AlreadyExists);

    const Result<AssetId> child =
        bench.window->SaveLayerChildTo(ChildPath, MossLayerId, MaterialLayerSlot::Layer);
    REQUIRE(child);
    CHECK(assets.HasType(ChildPath, ObjectTypeIdOf<MaterialFunctionInstance>()));
    CHECK(assets.FunctionParentOf(child.Value()) == moss);
    CHECK(editing.Layers().own.layers[1].value.layer == child.Value().value);
    CHECK(editing.Layers().own.layers[0].value.layer == moss.value);
    const editor::EditDocument& document = *bench.editor.details.document;
    CHECK(document.History().UndoCount() == 1);
    editor::CommandHeader header;
    header.requestId = 1;
    header.document = document.Id();
    header.expectedRevision = editor::AnyRevision;
    REQUIRE(bench.commands.Undo(header).IsSuccess());
    editing.Flush();
    CHECK(editing.Layers().own.layers[1].value.layer == moss.value);

    bench.window->Release();
    CHECK(
        bench.window->SaveLayerChildTo(ChildPath, MossLayerId, MaterialLayerSlot::Layer).Error() ==
        ErrorCode::NotReady);
}

// 쓸 레이어를 정한 Layer Stack이면 새 함수는 목록에 없다. 만들기만 하고 자리는 그대로 둔다.
TEST(MaterialInstanceWindow_KeepsAListedLayer) {
    WindowBench bench;
    const AssetId moss = AddMossLayers(bench, true);
    REQUIRE(!moss.IsNull() && bench.Open(bench.instance));
    editor::MaterialInstanceEditing& editing = *bench.window->Editing();
    REQUIRE(editing.Layers().own.layers.Size() == 2 && editing.Layers().choices.isLimited);
    const Result<AssetId> child =
        bench.window->SaveLayerChildTo(ChildPath, MossLayerId, MaterialLayerSlot::Layer);
    REQUIRE(child);
    CHECK(bench.assets.FunctionParentOf(child.Value()) == moss);
    CHECK(editing.Layers().own.layers[1].value.layer == moss.value);
    CHECK(bench.editor.details.document->History().UndoCount() == 0);
}

} // namespace material_instance_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
