#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditorWindow.h"
#include "../Private/Preview/MeshPreview.h"
#include "MeshDetailsTestSupport.h"
#include "MeshEditorWindowTestSupport.h"

#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Platform.h>

// 메시 창의 Preview Scene Settings 탭 시험이다(Docs/Design/MeshEditor 13.7절 1): 스킨 메시는 세부
// 탭 뒤에 열려 있음, 정적 메시는 닫혀 있다가 세부 묶음에 열림, 뷰포트 모듈이 없으면 탭도 없음,
// 내용은 한 번만 만들고 창과 함께 놓음.
namespace mesh_preview_scene_tab_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using editor::MeshEditorWindow;
using editor::PreviewSceneSettings;
using editor::PreviewSceneTab;
using mesh_editor_window_test::EmptyDetails;

namespace {

// 설정 없이 빈 내용을 만드는 뷰포트 모듈 대역이다.
struct FakeViewports final : editor::EditorViewportModuleApi {
    explicit FakeViewports(Allocator& memory) noexcept : allocator(memory) {
    }

    Result<SharedPtr<PreviewSceneSettings>>
    MakePreviewSceneSettings(editor::PreviewSceneSettingsArgs args) noexcept override {
        ++asked;
        if (fail) {
            return Result<SharedPtr<PreviewSceneSettings>>::Failure(ErrorCode::OutOfMemory);
        }

        sceneBound = args.scene.IsBound();
        scene = sceneBound ? args.scene.Execute() : nullptr;
        return SharedPtr<PreviewSceneSettings>::TryMake(allocator, allocator, args.shaper,
                                                        ui::Platform{});
    }

    Result<void> StorePreviewRig(config::ConfigContext&,
                                 const editor::PreviewRigState&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SelectPreviewProfile(config::ConfigContext&, usize) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Allocator& allocator;
    editor::EditorPreviewScene* scene = nullptr;
    uint32 asked = 0;
    bool sceneBound = false;
    bool fail = false;
};

// 창 하나다(세부는 빈 요소, 미리보기 World 없음).
struct TabWindow {
    TabWindow(Scene& scene, MeshEditorKind kind,
              editor::EditorViewportModuleApi* viewports) noexcept
        : extensions(scene.allocator), window(scene.allocator) {
        auto details = extensions.RegisterAssetDetails(EmptyDetails(scene.allocator));
        if (!details) {
            return;
        }

        token = Move(details.Value());
        const bool skeletal = kind == MeshEditorKind::Skeletal;
        editor::AssetEditorArgs args;
        args.details.allocator = &scene.allocator;
        args.details.document = skeletal ? scene.bodyDoc : scene.boxDoc;
        args.details.commands = &scene.commands;
        args.details.object = skeletal ? scene.body : scene.box;
        args.details.shaper = scene.shaper;
        args.details.assets = &scene.assets.session;
        ready = window
                    .Build({.kind = kind,
                            .editor = &args,
                            .extensions = &extensions,
                            .viewports = viewports})
                    .IsOk();
    }

    ~TabWindow() noexcept {
        window.Release();
    }

