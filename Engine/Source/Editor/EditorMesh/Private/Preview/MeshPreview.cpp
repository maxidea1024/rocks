#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreview.h"
#include "MeshPreviewState.h"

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
#include <Platform/Clock.h>
#include <World/World.h>

// 메시 편집기의 미리보기다(Docs/Design/MeshEditor 13.4절, RocksStrata 48.8절 AP4).
namespace rocks::editor {

namespace {

constexpr TextLiteral MeshPreviewFailedText =
    Loc("MeshEditor.Preview.LoadFailed",
        "The mesh could not be shown. See the Output Log for details.");
constexpr StringView StaticMeshPreviewCaptureName = "StaticMeshPreview.ppm";
constexpr StringView StaticMeshPreviewTopCaptureName = "StaticMeshPreviewTop.ppm";
constexpr StringView SkeletalMeshPreviewCaptureName = "SkeletalMeshPreview.ppm";
constexpr StringView SkeletalMeshPreviewTopCaptureName = "SkeletalMeshPreviewTop.ppm";
// self-test가 메시·머티리얼 셰이더 준비를 기다리는 상한(초)이다(실패 판정만 — 준비 신호로 끝난다).
constexpr double MeshPreviewReadySeconds = 300.0;

// 로그가 부르는 종류 이름이다.
StringView MeshPreviewKindName(MeshEditorKind kind) noexcept {
    return kind == MeshEditorKind::Skeletal ? StringView("skeletal") : StringView("static");
}

} // namespace

MeshPreview::MeshPreview(Allocator& allocator) noexcept : allocator_(allocator), mesh_(allocator) {
}

MeshPreview::~MeshPreview() noexcept {
    Release();
}

Result<void> MeshPreview::Build(const AssetEditorArgs& editor, MeshEditorKind kind,
                                MeshPreviewState& state,
                                EditorViewportModuleApi* viewports) noexcept {
    const AssetDocument* document =
        editor.details.document != nullptr ? editor.details.document->AsAssetDocument() : nullptr;
    if (document == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    kind_ = kind;
    scenes_ = editor.preview.scenes;
    auto viewport = SharedPtr<EditorPreviewViewport>::TryMake(
        allocator_, allocator_, editor.details.shaper,
        EditorPreviewViewportArgs{.scenes = editor.preview.scenes,
                                  .commands = editor.preview.commands,
                                  .menus = editor.preview.menus,
                                  .profiles = viewports});
    if (!viewport) {
        return Result<void>::Failure(viewport.Error());
    }

    if (auto ready = viewport.Value()->Initialize(); !ready) {
        return ready;
    }

    viewport_ = Move(viewport.Value());
    auto heard = state.OnChanged().TryAddRaw(this, &MeshPreview::OnStateChanged);
    if (!heard) {
        return Result<void>::Failure(heard.Error());
    }

    state_ = &state;
    stateChanged_ = heard.Value();
    if (editor.preview.worlds == nullptr || !editor.preview.worlds->IsReady()) {
        // 셸 렌더가 없다(시험·장면 연결 실패 — 셸이 이미 까닭을 남겼다). viewport가 안내 글을
        // 보인다.
        return Result<void>::Success();
    }

    if (auto built = BuildScene(editor, document->GetAssetId()); !built) {
        Log::Error(LogEditorMesh, "The {Kind} mesh preview scene could not be built ({Error})",
                   MeshPreviewKindName(kind), ErrorCodeName(built.Error()));
        ReleaseScene();
        viewport_->SetProblem(Text(MeshPreviewFailedText));
        return Result<void>::Success();
    }

    MeshPreview* self = this;
    viewport_->SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda(
        [self]() noexcept { return self->TargetBounds(); }));
    viewport_->SetScene(scene_.Get());
    return Result<void>::Success();
}

Result<void> MeshPreview::BuildScene(const AssetEditorArgs& editor, AssetId mesh) noexcept {
    auto scene = EditorPreviewScene::Create(allocator_, *editor.preview.worlds,
                                            kind_ == MeshEditorKind::Skeletal
                                                ? StringView("SkeletalMeshPreview")
                                                : StringView("StaticMeshPreview"),
                                            AssetPreviewProfile(allocator_));
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    scene_ = Move(scene.Value());
    if (editor.preview.settings != nullptr) {
        if (auto followed = scene_->FollowSettings(*editor.preview.settings); !followed) {
            return followed;
        }
    }

    World& world = scene_->GetWorld();
    const EditorPreviewMeshKind kind = kind_ == MeshEditorKind::Skeletal
                                           ? EditorPreviewMeshKind::Skeletal
                                           : EditorPreviewMeshKind::Static;
    if (auto shown = mesh_.Show(world, kind, mesh); !shown) {
        return shown;
    }

    if (auto added = editor.preview.worlds->AddFrameClient(*this); !added) {
        return added;
    }

    worlds_ = editor.preview.worlds;
    return Result<void>::Success();
}

void MeshPreview::Release() noexcept {
    ReleaseScene();
    if (state_ != nullptr) {
        (void)state_->OnChanged().Remove(stateChanged_);
        state_ = nullptr;
    }
}

void MeshPreview::ReleaseScene() noexcept {
    if (worlds_ != nullptr) {
        worlds_->RemoveFrameClient(*this);
        worlds_ = nullptr;
    }

    if (viewport_) {
        // view 토큰을 World보다 먼저 놓는다.
        viewport_->SetScene(nullptr);
        viewport_->SetTargetBounds({});
    }

    mesh_.Forget();
    scene_.Reset();
}

void MeshPreview::OnStateChanged() noexcept {
    if (!viewport_) {
        return;
    }

    // 툴바의 LOD 글이 따라가고, Realtime이 꺼져도 새 LOD를 그린다.
    viewport_->RefreshToolBar();
    viewport_->View().RequestRedraw();
}

void MeshPreview::UpdateFrame(double) noexcept {
    if (!scene_ || state_ == nullptr) {
        return;
    }

    // 0은 자동, n + 1은 LOD n이다(UE ForcedLodModel). AutoLod가 −1이라 하나를 더하면 된다.
    static_assert(MeshPreviewState::AutoLod == -1, "AutoLod must map to forced LOD model 0");
    const Result<void> updated = mesh_.Update(state_->Lod() + 1);
    if (!updated && !updateFailureReported_) {
        Log::Error(LogEditorMesh, "The {Kind} mesh preview could not update its mesh ({Error})",
                   MeshPreviewKindName(kind_), ErrorCodeName(updated.Error()));
    }

    updateFailureReported_ = !updated;
}

Optional<int32> MeshPreview::ShownLod() const noexcept {
    return scene_ ? Optional<int32>(mesh_.Read().lod) : Optional<int32>();
}

Optional<Box<double>> MeshPreview::TargetBounds() noexcept {
    const EditorPreviewMeshState mesh = mesh_.Read();
    const bool failed = !mesh.isLoaded && !mesh.isPending;
    if (failed != failureShown_) {
        failureShown_ = failed;
        viewport_->SetProblem(failed ? Text(MeshPreviewFailedText) : Text());
    }

    if (!mesh.isLoaded) {
        return Optional<Box<double>>();
    }

    const ComponentBounds& bounds = mesh.bounds;
    return Optional<Box<double>>(
        Box<double>{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent});
}

bool MeshPreview::SelfCheck(const PanelSelfCheckContext& context) const noexcept {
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
        if (viewport_->Hint() == EditorPreviewHint::Problem || elapsed > MeshPreviewReadySeconds ||
            !context.drawFrames.Execute()) {
            Log::Error(LogEditorMesh, "The {Kind} mesh preview did not show its mesh",
                       MeshPreviewKindName(kind_));
            return false;
        }
    }

