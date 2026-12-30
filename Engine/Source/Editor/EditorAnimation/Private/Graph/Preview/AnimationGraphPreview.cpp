#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreview.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../../Preview/AnimationPreviewAsset.h"
#include "../../Preview/AnimationPreviewKind.h"
#include "../AnimationGraphApplying.h"
#include "../AnimationGraphChecker.h"
#include "AnimationGraphLayerIssue.h"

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
// 지운 에셋이라 이름을 모를 때의 이름이다.
constexpr TextLiteral MissingOuterText =
    Loc("AnimationGraphEditor.Preview.MissingOuter", "The graph chosen under Preview In");
constexpr TextLiteral OuterFailedText =
    Loc("AnimationGraphEditor.Preview.OuterFailed", "The preview settings could not be changed");
constexpr TextLiteral FollowingText =
    Loc("AnimationGraphEditor.Preview.Following",
        "The viewport shows the debug target. Choose Preview as the debug target to play the "
        "preview.");

} // namespace animation_graph_preview

AnimationGraphPreview::AnimationGraphPreview(Allocator& allocator) noexcept
    : allocator_(allocator), values_(allocator), layers_(allocator, values_), tree_(allocator),
      outer_(allocator), curves_(allocator), outerPath_(allocator) {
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
                                           .skeletons = args_.skeletons,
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
                                    .layers = &layers_,
                                    .asset = args_.asset,
                                    .object = args_.object});
        !started) {
        return started;
    }

    if (auto started = outer_.Start({.packages = &assets_->Packages(),
                                     .nodes = args_.nodes,
                                     .applied = editor.appliedEdits,
                                     .edits = editor.details.commands,
                                     .document = editor.details.document,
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
    outer_.Stop();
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
        GiveCurves(mesh, *shared);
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
    // 고른 바깥 그래프가 메시의 후처리보다 먼저다.
    const bool usesOuter = outer_.State() == AnimationGraphOuterState::Ready;
    const bool isPostProcess = !usesOuter && shared.postProcessGraph == args_.asset;
    if (shared.generation != judgedMesh_) {
        judgedMesh_ = shared.generation;
        // 메시마다 이름의 pool이 다를 수 있다.
        sentValues_.Reset();
        if (isPostProcess) {
            // 컴포넌트가 후처리 그래프에 고른 것을 버린다.
            layers_.Forget();
        }
    }

    if (auto moved = MoveTo(mesh, isPostProcess, usesOuter ? outer_.Layer() : Name{}); !moved) {
        return moved;
    }

    const AssetId graph = usesOuter ? outer_.Graph() : ChooseAsset();
    if (mustPut_ || !(graph == put_)) {
        if (auto put = Put(mesh, graph); !put) {
            return put;
        }
    }

    GiveLayers(mesh);
    GiveValues(mesh);
    // 후처리로 보는데 넣은 것이 없으면 메시에 적힌 원래 그래프가 돌지 않게 끈다.
    mesh.SetPostProcessEnabled(isPostProcess_ ? !put_.IsNull() : isPostProcessShown_);
    return Result<void>::Success();
}

Result<void> AnimationGraphPreview::MoveTo(SkeletalMeshComponent& mesh, bool isPostProcess,
                                           Name layer) noexcept {
    if (isPostProcess == isPostProcess_ && layer == outerLayer_) {
        return Result<void>::Success();
    }

    NamePool* const documentNames = assets_->Packages().Registry().Names();
    NamePool* const meshNames = panel_->NamesOf(mesh);
    if (documentNames == nullptr || meshNames == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String path(allocator_);
    if (!layer.IsNone()) {
        const auto text = documentNames->Acquire(layer);
        Result<void> written =
            text ? path.TryAssign(text.Value().View()) : Result<void>::Failure(text.Error());
        if (!written) {
            return written;
        }
    }

    if (UsesOuter() && !layer.IsNone()) {
        // 같은 바깥 그래프의 다른 Layer일 수 있다. 앞의 자리 안쪽에 준 레이어를 거둔다.
        const auto place = PlaceIn(*meshNames);
        const Result<void> withdrawn =
            place ? layers_.Withdraw(
                        mesh, {.from = *documentNames, .to = *meshNames, .outer = place.Value()})
                  : Result<void>::Failure(place.Error());
        if (!withdrawn) {
            NoteLayerError(withdrawn.Error());
        }
    } else {
        // 주 그래프나 역할이 바뀐다. 다시 넣는다.
        put_ = {};
        mustPut_ = true;
    }

    isPostProcess_ = isPostProcess;
    outerLayer_ = layer;
    outerPath_ = Move(path);
    sentValues_.Reset();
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
        mustPut_ = false;
        // 다른 그래프를 넣으면 컴포넌트가 준 값과 고른 레이어를 버린다.
        sentValues_.Reset();
        layers_.Forget();
        if (outer_.Current() != nullptr) {
            outer_.Current()->layers.Forget();
        }
    }

    return put;
}

bool AnimationGraphPreview::GivesOwnValues(const SkeletalMeshComponent& mesh) const noexcept {
    const AnimationGraphPreviewOuter::Content* const outer = PlayedOuter();
    if (outer == nullptr || PlayedProgram(mesh)) {
        return true;
    }

    // 로드를 기다리는 동안에도 준다. 첫 갱신이 값을 본다. 끼우지 않았거나 거절됐으면 그 자리의
    // 다른 그래프에 이름이 같은 파라미터가 있을 수 있다.
    return outer->layers.HasInserted() && OuterIssue() == nullptr;
}

void AnimationGraphPreview::GiveValues(SkeletalMeshComponent& mesh) noexcept {
    const AnimationGraphPreviewOuter::Content* const outer = PlayedOuter();
    const SentValues now{.own = values_.Revision(),
                         .outer = outer != nullptr ? outer->values.Revision() : 0,
                         .hasOwn = GivesOwnValues(mesh)};
    if (sentValues_ && *sentValues_ == now) {
        return;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다.
    sentValues_ = now;
    NamePool* const documentNames = assets_->Packages().Registry().Names();
    NamePool* const meshNames = panel_->NamesOf(mesh);
    const auto place =
        meshNames != nullptr ? PlaceIn(*meshNames) : Result<Name>::Failure(ErrorCode::NotReady);
    Array<AnimationGraphParameterValue> given(allocator_);
    Array<AnimationGraphParameterValue> own(allocator_);
    Result<void> sent = documentNames != nullptr && place
                            ? Result<void>::Success()
                            : Result<void>::Failure(!place ? place.Error() : ErrorCode::NotReady);
    if (sent && outer != nullptr) {
        sent = outer->values.Write({.from = *documentNames, .to = *meshNames}, given);
    }

    if (sent && now.hasOwn) {
        sent =
            values_.Write({.from = *documentNames, .to = *meshNames, .outer = place.Value()}, own);
        sent = sent ? given.TryAppend(Move(own)) : Move(sent);
    }

    // 목록 전체를 바꾸는 일이라 둘을 함께 준다.
    if (sent) {
        const Array<AnimationGraphParameterValue>& list = given;
        sent = mesh.DebugReplaceAnimationParameters(list.View());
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
    now.isRunning = isPostProcess_ ? mesh.IsPostProcessPlaying() : mesh.IsAnimationGraphPlaying();
    now.isPlaying = now.isRunning && (!UsesOuter() || PlayedProgram(mesh));
    const bool isPending =
        isPostProcess_ ? mesh.IsPostProcessLoadPending() : mesh.IsAnimationGraphLoadPending();
    now.isPlayFailed = !put_.IsNull() && now.isMeshLoaded && !isPending && !now.isRunning;
    if (isPostProcess_) {
        const AnimationGraphShared* const graph = mesh.LoadedPostProcessGraph();
        now.hasWrongInputs = graph != nullptr && static_cast<bool>(graph->program) &&
                             graph->program->InputPoses().Size() != 1;
    }

    if (!(now == played_)) {
        played_ = now;
        isStale_ = true;
    }

    SeeLayers(mesh);
}

// --- 바깥 그래프 ---

void AnimationGraphPreview::ReadOuter() noexcept {
    if (!outer_.NeedsRead()) {
        return;
    }

    const uint64 before = outer_.Revision();
    outer_.Read();
    if (outer_.Revision() != before || !outer_.Graph().IsNull()) {
        RequestRedraw();
    }
}

void AnimationGraphPreview::ReportOuterChange(const Result<void>& chosen) noexcept {
    if (!chosen) {
        Notify(Text(animation_graph_preview::OuterFailedText), chosen.Error());
    }

    isStale_ = true;
    RequestRedraw();
}

void AnimationGraphPreview::ChooseOuterGraph(AssetId graph) noexcept {
    ReportOuterChange(outer_.ChooseGraph(graph));
}

void AnimationGraphPreview::ChooseOuterLayer(Name layer) noexcept {
    ReportOuterChange(outer_.ChooseLayer(layer));
}

const AnimationGraphPreviewOuter::Content* AnimationGraphPreview::ShownOuter() const noexcept {
    return outer_.State() == AnimationGraphOuterState::Ready && !IsFollowing() ? outer_.Current()
                                                                               : nullptr;
}

AnimationGraphPreviewOuter::Content* AnimationGraphPreview::PlayedOuter() const noexcept {
    return UsesOuter() ? outer_.Current() : nullptr;
}

const AnimationGraphLayerIssue* AnimationGraphPreview::OuterIssue() const noexcept {
    const AnimationGraphPreviewOuter::Content* const outer = PlayedOuter();
    return outer != nullptr && outer_.LayerGroup() != 0
               ? outer->layers.FindIssue(outer->tree.Groups()[outer_.LayerGroup()].place)
               : nullptr;
}

Text AnimationGraphPreview::NameText(Name name) const noexcept {
    return assets_ != nullptr ? ReadNameText(assets_->Packages(), name) : Text();
}

Result<void> AnimationGraphPreview::ReadName(AssetId asset, String& out) const noexcept {
    return assets_ != nullptr ? ReadAssetName(assets_->Packages(), asset, out, allocator_)
                              : Result<void>::Failure(ErrorCode::NotReady);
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
    ReadOuter();
    panel_->Update();
    ShowMessage();
    ReportLayers();
    if (transport_) {
        transport_->Update();
    }
}

bool AnimationGraphPreview::NeedsUpdate() const noexcept {
    return Preview() != nullptr && applying_ &&
           (isStale_ || NeedsTree() || outer_.NeedsRead() || panel_->NeedsUpdate());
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
                             .unshown = applying_->WhyNoPreview(),
                             .outer = outer_.State(),
                             .isOuterRejected = OuterIssue() != nullptr});
    if (message == message_ && !NamesOuterGraph(message)) {
        return;
    }

    message_ = message;
    AnimationGraphOuterNames names;
    if (NamesOuterGraph(message)) {
        EditorPackageSet& packages = assets_->Packages();
        String graph(allocator_);
        names.graph = ReadName(outer_.Graph(), graph)
                          ? Text::FromValue(graph.View())
                          : Text(animation_graph_preview::MissingOuterText);
        names.layer = NameText(outer_.Layer());
        if (message == AnimationGraphPreviewMessage::OuterRejected) {
            // 끼운 것은 미리 보기 사본이다. 이름은 이 그래프의 것이다.
            AnimationGraphLayerIssue issue = *OuterIssue();
            issue.graph = args_.asset;
            names.reason = AnimationGraphLayerIssueText(packages, issue, allocator_);
        }
    }

    panel_->ShowMessage(AnimationGraphPreviewMessageText(message, names), IsCenterMessage(message));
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
    return CanPlay() && played_.isRunning;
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
