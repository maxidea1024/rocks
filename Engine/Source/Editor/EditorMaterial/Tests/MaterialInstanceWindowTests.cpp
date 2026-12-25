#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "MaterialInstanceAssetBench.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Instances/MaterialInstanceEditing.h"
#include "../Private/Instances/MaterialInstanceWindow.h"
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
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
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
                              Text::FromValue("Platform Stats"))) {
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
        auto document = editing->OpenDocument(asset);
        if (!document) {
            return Result<void>::Failure(document.Error());
        }

        editor = {};
        editor.details.allocator = &assets.env.allocator;
        editor.details.document = document.Value();
        editor.details.commands = &commands;
        editor.details.object = assets.Open(asset);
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
                .preferences = &preferences};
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
    usize releases = 0;
    bool ok = false;
};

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
    REQUIRE(bench.ok && bench.Open(bench.instance));
    REQUIRE(bench.window->Docks() && bench.window->Preview() && bench.window->Editing() != nullptr);
    const ui::DockManager& docks = *bench.window->Docks();
    CHECK(docks.IsOpen(editor::MaterialInstanceEditorViewportTab));
    CHECK(docks.IsOpen(editor::MaterialInstanceEditorDetailsTab));
    // 조명을 저장할 모듈이 없으면 그 탭도 없다.
    CHECK(!docks.IsOpen(editor::MaterialInstanceEditorPreviewSceneTab));
    CHECK(bench.window->Editing()->ListError() == ErrorCode::None);
    bench.window->Update();
    CHECK(bench.releases == 0);

    bench.window->Release();
    CHECK(bench.window->IsReleased() && bench.window->Editing() == nullptr &&
          bench.window->Details() == nullptr);
    CHECK(bench.releases == 1 && !bench.window->NeedsFrames());
    bench.window->Release();
    bench.window->Update();
    CHECK(bench.releases == 1);
}

// 부모가 없어도 창은 열린다. 부모는 창에서 고친다.
TEST(MaterialInstanceWindow_OpensWithoutAParent) {
    WindowBench bench;
    REQUIRE(bench.ok);
    const AssetId orphan = bench.assets.MakeInstance("/Game/Rocks/MI_Orphan", {});
    REQUIRE(!orphan.IsNull() && bench.Open(orphan));
    bench.window->Update();
    CHECK(bench.window->Editing()->ListError() != ErrorCode::None);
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

} // namespace material_instance_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