    const bool skeletal = kind_ == MeshEditorKind::Skeletal;
    // 마지막으로 올라온 자원까지 그린 다음 프레임을 찍는다.
    if (!context.drawFrames.Execute() ||
        !context.capture.Execute(skeletal ? SkeletalMeshPreviewCaptureName
                                          : StaticMeshPreviewCaptureName)) {
        return false;
    }

    // 위에서 본 직교 화면과 격자다(하늘 구가 메시를 가리지 않고 격자 선이 나와야 한다).
    EditorViewportView& view = viewport_->View();
    const bool grid = view.IsGridVisible();
    view.SetViewportType(EditorViewportType::Top);
    // 격자를 끈 프레임을 먼저 그려, 뒤의 선 수가 앞 프레임의 것이 아님을 확실히 한다.
    view.SetGridVisible(false);
    viewport_->RequestFrame();
    const bool cleared = context.drawFrames.Execute() && context.drawFrames.Execute() &&
                         viewport_->LastGridLines() == 0;
    view.SetGridVisible(true);
    viewport_->RequestFrame();
    const bool framed = context.drawFrames.Execute() && context.drawFrames.Execute();
    const bool lines = cleared && viewport_->LastGridLines() > 0;
    const bool captured =
        framed && context.capture.Execute(skeletal ? SkeletalMeshPreviewTopCaptureName
                                                   : StaticMeshPreviewTopCaptureName);
    view.SetGridVisible(grid);
    view.SetViewportType(EditorViewportType::Perspective);
    viewport_->RequestFrame();
    if (!lines) {
        Log::Error(LogEditorMesh, "The {Kind} mesh preview did not follow its grid setting",
                   MeshPreviewKindName(kind_));
    }

    return captured && lines && context.drawFrames.Execute();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