    editor::ShellExtensions extensions;
    editor::ShellExtensionToken token;
    MeshEditorWindow window;
    bool ready = false;
};

} // namespace

// 스킨 메시 창은 세부 탭 뒤에 열어 둔다. 닫았다 열어도 같은 내용이다.
TEST(MeshPreviewSceneTab_SkeletalBehindDetails) {
    Scene scene;
    REQUIRE(scene.ready);
    FakeViewports viewports(scene.allocator);
    TabWindow bench(scene, MeshEditorKind::Skeletal, &viewports);
    REQUIRE(bench.ready);
    ui::DockManager& docks = *bench.window.Docks();
    const StringView id = editor::SkeletalMeshEditorPreviewSceneTab;
    const StringView details = editor::SkeletalMeshEditorAssetDetailsTab;
    CHECK(docks.IsOpen(id) && !docks.IsActive(id));
    CHECK(docks.IsActive(details));
    REQUIRE(docks.ActivateTab(id));
    CHECK(docks.IsActive(id) && !docks.IsActive(details));

    const PreviewSceneSettings* settings = bench.window.PreviewScene()->Settings();
    REQUIRE(settings != nullptr);
    CHECK(viewports.asked == 1u);
    CHECK(viewports.sceneBound && viewports.scene == nullptr);
    REQUIRE(docks.CloseTab(id));
    REQUIRE(docks.OpenTab(id));
    CHECK(bench.window.PreviewScene()->Settings() == settings);
    CHECK(viewports.asked == 1u);
    bench.window.Release();
    CHECK(bench.window.PreviewScene() == nullptr);
}

// 정적 메시 창은 닫아 두고, 열면 세부와 같은 묶음 앞에 선다. 열기 전에는 내용을 만들지 않는다.
TEST(MeshPreviewSceneTab_StaticOpensBesideDetails) {
    Scene scene;
    REQUIRE(scene.ready);
    FakeViewports viewports(scene.allocator);
    TabWindow bench(scene, MeshEditorKind::Static, &viewports);
    REQUIRE(bench.ready);
    ui::DockManager& docks = *bench.window.Docks();
    const StringView id = editor::StaticMeshEditorPreviewSceneTab;
    const StringView details = editor::StaticMeshEditorDetailsTab;
    CHECK(!docks.IsOpen(id) && docks.IsActive(details));
    CHECK(viewports.asked == 0u);
    CHECK(bench.window.PreviewScene()->Settings() == nullptr);
    REQUIRE(docks.OpenTab(id));
    CHECK(docks.IsActive(id) && !docks.IsActive(details));
    CHECK(viewports.asked == 1u);

    // 툴바 메뉴의 마지막 줄도 같은 탭을 연다.
    REQUIRE(docks.CloseTab(id));
    REQUIRE(bench.window.Preview() != nullptr && bench.window.Preview()->Viewport());
    CHECK(bench.window.Preview()->Viewport()->CanOpenSettings());
    bench.window.Preview()->Viewport()->OpenSettings();
    CHECK(docks.IsActive(id));
    CHECK(viewports.asked == 1u);
}

// 뷰포트 모듈이 없으면 탭이 없고 창은 그대로 열린다.
TEST(MeshPreviewSceneTab_NeedsViewportModule) {
    Scene scene;
    REQUIRE(scene.ready);
    TabWindow bench(scene, MeshEditorKind::Skeletal, nullptr);
    REQUIRE(bench.ready);
    CHECK(bench.window.PreviewScene() == nullptr);
    CHECK(!bench.window.Docks()->OpenTab(editor::SkeletalMeshEditorPreviewSceneTab));
    CHECK(bench.window.Docks()->IsActive(editor::SkeletalMeshEditorAssetDetailsTab));
}

// 탭 객체의 잘못된 시작, 실패 뒤 다시 만들기, 놓은 뒤다.
TEST(MeshPreviewSceneTab_ContentLifetime) {
    Scene scene;
    REQUIRE(scene.ready);
    FakeViewports viewports(scene.allocator);
    PreviewSceneTab tab;
    CHECK(tab.Content().Error() == ErrorCode::NotReady);
    CHECK(tab.Start({.shaper = scene.shaper}).Error() == ErrorCode::InvalidArgument);
    CHECK(tab.Start({.viewports = &viewports}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(tab.Start({.viewports = &viewports, .shaper = scene.shaper}));
    CHECK(tab.Start({.viewports = &viewports, .shaper = scene.shaper}).Error() ==
          ErrorCode::AlreadyExists);
    viewports.fail = true;
    CHECK(tab.Content().Error() == ErrorCode::OutOfMemory);
    CHECK(tab.Settings() == nullptr);
    viewports.fail = false;
    auto content = tab.Content();
    REQUIRE(content);
    CHECK(content.Value().Get() == tab.Settings());
    CHECK(viewports.asked == 2u);
    tab.Release();
    tab.Release();
    CHECK(tab.Content().Error() == ErrorCode::NotReady);
}

} // namespace mesh_preview_scene_tab_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
