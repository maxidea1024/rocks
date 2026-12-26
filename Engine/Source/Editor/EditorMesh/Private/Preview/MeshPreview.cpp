#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreview.h"

#include "../EditorMeshLog.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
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
#include <EngineAssets/ComponentAssetLoader.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Clock.h>
#include <RenderData/EditorPicking.h>
#include <World/World.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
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

// 표시 번호를 렌더 장면의 값으로 바꾼다(없으면 −1).
int32 MeshPreviewMark(const Optional<uint32>& index) noexcept {
    return index.HasValue() ? static_cast<int32>(index.Value()) : -1;
}

bool IsSameSectionView(const EditorSectionView& left, const EditorSectionView& right) noexcept {
    if (left.lod != right.lod || left.isolatedSection != right.isolatedSection ||
        left.isolatedMaterial != right.isolatedMaterial ||
        left.selectedSection != right.selectedSection ||
        left.selectedMaterial != right.selectedMaterial ||
        left.hiddenSections.Size() != right.hiddenSections.Size()) {
        return false;
    }

    for (usize index = 0; index < left.hiddenSections.Size(); ++index) {
        if (left.hiddenSections[index] != right.hiddenSections[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

MeshPreview::MeshPreview(Allocator& allocator) noexcept
    : allocator_(allocator), nextHidden_(allocator) {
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
    if (kind_ == MeshEditorKind::Skeletal) {
        viewport_->SetStageBounds(EditorPreviewViewport::TargetBounds::CreateLambda(
            [self]() noexcept { return self->RestBounds(); }));
        // 섹션 클릭과 F의 섹션 맞추기는 UE에서도 스킨 메시 편집기에만 있다.
        viewport_->SetOnPick(EditorPreviewViewport::PickHandler::CreateLambda(
            [self](const EditorPreviewPick& pick) noexcept { self->OnPick(pick); }));
        viewport_->SetOnFocus(EditorPreviewViewport::FocusHandler::CreateLambda(
            [self]() noexcept { return self->Focus(); }));
    }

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

    return world.With<SkeletalMeshComponent>(
        component_, [&reference](SkeletalMeshComponent& value) noexcept {
            // 렌더러가 메시를 보았는지와 상관없이 자세와 천을 진행한다(UE Persona와 같다).
            value.SetVisibilityBasedPoseTick(
                VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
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
        viewport_->SetStageBounds({});
        viewport_->SetOnPick({});
        viewport_->SetOnFocus({});
    }

    component_ = {};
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
    if (kind_ == MeshEditorKind::Static) {
        NotifyStaticMesh();
    }

    // 천이 실패해도 섹션 표시는 따라간다.
    if (updated && kind_ == MeshEditorKind::Skeletal) {
        const Result<void> cloth = UpdateCloth(world);
        if (!cloth && !clothFailureReported_) {
            Log::Error(LogEditorMesh,
                       "The skeletal mesh preview could not simulate its clothing ({Error})",
                       ErrorCodeName(cloth.Error()));
        }

        clothFailureReported_ = !cloth;
    }

    if (updated) {
        updated = UpdateSections(world);
    }

    if (!updated && !updateFailureReported_) {
        Log::Error(LogEditorMesh, "The {Kind} mesh preview could not update its mesh ({Error})",
                   MeshPreviewKindName(kind_), ErrorCodeName(updated.Error()));
    }

    updateFailureReported_ = !updated;
    if (framedEmpty_) {
        const Result<Target> read = ReadTarget();
        if (read && read.Value().loaded && read.Value().bounds.sphereRadius > 0.0) {
            framedEmpty_ = false;
            viewport_->RequestFrame();
        }
    }
}

void MeshPreview::SetHiddenSections(HiddenSections&& hidden) noexcept {
    hidden_ = Move(hidden);
}

void MeshPreview::SetClothStopped(ClothStopped&& stopped) noexcept {
    clothStopped_ = Move(stopped);
}

void MeshPreview::SetSectionBounds(SectionBounds&& bounds) noexcept {
    sectionBounds_ = Move(bounds);
}

void MeshPreview::SetSectionMenu(SectionMenu&& menu) noexcept {
    sectionMenu_ = Move(menu);
}

void MeshPreview::SetSkinnedLodShown(SkinnedLodShown&& shown) noexcept {
    skinnedLodShown_ = Move(shown);
    shownGeneration_ = 0;
    shownLod_ = -1;
}

void MeshPreview::SetMorphWeights(MorphWeights&& weights) noexcept {
    morphWeights_ = Move(weights);
}

void MeshPreview::SetBonePose(BonePose&& pose) noexcept {
    bonePose_ = Move(pose);
}

void MeshPreview::SetSkeletalPoseShown(SkeletalPoseShown&& shown) noexcept {
    skeletalPoseShown_ = Move(shown);
    poseGeneration_ = 0;
    poseLod_ = -1;
}

void MeshPreview::SetElementPick(ElementPick&& pick) noexcept {
    elementPick_ = Move(pick);
}

void MeshPreview::SetElementFocus(ElementFocus&& focus) noexcept {
    elementFocus_ = Move(focus);
}

void MeshPreview::SetStaticMeshShown(StaticMeshShown&& shown) noexcept {
    staticMeshShown_ = Move(shown);
    shownStaticMesh_ = {};
}

void MeshPreview::NotifyStaticMesh() noexcept {
    if (!staticMeshShown_.IsBound()) {
        return;
    }

    // 로드 전이면 읽지 못한다. 다음 프레임에 다시 본다.
    (void)VisitStaticMesh(
        StaticMeshVisitor::CreateLambda([this](const PreviewStaticMesh& mesh) noexcept {
            if (!(mesh.handle == shownStaticMesh_)) {
                shownStaticMesh_ = mesh.handle;
                staticMeshShown_.Execute(mesh);
            }

            return Result<void>::Success();
        }));
}

void MeshPreview::NotifySkinnedLod(const SkeletalMeshComponent& component) noexcept {
    const SkinnedMeshShared* const mesh = component.LoadedSkinnedMesh();
    const int32 lod = component.RenderLod();
    if (!skinnedLodShown_.IsBound() || mesh == nullptr || lod < 0 ||
        (mesh->generation == shownGeneration_ && lod == shownLod_)) {
        return;
    }

    shownGeneration_ = mesh->generation;
    shownLod_ = lod;
    skinnedLodShown_.Execute(*mesh, static_cast<uint32>(lod));
}

bool MeshPreview::WriteBonePose(SkeletalMeshComponent& component) noexcept {
    if (!bonePose_.IsBound()) {
        return false;
    }

    // 자세가 실패해도 메시와 천, 섹션 표시는 따라간다.
    const auto written = bonePose_.Execute(component);
    if (!written && !poseFailureReported_) {
        Log::Error(LogEditorMesh,
                   "The skeletal mesh preview could not apply the bone transforms ({Error})",
                   ErrorCodeName(written.Error()));
    }

    poseFailureReported_ = !written;
    return written && written.Value();
}

bool MeshPreview::TakePoseMesh(const SkeletalMeshComponent& component) noexcept {
    const auto* const mesh = component.LoadedSkinnedMesh();
    const uint64 generation = mesh != nullptr ? mesh->generation : 0;
    const int32 lod = mesh != nullptr ? component.RenderLod() : -1;
    if (generation == poseGeneration_ && lod == poseLod_) {
        return false;
    }

    poseGeneration_ = generation;
    poseLod_ = lod;
    return true;
}

void MeshPreview::FillMarks(uint32 lod, EditorSectionView& view) const noexcept {
    const auto sectionOf = [lod](const Optional<MeshSectionRef>& mark) noexcept {
        return mark.HasValue() && mark.Value().lod == lod ? static_cast<int32>(mark.Value().section)
                                                          : -1;
    };
    view.lod = static_cast<int32>(lod);
    view.isolatedSection = sectionOf(state_->IsolatedSection());
    view.selectedSection = sectionOf(state_->HighlightedSection());
    view.isolatedMaterial = MeshPreviewMark(state_->IsolatedSlot());
    view.selectedMaterial = MeshPreviewMark(state_->HighlightedSlot());
}

Result<void> MeshPreview::UpdateSections(World& world) noexcept {
    const Optional<int32> lod = ShownLod();
    nextHidden_.Clear();
    if (hidden_.IsBound() && lod.HasValue() && lod.Value() >= 0) {
        if (auto asked = hidden_.Execute(static_cast<uint32>(lod.Value()), nextHidden_); !asked) {
            return asked;
        }
    }

    auto* const scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        return Result<void>::Success();
    }

    // 렌더 장면이 가진 값과 견준다. 거기서 저장하지 못했으면 다음 프레임에 다시 준다.
    // 메시가 바뀌어도 서브시스템이 컴포넌트마다 값을 이어 준다.
    EditorSectionView view;
    view.hiddenSections = nextHidden_.View();
    if (lod.HasValue() && lod.Value() >= 0) {
        FillMarks(static_cast<uint32>(lod.Value()), view);
    }

    if (view.IsDefault()) {
        view = {};
    }

    if (IsSameSectionView(view, scene->GetEditorSections(component_))) {
        return Result<void>::Success();
    }

    scene->SetEditorSections(component_, view);
    viewport_->View().RequestRedraw();
    return Result<void>::Success();
}

void MeshPreview::OnPick(const EditorPreviewPick& pick) noexcept {
    if (elementPick_.IsBound() && elementPick_.Execute(pick)) {
        return;
    }

    const auto* const scene = scene_->GetWorld().GetSubsystem<RenderSceneSubsystem>();
    const Optional<int32> shown = ShownLod();
    if (scene == nullptr || !shown.HasValue()) {
        return;
    }

    const render::EditorPickResult& result = pick.result;
    // 지금 장면과 맞지 않는 칸이 있는지다. 있으면 빈 곳을 눌렀다고 볼 수 없다.
    bool stale = false;
    // 칸이 미리보기 메시면 그 섹션이다.
    const auto sectionAt = [&](usize cell) noexcept {
        const render::RenderInstanceId instance = result.instances[cell];
        if (instance.IsNull()) {
            return Optional<uint32>();
        }

        const Optional<ObjectHandle> component = scene->FindComponent(instance);
        if (!component.HasValue()) {
            // 답이 오는 사이 LOD가 바뀌었거나 메시를 다시 만들었다.
            stale = true;
            return Optional<uint32>();
        }

        if (component.Value() != component_ || cell >= result.sections.Size() ||
            result.sections[cell] == render::EditorPickNoSection) {
            return Optional<uint32>();
        }

        // 새 LOD를 기다리며 앞 LOD를 그리는 동안의 답은 다른 LOD의 섹션 번호다.
        const Optional<uint32> lod = scene->FindInstanceLod(instance);
        if (!lod.HasValue() || static_cast<int32>(lod.Value()) != shown.Value()) {
            stale = true;
            return Optional<uint32>();
        }

        return Optional<uint32>(result.sections[cell]);
    };

    // 누른 칸이 먼저이고, 메시가 없으면 둘레 칸에서 행 순서로 찾는다(레벨 viewport와 같다).
    Optional<uint32> section;
    const IntVec2 at = pick.point - result.origin;
    if (at.x >= 0 && at.y >= 0 && at.x < result.size.x && at.y < result.size.y) {
        const usize cell =
            static_cast<usize>(at.y) * static_cast<usize>(result.size.x) + static_cast<usize>(at.x);
        if (cell < result.instances.Size()) {
            section = sectionAt(cell);
        }
    }

    for (usize cell = 0; !section.HasValue() && cell < result.instances.Size(); ++cell) {
        section = sectionAt(cell);
    }

    if (!section.HasValue()) {
        if (!stale) {
            state_->ClearHighlight();
        }

        return;
    }

    const MeshSectionRef picked{.lod = static_cast<uint32>(shown.Value()),
                                .section = section.Value()};
    state_->PickSection(picked);
    if (pick.click.button == EditorViewportButton::Right) {
        sectionMenu_.ExecuteIfBound(picked, pick.click);
    }
}

bool MeshPreview::Focus() noexcept {
    return FocusSection() || (elementFocus_.IsBound() && elementFocus_.Execute());
}

bool MeshPreview::FocusSection() noexcept {
    const Optional<MeshSectionRef>& section = state_->HighlightedSection();
    if (!section.HasValue()) {
        return false;
    }

    // 경계를 모르면 카메라를 그대로 둔다. 메시 전체로 물러나지 않는다(UE와 같다).
    const Optional<Box<double>> bounds = sectionBounds_.IsBound()
                                             ? sectionBounds_.Execute(section.Value())
                                             : Optional<Box<double>>();
    if (bounds.HasValue()) {
        const Box<double>& box = bounds.Value();
        if (auto framed = viewport_->View().FrameBox(box.Center(), box.HalfExtents()); !framed) {
            Log::Warning(LogEditorMesh, "The preview could not frame section {Section} ({Error})",
                         section.Value().section, ErrorCodeName(framed.Error()));
        }
    }

    return true;
}

Result<void> MeshPreview::UpdateStatic(World& world, int32 forcedLodModel) noexcept {
    return world.With<StaticMeshComponent>(component_,
                                           [forcedLodModel](StaticMeshComponent& value) noexcept {
                                               return value.SetForcedLodModel(forcedLodModel);
                                           });
}

Result<void> MeshPreview::UpdateSkeletal(World& world, int32 forcedLodModel) noexcept {
    // World가 멈춘 동안에도 LOD와 메시를 따르게, Tick이 하던 LOD 고르기와 skinning을 여기서도
    // 한다(기준 자세라 LOD나 메시, 본 자세가 바뀔 때만 다시 구한다).
    const uint64 frame = world.LastStep().frameIndex;
    Optional<uint32> minimumLod;
    bool poseChanged = false;
    Result<void> updated = world.With<SkeletalMeshComponent>(
        component_, [this, forcedLodModel, frame, &minimumLod,
                     &poseChanged](SkeletalMeshComponent& value) noexcept {
            if (auto forced = value.SetForcedLodModel(forcedLodModel); !forced) {
                return forced;
            }

            // 자동은 정적 메시처럼 LOD 0(Minimum LOD 아래면 그 LOD)이다. 렌더가 고른 값이 없으면
            // 컴포넌트는 앞 LOD에 머문다.
            value.SetDesiredLodFromRender(0);
            (void)value.UpdateLodStatus();
            if (value.LoadedSkinnedMesh() == nullptr) {
                // 그리던 메시가 없어졌으면 그 자세를 읽던 쪽도 비운다.
                poseChanged = TakePoseMesh(value);
                return Result<void>::Success();
            }

            minimumLod = static_cast<uint32>(value.ComputeMinLod());
            NotifySkinnedLod(value);
            const bool posed = WriteBonePose(value);
            poseChanged = TakePoseMesh(value) || posed;
            poseNotSkinned_ = poseNotSkinned_ || posed;
            if (poseNotSkinned_ || !value.HasSkinningFrame() ||
                value.SkinningLod() != value.RenderLod()) {
                if (auto refreshed = value.RefreshSkinning(frame); !refreshed) {
                    return refreshed;
                }

                poseNotSkinned_ = false;
            }

            if (!morphWeights_.IsBound()) {
                return Result<void>::Success();
            }

            // 가중치가 실패해도 메시와 천, 섹션 표시는 따라간다.
            const auto written = morphWeights_.Execute(value);
            if (!written && !morphFailureReported_) {
                Log::Error(LogEditorMesh,
                           "The skeletal mesh preview could not apply its morph target weights "
                           "({Error})",
                           ErrorCodeName(written.Error()));
            }

            morphFailureReported_ = !written;
            value.ApplyMorphTargets(frame);
            return Result<void>::Success();
        });
    if (minimumLod.HasValue()) {
        // 듣는 쪽이 World를 읽을 수 있게 컴포넌트를 놓은 뒤에 알린다.
        state_->SetMinimumLod(minimumLod.Value());
    }

    if (poseChanged && skeletalPoseShown_.IsBound()) {
        skeletalPoseShown_.Execute();
    }

    return updated;
}

Result<void> MeshPreview::UpdateCloth(World& world) noexcept {
    // 다음 프레임부터 돌거나 멈춘다(장면은 이 갱신보다 먼저 진행했다).
    const bool ticking = viewport_->IsOnScreen() && viewport_->View().IsRealtime();
    if (ticking != scene_->IsTicking()) {
        if (auto changed = scene_->SetTicking(ticking); !changed) {
            return changed;
        }
    }

    const bool stopped = clothStopped_.IsBound() && clothStopped_.Execute();
    return world.With<SkeletalMeshComponent>(
        component_, [stopped](SkeletalMeshComponent& value) noexcept -> Result<void> {
            if (value.DisablesClothSimulation() == stopped) {
                return Result<void>::Success();
            }

            // 다시 돌 때는 멈추기 전 자세가 아니라 기준 자세에서 시작한다(UE는 컴포넌트를 다시
            // 등록한다).
            value.SetDisableClothSimulation(stopped);
            return stopped ? Result<void>::Success() : value.RecreateClothingActors();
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

Result<void> MeshPreview::VisitStaticMesh(const StaticMeshVisitor& visit) const noexcept {
    if (!scene_ || kind_ != MeshEditorKind::Static) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto* const loader = scene_->GetWorld().GetSubsystem<ComponentAssetLoader>();
    AssetManager* const manager = loader != nullptr ? loader->Manager() : nullptr;
    const AssetLease* const lease =
        manager != nullptr ? loader->FindLease(component_, StaticMeshComponent::StaticMeshAssetSlot)
                           : nullptr;
    if (lease == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ErrorCode error = ErrorCode::None;
    const Result<void> opened = manager->With(*lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager->Registry();
        auto mesh = registry.Resolve<StaticMesh>(registry.OwnerAccess(), object);
        auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
        if (!mesh || !outermost) {
            error = mesh ? outermost.Error() : mesh.Error();
            return;
        }

        auto package = registry.Resolve<Package>(registry.OwnerAccess(), outermost.Value());
        if (!package) {
            error = package.Error();
            return;
        }

        const auto value = mesh.Value().Get();
        const auto bulk = package.Value().Get();
        if (!value || !bulk) {
            error = value ? bulk.Error() : value.Error();
            return;
        }

        const Result<void> visited = visit.Execute(PreviewStaticMesh{.handle = object,
                                                                     .value = *value.Value(),
                                                                     .package = *bulk.Value(),
                                                                     .registry = registry});
        if (!visited) {
            error = visited.Error();
        }
    });
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> MeshPreview::VisitSkeletalMesh(const SkeletalMeshVisitor& visit) const noexcept {
    if (!scene_ || kind_ != MeshEditorKind::Skeletal) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return scene_->GetWorld().With<SkeletalMeshComponent>(
        component_, [&visit](SkeletalMeshComponent& value) noexcept {
            return value.LoadedSkinnedMesh() != nullptr
                       ? visit.Execute(value)
                       : Result<void>::Failure(ErrorCode::NotReady);
        });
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
    framedEmpty_ = !(bounds.sphereRadius > 0.0);
    return Optional<Box<double>>(
        Box<double>{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent});
}

Optional<Box<double>> MeshPreview::RestBounds() const noexcept {
    // 메시 컴포넌트는 원점에 배율 없이 놓으므로 메시 공간이 곧 World다.
    Optional<Box<double>> rest;
    const Result<void> read = scene_->GetWorld().With<SkeletalMeshComponent>(
        component_, [&rest](SkeletalMeshComponent& value) noexcept {
            if (const auto* const mesh = value.LoadedSkinnedMesh()) {
                const ComponentBounds& bounds = mesh->bounds;
                rest =
                    Box<double>{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent};
            }
        });
    return read ? rest : Optional<Box<double>>();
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
