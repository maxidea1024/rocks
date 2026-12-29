#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreview.h"

#include "../../EditorAnimationLog.h"
#include "../../Preview/AnimationPreviewAsset.h"
#include "../../Preview/AnimationPreviewKind.h"
#include "../AnimationGraphApplying.h"
#include "../AnimationGraphChecker.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace animation_graph_preview {

// World와 로그의 이름이다.
constexpr StringView PreviewName = "AnimationGraphPreview";
constexpr TextLiteral RestartFailedText =
    Loc("AnimationGraphEditor.Preview.RestartFailed", "The preview could not be started again");
constexpr TextLiteral FollowingText =
    Loc("AnimationGraphEditor.Preview.Following",
        "The viewport shows the debug target. Choose Preview as the debug target to play the "
        "preview.");

} // namespace animation_graph_preview

AnimationGraphPreview::AnimationGraphPreview(Allocator& allocator) noexcept
    : allocator_(allocator), values_(allocator), tree_(allocator) {
}

AnimationGraphPreview::~AnimationGraphPreview() noexcept {
    Release();
}

Result<void> AnimationGraphPreview::Build(AnimationGraphPreviewArgs&& args) noexcept {
    if (args.editor == nullptr || args.nodes == nullptr || !args.model || args.asset.IsNull() ||
        args.object.IsNull() || args.editor->details.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AssetEditorArgs& editor = *args.editor;
    args_ = Move(args);
    args_.editor = nullptr;
    assets_ = editor.details.assets;
    shaper_ = editor.details.shaper;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<AnimationPreviewPanel>::TryMake(allocator_, allocator_);
    if (!stack || !panel) {
        return Result<void>::Failure(!stack ? stack.Error() : panel.Error());
    }

    if (auto built = panel.Value()->Build({.editor = &editor,
                                           .name = animation_graph_preview::PreviewName,
                                           .viewports = args_.viewports,
                                           .asset = AnimationPreviewAssetOf<AnimationGraph>(),
                                           .id = args_.asset,
                                           .notify = Delegate<void(Text&&, Text&&)>::CreateLambda(
                                               [this](Text&& text, Text&& detail) noexcept {
                                                   args_.notify.ExecuteIfBound(Move(text),
                                                                               Move(detail));
                                               })});
        !built) {
        return built;
    }

    // 여기부터 panel_에는 늘 viewport가 있다.
    stack_ = Move(stack.Value());
    panel_ = Move(panel.Value());

    if (auto started = tree_.Start({.packages = &assets_->Packages(),
                                    .nodes = args_.nodes,
                                    .applied = editor.appliedEdits,
                                    .values = &values_,
                                    .asset = args_.asset,
                                    .object = args_.object});
        !started) {
        return started;
    }

    clock_.SetPlaying(true);
    Preview()->SetDrive(AnimationPreview::Drive::CreateRaw(this, &AnimationGraphPreview::Advance));
    return stack_->TryAddSlot(SharedPtr<ui::Element>(Preview()->Viewport()), ui::Fill(1.0f));
}

Result<void> AnimationGraphPreview::Start(const SharedPtr<AnimationGraphApplying>& applying,
                                          const AnimationGraphChecker& checker) noexcept {
    if (!applying) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Preview() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    applying_ = applying;
    checker_ = &checker;
    isStale_ = true;
    return Result<void>::Success();
}

Result<void> AnimationGraphPreview::Connect(const SharedPtr<ui::CommandList>& commands) noexcept {
    if (Preview() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto transport = UniquePtr<AnimationPreviewTransport>::TryMake(allocator_, allocator_);
    if (!transport) {
        return Result<void>::Failure(transport.Error());
    }

    transport_ = Move(transport.Value());
    if (auto built = transport_->Build({.shaper = shaper_,
                                        .commands = commands,
                                        .domain = AnimationGraphEditorCommandDomain,
                                        .kind = AnimationPreviewKind::Live,
                                        .control = WeakPtr<AnimationPreviewControl>(
                                            SharedPtr<AnimationPreviewControl>(SharedFromThis()))});
        !built) {
        return built;
    }

    panel_->SetShowMenu(commands, AnimationGraphEditorCommandDomain, AnimationPreviewKind::Live);
    return stack_->TryAddSlot(transport_->Element(), ui::Auto);
}

void AnimationGraphPreview::Release() noexcept {
    if (transport_) {
        transport_->Release();
    }

    if (panel_) {
        panel_->Release();
    }

    tree_.Stop();
    applying_.Reset();
    checker_ = nullptr;
    assets_ = nullptr;
    args_ = {};
}

SharedPtr<ui::Element> AnimationGraphPreview::Element() const noexcept {
    return SharedPtr<ui::Element>(stack_);
}

// --- 캐릭터의 진행 ---

Result<void> AnimationGraphPreview::Advance(SkeletalMeshComponent& mesh, double seconds) noexcept {
    const bool isRealtime = Preview()->Viewport()->View().IsRealtime();
    const double advance = clock_.Take(seconds, isRealtime);
    Result<void> played = Result<void>::Success();
    if (const SkinnedMeshShared* const shared = mesh.LoadedSkinnedMesh()) {
        played = Play(mesh, *shared);
    }

    // 넣지 못했어도 앞의 그래프는 이어진다.
    // 다른 캐릭터를 보이는 동안 진행하면(다른 창이 이 캐릭터를 본다) 이벤트의 글은 없다.
    Result<void> advanced =
        panel_->Advance(mesh, {.seconds = advance,
                               .shownSeconds = clock_.IsPlaying() && isRealtime ? seconds : 0.0,
                               .showsEvents = !IsFollowing()});
    ++advances_;
    See(mesh);
    return played ? Move(advanced) : Move(played);
}

AssetId AnimationGraphPreview::ChooseAsset() noexcept {
    if (!applying_) {
        return {};
    }

    if (!isReady_) {
        const AnimationGraphCheckState state = checker_->State();
        isReady_ = (state == AnimationGraphCheckState::Valid ||
                    state == AnimationGraphCheckState::Warnings) &&
                   applying_->WhyNoPreview() != UnshownEditsReason::NoFile &&
                   !applying_->IsPreviewUpdating();
    }

    return isReady_ ? applying_->ShownAsset() : AssetId{};
}

Result<void> AnimationGraphPreview::Play(SkeletalMeshComponent& mesh,
                                         const SkinnedMeshShared& shared) noexcept {
    if (shared.generation != judgedMesh_) {
        judgedMesh_ = shared.generation;
        // 메시마다 이름의 pool이 다를 수 있다.
        sentValues_.Reset();
        const bool isPostProcess = shared.postProcessGraph == args_.asset;
        if (isPostProcess != isPostProcess_) {
            isPostProcess_ = isPostProcess;
            put_ = {};
        }
    }

    const AssetId graph = ChooseAsset();
    if (!(graph == put_)) {
        if (auto put = Put(mesh, graph); !put) {
            return put;
        }
    }

    GiveValues(mesh);
    // 후처리로 보는데 넣은 것이 없으면 메시에 적힌 원래 그래프가 돌지 않게 끈다.
    mesh.SetPostProcessEnabled(isPostProcess_ ? !put_.IsNull() : isPostProcessShown_);
    return Result<void>::Success();
}

Result<void> AnimationGraphPreview::Put(SkeletalMeshComponent& mesh, AssetId graph) noexcept {
    const SoftObjectRef<AnimationGraph> none(allocator_);
    SoftObjectRef<AnimationGraph> played(allocator_);
    Result<void> put = played.TryAssign(graph, {});
    if (put) {
        put = isPostProcess_ ? mesh.SetAnimationGraph(none) : mesh.SetPostProcessGraph(none);
    }

    if (put) {
        put = isPostProcess_ ? mesh.SetPostProcessGraph(played) : mesh.SetAnimationGraph(played);
    }

    if (put) {
        put_ = graph;
        // 다른 그래프를 넣으면 컴포넌트가 준 값을 버린다.
        sentValues_.Reset();
    }

    return put;
}

void AnimationGraphPreview::GiveValues(SkeletalMeshComponent& mesh) noexcept {
    // 새 판은 로드한 때 이미 바뀌어 있다. 그 판의 첫 갱신 전에 이름을 맞춘다.
    if (const AnimationGraphShared* const graph =
            isPostProcess_ ? mesh.LoadedPostProcessGraph() : mesh.LoadedAnimationGraph()) {
        values_.NotePlayed(graph->programHash);
    }

    if (sentValues_ && *sentValues_ == values_.Revision()) {
        return;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다.
    sentValues_ = values_.Revision();
    NamePool* const documentNames = assets_->Packages().Registry().Names();
    NamePool* const meshNames = panel_->NamesOf(mesh);
    Array<AnimationGraphParameterValue> given(allocator_);
    Result<void> sent =
        documentNames != nullptr && meshNames != nullptr
            ? values_.Write(
                  {.from = *documentNames, .to = *meshNames, .isPostProcess = isPostProcess_},
                  given)
            : Result<void>::Failure(ErrorCode::NotReady);
    if (sent) {
        sent = mesh.DebugReplaceAnimationParameters(given.View());
    }

    if (!sent) {
        Log::Error(LogEditorAnimation,
                   "The preview parameters of the animation graph {Asset} could not be used "
                   "({Error})",
                   args_.asset, ErrorCodeName(sent.Error()));
    }
}

void AnimationGraphPreview::See(const SkeletalMeshComponent& mesh) noexcept {
    Played now;
    now.isMeshPending = mesh.IsMeshLoadPending();
    now.isMeshLoaded = mesh.LoadedSkinnedMesh() != nullptr;
    now.isPlaying = isPostProcess_ ? mesh.IsPostProcessPlaying() : mesh.IsAnimationGraphPlaying();
    const bool isPending =
        isPostProcess_ ? mesh.IsPostProcessLoadPending() : mesh.IsAnimationGraphLoadPending();
    now.isPlayFailed = !put_.IsNull() && now.isMeshLoaded && !isPending && !now.isPlaying;
    if (isPostProcess_) {
        const AnimationGraphShared* const graph = mesh.LoadedPostProcessGraph();
        now.hasWrongInputs = graph != nullptr && static_cast<bool>(graph->program) &&
                             graph->program->InputPoses().Size() != 1;
    }

    if (!(now == played_)) {
        played_ = now;
        isStale_ = true;
    }
}

// --- 따라 하기 ---

void AnimationGraphPreview::SetFollowing(bool isFollowing) noexcept {
    if (!panel_ || !panel_->HasScene() || isFollowing == IsFollowing()) {
        return;
    }

    if (auto changed = Preview()->SetFollowing(isFollowing); !changed) {
        Log::Error(LogEditorAnimation,
                   "The preview of the animation graph {Asset} could not change the character it "
                   "shows ({Error})",
                   args_.asset, ErrorCodeName(changed.Error()));
    }

    panel_->ClearEvents();
    // 안내 글과 재생 줄이 달라진다.
    isStale_ = true;
    RequestRedraw();
}

bool AnimationGraphPreview::IsFollowing() const noexcept {
    return Preview() != nullptr && Preview()->IsFollowing();
}

void AnimationGraphPreview::Follow(const SkeletalMeshComponent& from) noexcept {
    if (!IsFollowing()) {
        return;
    }

    ++advances_;
    const auto taken = Preview()->Follow(from);
    const ErrorCode error = taken ? ErrorCode::None : taken.Error();
    if (error != followError_ && error != ErrorCode::None) {
        Log::Warning(LogEditorAnimation,
                     "The preview of the animation graph {Asset} could not follow the debug target "
                     "({Error})",
                     args_.asset, ErrorCodeName(error));
    }

    followError_ = error;
}

// --- 화면 ---

void AnimationGraphPreview::Update() noexcept {
    if (Preview() == nullptr || !applying_) {
        return;
    }

    isStale_ = false;
    ReadTree();
    panel_->Update();
    ShowMessage();
    if (transport_) {
        transport_->Update();
    }
}

bool AnimationGraphPreview::NeedsUpdate() const noexcept {
    return Preview() != nullptr && applying_ && (isStale_ || NeedsTree() || panel_->NeedsUpdate());
}

void AnimationGraphPreview::ShowMessage() noexcept {
    // 장면이 없으면 viewport가 그 까닭을 보인다.
    if (!panel_->HasScene()) {
        return;
    }

    // 따라 하는 동안에는 이 창의 재생이 보이지 않으므로 그 안내도 없다.
    const AnimationGraphPreviewMessage message =
        IsFollowing() ? AnimationGraphPreviewMessage::None
                      : ChooseAnimationGraphPreviewMessage(
                            {.mesh = panel_->Meshes().State(),
                             .isMeshFailed = panel_->IsMeshFailed(),
                             .hasErrors = checker_->State() == AnimationGraphCheckState::Errors,
                             .isPlaying = played_.isPlaying,
                             .isPlayFailed = played_.isPlayFailed,
                             .hasWrongInputs = played_.hasWrongInputs,
                             .unshown = applying_->WhyNoPreview()});
    if (message == message_) {
        return;
    }

    message_ = message;
    panel_->ShowMessage(AnimationGraphPreviewMessageText(message), IsCenterMessage(message));
}

void AnimationGraphPreview::Notify(Text&& text, ErrorCode error) noexcept {
    args_.notify.ExecuteIfBound(Move(text), Text::FromValue(ErrorCodeName(error)));
}

void AnimationGraphPreview::RequestRedraw() noexcept {
    if (panel_) {
        panel_->RequestRedraw();
    }
}

void AnimationGraphPreview::KeepPlaying() noexcept {
    if (Preview() != nullptr) {
        Preview()->KeepPlaying();
    }
}

// --- 재생 ---

bool AnimationGraphPreview::CanPlay() const noexcept {
    return panel_ && panel_->HasScene() && !IsFollowing();
}

Text AnimationGraphPreview::WhyStill() const noexcept {
    return IsFollowing() ? Text(animation_graph_preview::FollowingText) : Text();
}

void AnimationGraphPreview::SetPlaying(bool isPlaying) noexcept {
    clock_.SetPlaying(isPlaying);
    RequestRedraw();
}

void AnimationGraphPreview::StepForward() noexcept {
    clock_.Step();
    RequestRedraw();
}

bool AnimationGraphPreview::CanRestart() const noexcept {
    return CanPlay() && played_.isPlaying;
}

void AnimationGraphPreview::Restart() noexcept {
    if (!CanRestart()) {
        return;
    }

    const SkeletalMeshGraphRole role =
        isPostProcess_ ? SkeletalMeshGraphRole::PostProcess : SkeletalMeshGraphRole::Main;
    Result<void> restarted = Preview()->Scene()->GetWorld().With<SkeletalMeshComponent>(
        Preview()->Character(),
        [role](SkeletalMeshComponent& mesh) noexcept { return mesh.DebugRestartAnimation(role); });
    if (restarted) {
        restarted = Preview()->ResetCharacter();
    }

    if (!restarted) {
        Log::Warning(LogEditorAnimation,
                     "The preview of the animation graph {Asset} could not be started again "
                     "({Error})",
                     args_.asset, ErrorCodeName(restarted.Error()));
        Notify(Text(animation_graph_preview::RestartFailedText), restarted.Error());
    }

    panel_->ClearEvents();
    RequestRedraw();
}

void AnimationGraphPreview::ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept {
    speed_.Choose(choice);
    // 고를 수 있는 빠르기는 모두 0보다 크다.
    (void)clock_.SetSpeed(speed_.Value());
    isStale_ = true;
}

Result<void> AnimationGraphPreview::SetCustomSpeed(double speed) noexcept {
    auto chosen = speed_.SetCustom(speed);
    if (chosen) {
        chosen = clock_.SetSpeed(speed_.Value());
        isStale_ = true;
    }

    return chosen;
}

bool AnimationGraphPreview::CanTogglePostProcess() const noexcept {
    return CanPlay() && !isPostProcess_;
}

void AnimationGraphPreview::ShowPostProcess(bool isShown) noexcept {
    isPostProcessShown_ = isShown;
    RequestRedraw();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
