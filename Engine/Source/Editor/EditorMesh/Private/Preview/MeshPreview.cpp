#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreview.h"
#include "MeshPreviewState.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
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
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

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

MeshPreview::MeshPreview(Allocator& allocator) noexcept
    : allocator_(allocator), hiddenSections_(allocator), nextHidden_(allocator) {
}

MeshPreview::~MeshPreview() noexcept {
    Release();
}

Result<void> MeshPreview::Build(const AssetEditorArgs& editor, MeshEditorKind kind,
                                MeshPreviewState& state) noexcept {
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
                                  .menus = editor.preview.menus});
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
    if (auto spawned = kind_ == MeshEditorKind::Skeletal ? SpawnSkeletal(world, mesh)
                                                         : SpawnStatic(world, mesh);
        !spawned) {
        return spawned;
    }

    if (auto added = editor.preview.worlds->AddFrameClient(*this); !added) {
        return added;
    }

    worlds_ = editor.preview.worlds;
    return Result<void>::Success();
}

Result<void> MeshPreview::SpawnStatic(World& world, AssetId mesh) noexcept {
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

Result<void> MeshPreview::SpawnSkeletal(World& world, AssetId mesh) noexcept {
    auto actor = world.SpawnActor<SkeletalMeshActor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component =
        world.With<SkeletalMeshActor>(actor.Value(), [](SkeletalMeshActor& value) noexcept {
            return value.SkeletalMeshComponentHandle();
        });
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    component_ = component.Value();
    SoftObjectRef<SkinnedAsset> reference(allocator_);
    if (auto assigned = reference.TryAssign(mesh, {}); !assigned) {
        return assigned;
    }

    return world.With<SkeletalMeshComponent>(component_,
                                             [&reference](SkeletalMeshComponent& value) noexcept {
                                                 return value.SetSkinnedAsset(reference);
                                             });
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

    component_ = {};
    hiddenSections_.Clear();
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
    const int32 model = state_->Lod() + 1;
    World& world = scene_->GetWorld();
    Result<void> updated = kind_ == MeshEditorKind::Skeletal ? UpdateSkeletal(world, model)
                                                             : UpdateStatic(world, model);
    if (updated && kind_ == MeshEditorKind::Skeletal) {
        updated = UpdateSections(world);
    }

    if (!updated && !updateFailureReported_) {
        Log::Error(LogEditorMesh, "The {Kind} mesh preview could not update its mesh ({Error})",
                   MeshPreviewKindName(kind_), ErrorCodeName(updated.Error()));
    }

    updateFailureReported_ = !updated;
}

void MeshPreview::SetHiddenSections(HiddenSections&& hidden) noexcept {
    hidden_ = Move(hidden);
}

Result<void> MeshPreview::UpdateSections(World& world) noexcept {
    const Optional<int32> lod = ShownLod();
    nextHidden_.Clear();
    if (hidden_.IsBound() && lod.HasValue() && lod.Value() >= 0) {
        if (auto asked = hidden_.Execute(static_cast<uint32>(lod.Value()), nextHidden_); !asked) {
            return asked;
        }
    }

    bool same = nextHidden_.Size() == hiddenSections_.Size();
    for (usize index = 0; same && index < nextHidden_.Size(); ++index) {
        same = nextHidden_[index] == hiddenSections_[index];
    }

    auto* const scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (same || scene == nullptr) {
        return Result<void>::Success();
    }

    // 메시가 바뀌어도 서브시스템이 컴포넌트마다 값을 이어 준다.
    EditorSectionView view;
    view.hiddenSections = nextHidden_.View();
    scene->SetEditorSections(component_, view);
    Array<uint32> previous = Move(hiddenSections_);
    hiddenSections_ = Move(nextHidden_);
    nextHidden_ = Move(previous);
    viewport_->View().RequestRedraw();
    return Result<void>::Success();
}

Result<void> MeshPreview::UpdateStatic(World& world, int32 forcedLodModel) noexcept {
    return world.With<StaticMeshComponent>(component_,
                                           [forcedLodModel](StaticMeshComponent& value) noexcept {
                                               return value.SetForcedLodModel(forcedLodModel);
                                           });
}

Result<void> MeshPreview::UpdateSkeletal(World& world, int32 forcedLodModel) noexcept {
    // 컴포넌트가 Tick하지 않으므로 Tick이 하던 LOD 고르기와 skinning을 여기서 한다(기준 자세라
    // LOD나 메시가 바뀔 때만 다시 구한다).
    return world.With<SkeletalMeshComponent>(
        component_, [this, forcedLodModel](SkeletalMeshComponent& value) noexcept {
            if (auto forced = value.SetForcedLodModel(forcedLodModel); !forced) {
                return forced;
            }

            // 자동은 정적 메시처럼 LOD 0이다. 렌더가 고른 값이 없으면 컴포넌트는 앞 LOD에 머문다.
            value.SetDesiredLodFromRender(0);
            (void)value.UpdateLodStatus();
            if (value.LoadedSkinnedMesh() == nullptr ||
                (value.HasSkinningFrame() && value.SkinningLod() == value.RenderLod())) {
                return Result<void>::Success();
            }

            return value.RefreshSkinning(++skinningFrame_);
        });
}

Result<MeshPreview::Target> MeshPreview::ReadTarget() const noexcept {
    World& world = scene_->GetWorld();
    if (kind_ == MeshEditorKind::Skeletal) {
        return world.With<SkeletalMeshComponent>(
            component_, [](SkeletalMeshComponent& value) noexcept {
                const bool loaded = value.LoadedSkinnedMesh() != nullptr;
                return Target{.pending = value.IsMeshLoadPending(),
                              .loaded = loaded,
                              .bounds = loaded ? value.Bounds() : ComponentBounds{}};
            });
    }

    return world.With<StaticMeshComponent>(component_, [](StaticMeshComponent& value) noexcept {
        const bool loaded = value.HasLoadedMeshInfo();
        return Target{.pending = value.IsMeshLoadPending(),
                      .loaded = loaded,
                      .bounds = loaded ? value.Bounds() : ComponentBounds{}};
    });
}

Optional<int32> MeshPreview::ShownLod() const noexcept {
    if (!scene_) {
        return Optional<int32>();
    }

    World& world = scene_->GetWorld();
    const Result<int32> lod =
        kind_ == MeshEditorKind::Skeletal
            ? world.With<SkeletalMeshComponent>(
                  component_,
                  [](SkeletalMeshComponent& value) noexcept { return value.RenderLod(); })
            : world.With<StaticMeshComponent>(component_, [](StaticMeshComponent& value) noexcept {
                  return value.RenderLod();
              });
    return lod ? Optional<int32>(lod.Value()) : Optional<int32>();
}

Optional<Box<double>> MeshPreview::TargetBounds() noexcept {
    const Result<Target> read = ReadTarget();
    const bool loaded = read && read.Value().loaded;
    const bool failed = !read || (!loaded && !read.Value().pending);
    if (failed != failureShown_) {
        failureShown_ = failed;
        viewport_->SetProblem(failed ? Text(MeshPreviewFailedText) : Text());
    }

    if (!loaded) {
        return Optional<Box<double>>();
    }

    const ComponentBounds& bounds = read.Value().bounds;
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
    const uint64 linesBefore = scenes_->LastEditorElementLines();
    view.SetViewportType(EditorViewportType::Top);
    view.SetGridVisible(true);
    viewport_->RequestFrame();
    const bool framed = context.drawFrames.Execute() && context.drawFrames.Execute();
    const bool lines = scenes_->LastEditorElementLines() > linesBefore;
    const bool captured =
        framed && context.capture.Execute(skeletal ? SkeletalMeshPreviewTopCaptureName
                                                   : StaticMeshPreviewTopCaptureName);
    view.SetGridVisible(grid);
    view.SetViewportType(EditorViewportType::Perspective);
    viewport_->RequestFrame();
    if (!lines) {
        Log::Error(LogEditorMesh, "The {Kind} mesh preview drew no grid lines",
                   MeshPreviewKindName(kind_));
    }

    return captured && lines && context.drawFrames.Execute();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
