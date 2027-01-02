#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewPanel.h"

#include "../AssetName.h"
#include "../AssetReference.h"
#include "../EditorAnimationLog.h"
#include "AnimationPreviewMenus.h"
#include "AnimationSkeletonCommands.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace animation_preview_panel {

// 실행 취소 목록에 보이는 이름이다.
constexpr StringView ApplyMeshTitle = "Set Preview Mesh";

constexpr TextLiteral UpdateFailedText =
    Loc("AnimationPreview.UpdateFailed", "The preview could not be updated");
constexpr TextLiteral ShowMeshFailedText =
    Loc("AnimationPreview.Mesh.ShowFailed", "The preview mesh could not be changed");
constexpr TextLiteral ApplyMeshFailedText =
    Loc("AnimationPreview.Mesh.ApplyFailed", "The preview mesh could not be saved in the asset");

} // namespace animation_preview_panel

AnimationPreviewPanel::AnimationPreviewPanel(Allocator& allocator) noexcept
    : allocator_(allocator), picker_(allocator), events_(allocator), skeleton_(allocator),
      meshName_(allocator) {
}

AnimationPreviewPanel::~AnimationPreviewPanel() noexcept {
    Release();
}

Result<void> AnimationPreviewPanel::Build(AnimationPreviewPanelArgs&& args) noexcept {
    if (args.editor == nullptr || args.name.IsEmpty() || args.asset.read == nullptr ||
        args.asset.write == nullptr || args.id.IsNull() || args.editor->details.object.IsNull() ||
        args.editor->details.document == nullptr || args.editor->details.assets == nullptr ||
        args.editor->details.commands == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (preview_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AssetEditorArgs& editor = *args.editor;
    args_ = Move(args);
    args_.editor = nullptr;
    document_ = editor.details.document;
    object_ = editor.details.object;
    assets_ = editor.details.assets;
    edits_ = editor.details.commands;
    window_ = editor.window;
    browsing_ = editor.details.browsing;
    auto preview = UniquePtr<AnimationPreview>::TryMake(allocator_, allocator_);
    if (!preview) {
        return Result<void>::Failure(preview.Error());
    }

    if (auto built = preview.Value()->Build(editor, args_.name, args_.viewports, args_.moving);
        !built) {
        return built;
    }

    // 여기부터 preview_에는 늘 viewport가 있다.
    preview_ = Move(preview.Value());
    if (auto started = picker_.Start(
            {.assets = assets_,
             .preview = preview_.Get(),
             .anySkeleton = args_.asset.anySkeleton,
             .notify = Delegate<void(Text&&)>::CreateLambda([this](Text&& text) noexcept {
                 args_.notify.ExecuteIfBound(Move(text), Text());
             })});
        !started) {
        return started;
    }

    if (auto started = skeleton_.Start({.preview = preview_.Get(),
                                        .assets = assets_,
                                        .history = &document_->History(),
                                        .preferences = args_.skeletons,
                                        .shaper = editor.details.shaper});
        !started) {
        return started;
    }

    isStale_ = true;
    ConnectDrop();
    return preview_->HasScene() ? FollowEvents() : Result<void>::Success();
}

Result<void> AnimationPreviewPanel::FollowEvents() noexcept {
    return preview_->Scene()->GetWorld().With<SkeletalMeshComponent>(
        preview_->Character(), [this](SkeletalMeshComponent& mesh) noexcept {
            auto added = mesh.clipEvent.TryAddLambda(
                [this](WeakObjectRef<SkeletalMeshComponent>,
                       const SkeletalMeshClipEvent& event) noexcept { OnEvent(event); });
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            eventHandle_ = added.Value();
            return Result<void>::Success();
        });
}

void AnimationPreviewPanel::ConnectDrop() noexcept {
    preview_->Viewport()->SetAssetDrop(
        {.accepts = Delegate<bool(const AssetDragItem&)>::CreateLambda(
             [this](const AssetDragItem& item) noexcept {
                 return item.type == ObjectTypeIdOf<SkeletalMesh>() && CanChangeMesh() &&
                        picker_.CanShow(item.asset);
             }),
         .drop = Delegate<void(const AssetDragItem&)>::CreateLambda(
             [this](const AssetDragItem& item) noexcept { ChooseMesh(item.asset); })});
}

void AnimationPreviewPanel::SetShowMenu(const SharedPtr<ui::CommandList>& commands, uint64 domain,
                                        AnimationPreviewKind kind) noexcept {
    if (!preview_) {
        return;
    }

    // 메뉴의 함수는 Release가 비운다. 메뉴는 이 객체를 약하게 잡는다.
    preview_->Viewport()->SetShowMenu(
        ui::MenuFill::CreateLambda([this, commands, domain, kind](ui::MenuBuilder& menu) noexcept {
            AddAnimationShowMenu(menu, commands, domain, kind);
            return AddAnimationSkeletonMenu(menu, commands, domain, WeakFromThis(), allocator_);
        }));
}

void AnimationPreviewPanel::Release() noexcept {
    skeleton_.Release();
    if (preview_) {
        preview_->Viewport()->SetShowMenu({});
        preview_->Viewport()->SetAssetDrop({});
        if (preview_->HasScene()) {
            // World가 부서지며 내는 이벤트를 받지 않는다.
            (void)preview_->Scene()->GetWorld().With<SkeletalMeshComponent>(
                preview_->Character(), [this](SkeletalMeshComponent& mesh) noexcept {
                    (void)mesh.clipEvent.Remove(eventHandle_);
                });
        }

        preview_->Release();
    }

    picker_.Stop();
    preview_.Reset();
    browsing_ = nullptr;
    window_ = nullptr;
    edits_ = nullptr;
    assets_ = nullptr;
    document_ = nullptr;
    args_ = {};
}

// --- 캐릭터의 진행 ---

Result<void> AnimationPreviewPanel::Advance(SkeletalMeshComponent& mesh,
                                            const AnimationPreviewStep& step) noexcept {
    events_.Advance(step.shownSeconds);
    names_ = step.showsEvents && preview_->AreEventsShown() ? NamesOf(mesh) : nullptr;
    Result<void> advanced = mesh.AdvanceInEditor(step.seconds);
    names_ = nullptr;
    return advanced;
}

NamePool* AnimationPreviewPanel::NamesOf(const SkeletalMeshComponent& mesh) const noexcept {
    const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh();
    if (shared == nullptr) {
        return nullptr;
    }

    return shared->names != nullptr ? shared->names : mesh.GetWorld().Objects().Names();
}

void AnimationPreviewPanel::OnEvent(const SkeletalMeshClipEvent& event) noexcept {
    // 구간 이벤트는 시작만 보인다.
    if (names_ == nullptr ||
        (event.phase != ClipEventPhase::Triggered && event.phase != ClipEventPhase::Began)) {
        return;
    }

    const auto name = names_->Acquire(event.name);
    const Result<void> added =
        name ? events_.Add(name.Value().View()) : Result<void>::Failure(name.Error());
    if (!added) {
        Log::Warning(LogEditorAnimation,
                     "An event of {Asset} could not be shown in {Name} ({Error})", args_.id,
                     args_.name, ErrorCodeName(added.Error()));
    }
}

// --- 화면 ---

void AnimationPreviewPanel::Update() noexcept {
    if (!preview_) {
        return;
    }

    isStale_ = false;
    ReadAsset();
    seenRevision_ = assets_->Revision();
    picker_.Update(read_.skeleton, read_.mesh);
    KeepLod();
    skeleton_.Update();
    if (HidesEvents()) {
        events_.Clear();
    }

    ShowNotice();
    ShowMeshName();
}

bool AnimationPreviewPanel::NeedsUpdate() const noexcept {
    return preview_ && (isStale_ || !readGeneration_ || *readGeneration_ != Generation() ||
                        seenRevision_ != assets_->Revision() || !shownEvents_ ||
                        *shownEvents_ != events_.Revision() || HidesEvents() ||
                        isFailureShown_ != (preview_->Failure() != ErrorCode::None) ||
                        IsLodMissing() || skeleton_.NeedsUpdate());
}

bool AnimationPreviewPanel::HidesEvents() const noexcept {
    return !preview_->AreEventsShown() && !events_.IsEmpty();
}

uint64 AnimationPreviewPanel::Generation() const noexcept {
    const EditorPackageInfo* const package = assets_->Packages().Find(args_.id);
    return package != nullptr ? package->generation : 0;
}

void AnimationPreviewPanel::ReadAsset() noexcept {
    const uint64 generation = Generation();
    if (readGeneration_ && *readGeneration_ == generation) {
        return;
    }

    readGeneration_ = generation;
    if (auto read = args_.asset.read(assets_->Packages(), object_, read_); !read) {
        Log::Error(LogEditorAnimation, "{Name} could not read {Asset} ({Error})", args_.name,
                   args_.id, ErrorCodeName(read.Error()));
    }
}

void AnimationPreviewPanel::KeepLod() noexcept {
    if (IsLodMissing()) {
        (void)preview_->SetLod(AnimationPreview::AutoLod);
        preview_->Viewport()->RefreshToolBar();
    }
}

bool AnimationPreviewPanel::IsLodMissing() const noexcept {
    // 따라 하는 메시의 LOD가 적어도 고른 것은 남긴다. 그동안은 마지막 LOD를 그린다.
    if (preview_->IsFollowing()) {
        return false;
    }

    // 메시를 로드하는 동안에는 LOD의 수를 모른다. 로드가 끝난 프레임에 알게 된다.
    const int32 count = preview_->LodCount();
    return count > 0 && preview_->Lod() >= count;
}

void AnimationPreviewPanel::ShowMessage(const Text& message, bool isCenter) noexcept {
    if (!preview_) {
        return;
    }

    EditorPreviewViewport& viewport = *preview_->Viewport();
    viewport.SetProblem(isCenter ? message.Clone() : Text());
    viewport.SetAlert({.message = isCenter ? Text() : message.Clone()});
}

bool AnimationPreviewPanel::IsMeshFailed() const noexcept {
    if (!preview_ || picker_.State() != AnimationPreviewMeshChoice::Chosen) {
        return false;
    }

    const EditorPreviewMeshState mesh = preview_->Mesh();
    return !mesh.isPending && !mesh.isLoaded;
}

void AnimationPreviewPanel::ShowNotice() noexcept {
    const bool isFailed = preview_->Failure() != ErrorCode::None;
    if (isFailed == isFailureShown_ && shownEvents_ && *shownEvents_ == events_.Revision()) {
        return;
    }

    isFailureShown_ = isFailed;
    shownEvents_ = events_.Revision();
    EditorPreviewViewport& viewport = *preview_->Viewport();
    if (isFailed) {
        viewport.SetNotice(Text(animation_preview_panel::UpdateFailedText));
        return;
    }

    String lines(allocator_);
    if (auto written = events_.Write(lines); !written) {
        Log::Warning(LogEditorAnimation,
                     "The events of {Asset} could not be shown in {Name} ({Error})", args_.id,
                     args_.name, ErrorCodeName(written.Error()));
    }

    viewport.SetNotice(lines.IsEmpty() ? Text() : Text::FromValue(lines.View()));
}

void AnimationPreviewPanel::ShowMeshName() noexcept {
    String name(allocator_);
    if (const AssetId mesh = picker_.Shown(); !mesh.IsNull()) {
        // 이름을 바꾸는 동안 잠시 읽지 못하면 앞의 이름을 둔다.
        if (!ReadAssetName(assets_->Packages(), mesh, name, allocator_)) {
            return;
        }
    }

    if (name.View() == meshName_.View()) {
        return;
    }

    meshName_ = Move(name);
    if (window_ != nullptr) {
        window_->RequestToolBarRebuild();
    }
}

void AnimationPreviewPanel::Notify(Text&& text, ErrorCode error) noexcept {
    args_.notify.ExecuteIfBound(Move(text), Text::FromValue(ErrorCodeName(error)));
}

void AnimationPreviewPanel::RequestRedraw() noexcept {
    if (preview_) {
        preview_->Viewport()->View().RequestRedraw();
    }
}

// --- 메시 ---

RelatedAssetSubject AnimationPreviewPanel::RelatedSubject() const noexcept {
    if (!preview_) {
        return {};
    }

    // 스켈레톤을 읽지 못하면 빈 id로 남는다. 그때 줄은 창의 에셋만 보인다.
    AnimationPreviewAssetValue value;
    (void)args_.asset.read(assets_->Packages(), object_, value);
    return {.asset = args_.id,
            .type = args_.asset.type,
            .skeleton = value.skeleton,
            .previewMesh = ShownMesh()};
}

AssetId AnimationPreviewPanel::ShownMesh() const noexcept {
    if (!preview_->IsFollowing()) {
        return picker_.Shown();
    }

    AssetId shown;
    if (const ObjectHandle character = preview_->ShownCharacter(); !character.IsNull()) {
        (void)preview_->Scene()->GetWorld().With<SkeletalMeshComponent>(
            character, [&shown](SkeletalMeshComponent& mesh) noexcept {
                shown = mesh.GetSkinnedAsset().asset;
            });
    }

    return shown;
}

bool AnimationPreviewPanel::CanChangeMesh() const noexcept {
    return preview_ && !preview_->IsFollowing() &&
           !(args_.asset.anySkeleton && document_->IsReadOnly());
}

void AnimationPreviewPanel::ChooseMesh(AssetId mesh) noexcept {
    if (!CanChangeMesh()) {
        return;
    }

    if (args_.asset.anySkeleton) {
        // 화면은 다음 Update가 에셋을 보고 바꾼다.
        if (!(mesh == read_.mesh)) {
            WriteMesh(mesh);
        }

        return;
    }

    if (auto chosen = picker_.Choose(mesh); !chosen) {
        Log::Warning(LogEditorAnimation, "The preview mesh {Mesh} could not be shown ({Error})",
                     mesh, ErrorCodeName(chosen.Error()));
        Notify(Text(animation_preview_panel::ShowMeshFailedText), chosen.Error());
        return;
    }

    isStale_ = true;
    RequestRedraw();
}

bool AnimationPreviewPanel::CanApplyMesh() const noexcept {
    return CanChangeMesh() && picker_.State() == AnimationPreviewMeshChoice::Chosen &&
           !(picker_.Shown() == read_.mesh) && !document_->IsReadOnly() &&
           CanReferenceAsset(assets_->Packages(), args_.id, picker_.Shown());
}

void AnimationPreviewPanel::ApplyMesh() noexcept {
    if (CanApplyMesh()) {
        WriteMesh(picker_.Shown());
    }
}

void AnimationPreviewPanel::WriteMesh(AssetId mesh) noexcept {
    using namespace animation_preview_panel;
    if (!picker_.CanShow(mesh) || !CanReferenceAsset(assets_->Packages(), args_.id, mesh)) {
        Notify(Text(ApplyMeshFailedText), ErrorCode::InvalidArgument);
        return;
    }

    EditorPackageSet* const packages = &assets_->Packages();
    const auto write = args_.asset.write;
    CommandHeader header;
    header.document = document_->Id();
    const CommandResult result = edits_->EditFields(
        header, Span<const ObjectHandle>(&object_, 1), Span<const Guid>(&args_.asset.meshField, 1),
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [packages, mesh, write](ObjectHandle object, uint32) noexcept {
                auto written = write(*packages, object, mesh);
                return written ? Result<bool>::Success(true)
                               : Result<bool>::Failure(written.Error());
            }),
        ApplyMeshTitle);
    if (!result.IsSuccess()) {
        Log::Warning(LogEditorAnimation,
                     "The preview mesh of {Asset} was not set: {Status} ({Error})", args_.id,
                     CommandStatusName(result.status), ErrorCodeName(result.error));
        Notify(Text(ApplyMeshFailedText), result.error);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
