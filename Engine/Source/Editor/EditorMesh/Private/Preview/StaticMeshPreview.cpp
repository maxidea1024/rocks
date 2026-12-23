#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshPreview.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/Loc.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Clock.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 정적 메시 편집기의 미리보기다(Docs/Design/RocksStrata 48.8절 AP4).
namespace rocks::editor {

namespace {

constexpr TextLiteral StaticMeshPreviewFailedText =
    Loc("MeshEditor.Preview.LoadFailed",
        "The mesh could not be shown. See the Output Log for details.");
constexpr StringView StaticMeshPreviewCaptureName = "StaticMeshPreview.ppm";
constexpr StringView StaticMeshPreviewTopCaptureName = "StaticMeshPreviewTop.ppm";
// self-test가 메시·머티리얼 셰이더 준비를 기다리는 상한(초)이다(실패 판정만 — 준비 신호로 끝난다).
constexpr double StaticMeshPreviewReadySeconds = 300.0;

} // namespace

StaticMeshPreview::StaticMeshPreview(Allocator& allocator) noexcept : allocator_(allocator) {
}

StaticMeshPreview::~StaticMeshPreview() noexcept {
    Release();
}

Result<void> StaticMeshPreview::Build(const AssetEditorArgs& editor) noexcept {
    const AssetDocument* document =
        editor.details.document != nullptr ? editor.details.document->AsAssetDocument() : nullptr;
    if (document == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    scenes_ = editor.preview.scenes;
    auto viewport = SharedPtr<EditorPreviewViewport>::TryMake(
        allocator_, allocator_, editor.details.shaper,
        EditorPreviewViewportArgs{.scenes = editor.preview.scenes,
                                  .commands = editor.preview.commands,
                                  .menus = editor.preview.menus});
    if (!viewport) {
        return Result<void>::Failure(viewport.Error());
    }

    if (auto ready = viewport.Value()->Initialize(); !ready) {
        return ready;
    }

    viewport_ = Move(viewport.Value());
    if (editor.preview.worlds == nullptr || !editor.preview.worlds->IsReady()) {
        // 셸 렌더가 없다(시험·장면 연결 실패 — 셸이 이미 까닭을 남겼다). viewport가 안내 글을
        // 보인다.
        return Result<void>::Success();
    }

    if (auto built = BuildScene(editor, document->GetAssetId()); !built) {
        Log::Error(LogEditorMesh, "The static mesh preview scene could not be built ({Error})",
                   ErrorCodeName(built.Error()));
        Release();
        viewport_->SetProblem(Text(StaticMeshPreviewFailedText));
        return Result<void>::Success();
    }

    StaticMeshPreview* self = this;
    viewport_->SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda(
        [self]() noexcept { return self->TargetBounds(); }));
    viewport_->SetScene(scene_.Get());
    return Result<void>::Success();
}

Result<void> StaticMeshPreview::BuildScene(const AssetEditorArgs& editor, AssetId mesh) noexcept {
    const AssetPreviewProfile fallback(allocator_);
    const AssetPreviewProfile* profile = ConfiguredPreviewProfile(editor.preview.settings);
    auto scene = EditorPreviewScene::Create(allocator_, *editor.preview.worlds, "StaticMeshPreview",
                                            profile != nullptr ? *profile : fallback);
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    scene_ = Move(scene.Value());
    World& world = scene_->GetWorld();
    auto actor = world.SpawnActor<StaticMeshActor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component =
        world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    component_ = component.Value();
    SoftObjectRef<StaticMesh> reference(allocator_);
    if (auto assigned = reference.TryAssign(mesh, {}); !assigned) {
        return assigned;
    }

    return world.With<StaticMeshComponent>(component_,
                                           [&reference](StaticMeshComponent& value) noexcept {
                                               return value.SetStaticMesh(reference);
                                           });
}

void StaticMeshPreview::Release() noexcept {
    if (viewport_) {
        // view 토큰을 World보다 먼저 놓는다.
        viewport_->SetScene(nullptr);
        viewport_->SetTargetBounds({});
    }

    component_ = {};
    scene_.Reset();
}

Optional<Box<double>> StaticMeshPreview::TargetBounds() noexcept {
    // 로드 상태와 경계다(기다리는 중이면 pending).
    struct MeshState {
        bool pending = true;
        bool loaded = false;
        ComponentBounds bounds{};
    };

    auto read = scene_->GetWorld().With<StaticMeshComponent>(
        component_, [](StaticMeshComponent& value) noexcept {
            MeshState state;
            state.pending = value.IsMeshLoadPending();
            state.loaded = value.HasLoadedMeshInfo();
            if (state.loaded) {
                state.bounds = value.Bounds();
            }

            return state;
        });
    const bool loaded = read && read.Value().loaded;
    const bool failed = !read || (!loaded && !read.Value().pending);
    if (failed != failureShown_) {
        failureShown_ = failed;
        viewport_->SetProblem(failed ? Text(StaticMeshPreviewFailedText) : Text());
    }

    if (!loaded) {
        return Optional<Box<double>>();
    }

    const ComponentBounds& bounds = read.Value().bounds;
    return Optional<Box<double>>(
        Box<double>{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent});
}

bool StaticMeshPreview::SelfCheck(const PanelSelfCheckContext& context) const noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound() || !HasScene() ||
        scenes_ == nullptr) {
        return true;
    }

    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    const auto ready = [this]() noexcept {
        return viewport_->Hint() == EditorPreviewHint::None && viewport_->View().HasSceneImage() &&
               !scenes_->IsContentLoading();
    };
    while (!ready()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (viewport_->Hint() == EditorPreviewHint::Problem ||
            elapsed > StaticMeshPreviewReadySeconds || !context.drawFrames.Execute()) {
            Log::Error(LogEditorMesh, "The static mesh preview did not show its mesh");
            return false;
        }
    }

    // 마지막으로 올라온 자원까지 그린 다음 프레임을 찍는다.
    if (!context.drawFrames.Execute() || !context.capture.Execute(StaticMeshPreviewCaptureName)) {
        return false;
    }

    // 위에서 본 직교 화면과 격자다(하늘 구가 메시를 가리지 않고 격자 선이 나와야 한다).
    EditorViewportView& view = viewport_->View();
    const bool grid = view.IsGridVisible();
    const uint64 linesBefore = scenes_->LastEditorElementLines();
    view.SetViewportType(EditorViewportType::Top);
    view.SetGridVisible(true);
    viewport_->RequestFrame();
    const bool framed = context.drawFrames.Execute() && context.drawFrames.Execute();
    const bool lines = scenes_->LastEditorElementLines() > linesBefore;
    const bool captured = framed && context.capture.Execute(StaticMeshPreviewTopCaptureName);
    view.SetGridVisible(grid);
    view.SetViewportType(EditorViewportType::Perspective);
    viewport_->RequestFrame();
    if (!lines) {
        Log::Error(LogEditorMesh, "The static mesh preview drew no grid lines");
    }

    return captured && lines && context.drawFrames.Execute();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
