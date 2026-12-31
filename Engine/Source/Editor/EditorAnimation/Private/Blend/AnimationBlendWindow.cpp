#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendWindow.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationRelatedAssets.h"
#include "AnimationBlendDetails.h"
#include "AnimationBlendDropTarget.h"
#include "AnimationBlendGrid.h"
#include "AnimationBlendGridCommands.h"
#include "AnimationBlendIssueTexts.h"
#include "AnimationBlendSampleCells.h"
#include "Preview/AnimationBlendPreview.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace animation_blend_window {

// 양옆 기둥의 몫과 가운데 기둥에서 격자 화면의 몫이다(10.11.5절).
constexpr float SideShare = 0.2f;
constexpr float GridShare = 0.4f;
// 까닭을 읽을 만큼 알림을 둔다(초).
constexpr float NoticeSeconds = 5.0f;
constexpr TextLiteral ViewportText = Loc("AnimationBlendEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral GridText = Loc("AnimationBlendEditor.Tab.Grid", "Blend Grid");
constexpr TextLiteral DetailsText = Loc("AnimationBlendEditor.Tab.Details", "Asset Details");
constexpr TextLiteral ClipsText = Loc("AnimationBlendEditor.Tab.AssetBrowser", "Asset Browser");

constexpr TextLiteral ReadyText =
    Loc("AnimationBlendEditor.Status.Ready", "Ready",
        {.note = "Tool bar status of an animation blend that has no issues."});
constexpr TextLiteral ReadyToolTip =
    Loc("AnimationBlendEditor.Status.ReadyToolTip", "The blend can be played.");
constexpr TextLiteral EmptyText =
    Loc("AnimationBlendEditor.Status.Empty", "Empty",
        {.note = "Tool bar status of an animation blend that has no samples."});
constexpr TextLiteral EmptyToolTip =
    Loc("AnimationBlendEditor.Status.EmptyToolTip", "Place a sample to play the blend.");
constexpr TextLiteral IssuesText =
    Loc("AnimationBlendEditor.Status.Issues", "{Count, plural, one {# Issue} other {# Issues}}");
constexpr TextLiteral IssuesToolTip =
    Loc("AnimationBlendEditor.Status.IssuesToolTip",
        "The blend cannot be played yet. Click to see the issues.");
constexpr TextLiteral NotPlayableText =
    Loc("AnimationBlendEditor.Save.NotPlayable", "The blend cannot be played yet");

constexpr TextLiteral OpenClipFailedText =
    Loc("AnimationBlendEditor.Clip.OpenFailed", "The animation clip could not be opened");
constexpr TextLiteral NoClipEditorText =
    Loc("AnimationBlendEditor.Clip.NoEditor", "Animation clips have no editor.");
constexpr TextLiteral BrowseClipFailedText =
    Loc("AnimationBlendEditor.Clip.BrowseFailed",
        "The animation clip could not be shown in the Asset Browser");
constexpr TextLiteral EditFailedText =
    Loc("AnimationBlendEditor.Edit.NotChanged", "The animation blend was not changed");

// 단추 하나로 보이는 상태다.
struct StatusLook {
    TextLiteral toolTip;
    ui::VectorImageKey icon;
    ui::ThemeSlot color;
};

StatusLook LookOf(AnimationBlendState state) noexcept {
    switch (state) {
    case AnimationBlendState::Ready:
        return {ReadyToolTip, ui::icons::Success, ui::ThemeSlot::Success};
    case AnimationBlendState::Empty:
        break;
    case AnimationBlendState::HasIssues:
        return {IssuesToolTip, ui::icons::Error, ui::ThemeSlot::Error};
    }

    return {EmptyToolTip, ui::icons::Warning, ui::ThemeSlot::Foreground};
}

Text LabelOf(const AnimationBlendStatus& status) noexcept {
    switch (status.state) {
    case AnimationBlendState::Ready:
        return Text(ReadyText);
    case AnimationBlendState::Empty:
        break;
    case AnimationBlendState::HasIssues:
        return Text::Format(IssuesText, {{"Count", static_cast<int64>(status.issues)}});
    }

    return Text(EmptyText);
}

} // namespace animation_blend_window

AnimationBlendWindow::AnimationBlendWindow(Allocator& allocator) noexcept
    : allocator_(allocator), edits_(allocator), measurements_(allocator), cells_(allocator) {
}

AnimationBlendWindow::~AnimationBlendWindow() noexcept {
    Release();
}

Result<void> AnimationBlendWindow::Build(const AnimationBlendWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr ||
        args.editor->details.document == nullptr || args.editor->details.assets == nullptr ||
        args.editor->details.object.IsNull() || !args.editor->details.shaper ||
        args.editor->bindings == nullptr || !args.commandSet) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetDetailsArgs& details = args.editor->details;
    shaper_ = details.shaper;
    window_ = args.editor->window;
    browsing_ = details.browsing;
    kinds_ = details.kinds;
    session_ = details.assets;
    blend_ = details.object;
    const auto asset = AssetOfObject(session_->Packages(), blend_);
    if (!asset) {
        Release();
        return Result<void>::Failure(asset.Error());
    }

    asset_ = asset.Value();
    Result<void> built = BuildGrid(args);
    if (built) {
        built = BuildPreview(args);
    }

    if (built) {
        AssetDetailsArgs shown;
        shown.allocator = details.allocator;
        shown.document = details.document;
        shown.commands = details.commands;
        shown.object = details.object;
        shown.assets = details.assets;
        shown.browsing = details.browsing;
        shown.kinds = details.kinds;
        shown.thumbnails = details.thumbnails;
        shown.shaper = details.shaper;
        shown.instanceLayouts = layout_->Layouts();
        auto made = args.extensions->MakeAssetDetails(shown);
        if (made) {
            details_ = Move(made.Value());
            built = BuildClips();
            if (built) {
                built = BuildDocks(args);
            }
        } else {
            built = Result<void>::Failure(made.Error());
        }
    }

    if (built) {
        auto related = MakeAnimationRelatedAssets(allocator_, *args.editor, args.relatedAssets,
                                                  preview_->Panel());
        if (related) {
            relatedAssets_ = Move(related.Value());
        } else {
            built = Result<void>::Failure(related.Error());
        }
    }

    if (!built) {
        Release();
    }

    return built;
}

Result<void> AnimationBlendWindow::BuildGrid(const AnimationBlendWindowArgs& args) noexcept {
    using namespace animation_blend_window;
    const AssetDetailsArgs& details = args.editor->details;
    EditorPackageSet& packages = session_->Packages();
    const auto failed = [this](const Text& reason) noexcept {
        Notify(Text(EditFailedText), reason, true);
    };
    const auto noticed = [this](const Text& reason) noexcept { Notify(reason, {}, true); };
    if (auto started =
            edits_.Start({.document = details.document,
                          .packages = &packages,
                          .blend = blend_,
                          .onFailed = AnimationBlendEdits::FailedHandler::CreateLambda(failed)});
        !started) {
        return started;
    }

    measurements_.Start(packages, blend_);
    if (auto made = BuildDetails(); !made) {
        return made;
    }

    auto grid = SharedPtr<AnimationBlendGrid>::TryMake(allocator_, allocator_, shaper_);
    auto commands = SharedPtr<AnimationBlendGridCommands>::TryMake(allocator_, allocator_);
    auto drops = SharedPtr<AnimationBlendDropTarget>::TryMake(allocator_, allocator_);
    if (!grid || !commands || !drops) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto ready = grid.Value()->Initialize({.source = &edits_, .platform = args.platform});
        !ready) {
        return ready;
    }

    grid_ = Move(grid.Value());
    grid_->SetOnMoveRefused(
        AnimationBlendGridFields::RefusedHandler::CreateLambda([this](ErrorCode error) noexcept {
            Notify(Text(EditFailedText), AnimationBlendEditErrorText(error), true);
        }));

    using AssetHandler = AnimationBlendGridCommands::AssetHandler;
    commands_ = Move(commands.Value());
    if (auto started = commands_->Start(
            {.grid = grid_,
             .edits = &edits_,
             .shell = args.editor->preview.commands,
             .platform = args.platform,
             .shaper = shaper_,
             .openAsset =
                 AssetHandler::CreateLambda([this](AssetId clip) noexcept { OpenClip(clip); }),
             .browseAsset =
                 AssetHandler::CreateLambda([this](AssetId clip) noexcept { BrowseClip(clip); }),
             .samples = samples_,
             .rowUi = {.shaper = shaper_,
                       .platform = args.platform,
                       .fontSize = ui::SmallFontSize,
                       .assets = {.assets = details.assets,
                                  .browsing = details.browsing,
                                  .kinds = details.kinds,
                                  .thumbnails = details.thumbnails}},
             .onNotice = Delegate<void(const Text&)>::CreateLambda(noticed)});
        !started) {
        return started;
    }

    drops_ = Move(drops.Value());
    return drops_->Start(
        {.edits = &edits_,
         .measurements = &measurements_,
         .packages = &packages,
         .view = SharedPtr<AnimationBlendGridView>(grid_, &grid_->View()),
         .onNotice = AnimationBlendDropTarget::NoticeHandler::CreateLambda(noticed)});
}

Result<void> AnimationBlendWindow::BuildDetails() noexcept {
    using namespace animation_blend_window;
    auto samples = SharedPtr<AnimationBlendSampleCells>::TryMake(allocator_, allocator_);
    auto layout = SharedPtr<AnimationBlendDetails>::TryMake(allocator_, allocator_);
    if (!samples || !layout) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    analyzer_.Start({.edits = &edits_,
                     .measurements = &measurements_,
                     .onNotice = Delegate<void(const Text&)>::CreateLambda(
                         [this](const Text& reason) noexcept { Notify(reason, {}, true); })});
    samples_ = Move(samples.Value());
    samples_->Start(
        {.edits = &edits_,
         .analyzer = &analyzer_,
         .cells = &cells_,
         .onRefused = Delegate<void(ErrorCode)>::CreateLambda([this](ErrorCode error) noexcept {
             Notify(Text(EditFailedText), AnimationBlendEditErrorText(error), true);
         }),
         .onAdded = Delegate<void(uint32)>::CreateLambda(
             [this](uint32 sample) noexcept { SelectSample(sample); })});
    layout_ = Move(layout.Value());
    layout_->Start({.edits = &edits_,
                    .analyzer = &analyzer_,
                    .cells = &cells_,
                    .samples = samples_,
                    .selected = Delegate<Optional<uint32>()>::CreateLambda(
                        [this]() noexcept -> Optional<uint32> {
                            return grid_ ? grid_->View().Selected() : Optional<uint32>();
                        }),
                    .select = Delegate<void(uint32)>::CreateLambda(
                        [this](uint32 sample) noexcept { SelectSample(sample); })});
    return Result<void>::Success();
}

Result<void> AnimationBlendWindow::BuildClips() noexcept {
    if (browsing_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TypeId types[] = {ObjectTypeIdOf<AnimationClip>()};
    listedIndex_ = session_->Revision();
    listedAdditive_ = edits_.FindAdditiveType({});
    // 탭의 내용은 창보다 오래 남을 수 있다.
    const SharedPtr<AnimationBlendWindow> self = SharedFromThis();
    auto made = browsing_->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateWeakLambda(
             self, [this](AssetId clip) noexcept { return edits_.CouldUse(clip, {}); }),
         .view = AssetPickerViewMode::List,
         .focusSearch = false,
         .allowDragging = true,
         .refresh = &refreshClips_,
         .onConfirmed = AssetPickerCallback::CreateWeakLambda(
             self, [this](Span<const AssetId> clips) noexcept {
                 for (const AssetId& clip : clips) {
                     OpenClip(clip);
                 }
             })});
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    clips_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> AnimationBlendWindow::BuildDocks(const AnimationBlendWindowArgs& args) noexcept {
    auto made = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::DockManager& area = *made.Value();
    area.SetTextShaper(shaper_);
    Result<void> ready = RegisterTabs(area);
    if (ready) {
        ready = BuildSkeletonTree(args, area);
    }

    if (ready) {
        ready = PlaceTabs(area);
    }

    if (ready) {
        ready = BuildPreviewScene(args, area);
    }

    if (ready) {
        docks_ = Move(made.Value());
        ConnectPreviewScene();
    }

    return ready;
}

Result<void> AnimationBlendWindow::RegisterTabs(ui::DockManager& area) noexcept {
    using namespace animation_blend_window;
    auto content = MakeGridContent();
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto grid = ui::MakeDockTabSpawner(allocator_, shaper_, GridText, content.Value());
    auto viewport = ui::MakeDockTabSpawner(allocator_, shaper_, ViewportText, preview_->Viewport());
    auto details =
        ui::MakeDockTabSpawner(allocator_, shaper_, DetailsText, details_.element, details_.lease);
    auto clips = ui::MakeDockTabSpawner(allocator_, shaper_, ClipsText, clips_);
    if (!grid || !viewport || !details || !clips) {
        return Result<void>::Failure(!grid       ? grid.Error()
                                     : !viewport ? viewport.Error()
                                     : !details  ? details.Error()
                                                 : clips.Error());
    }

    Result<void> ready = area.RegisterSpawner(AnimationBlendGridTab, Text(GridText), {},
                                              ui::DockRole::Panel, true, true, Move(grid.Value()));
    if (ready) {
        ready = area.RegisterSpawner(AnimationBlendViewportTab, Text(ViewportText), {},
                                     ui::DockRole::Panel, true, true, Move(viewport.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(AnimationBlendViewportTab, panel_icons::Viewport);
    }

    if (ready) {
        ready = area.RegisterSpawner(AnimationBlendDetailsTab, Text(DetailsText), {},
                                     ui::DockRole::Panel, true, true, Move(details.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(AnimationBlendDetailsTab, panel_icons::Details);
    }

    if (ready) {
        ready = area.RegisterSpawner(AnimationBlendAssetBrowserTab, Text(ClipsText), {},
                                     ui::DockRole::Panel, true, true, Move(clips.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(AnimationBlendAssetBrowserTab, ui::icons::BrowseContent);
    }

    return ready;
}

Result<void> AnimationBlendWindow::PlaceTabs(ui::DockManager& area) noexcept {
    using namespace animation_blend_window;
    Result<void> ready = area.OpenTab(AnimationBlendViewportTab);
    if (ready) {
        ready = area.Dock(AnimationBlendGridTab, AnimationBlendViewportTab, ui::DockSide::Bottom,
                          GridShare);
    }

    if (ready) {
        // 비율은 창 전체의 것이다. 그다음에 붙는 왼쪽 기둥이 줄이는 만큼 미리 키운다.
        ready = area.DockAtEdge(AnimationBlendAssetBrowserTab, ui::DockSide::Right,
                                SideShare / (1.0f - SideShare));
    }

    if (ready) {
        ready = area.DockAtEdge(AnimationBlendSkeletonTreeTab, ui::DockSide::Left, SideShare);
    }

    if (ready) {
        // 나중에 넣은 Details가 앞에 온다.
        ready = area.Dock(AnimationBlendDetailsTab, AnimationBlendSkeletonTreeTab,
                          ui::DockSide::Center);
    }

    if (ready) {
        ready = area.SetHideTabWell(AnimationBlendViewportTab, true);
    }

    return ready ? area.SetHideTabWell(AnimationBlendGridTab, true) : Move(ready);
}

void AnimationBlendWindow::Release() noexcept {
    if (isReleased_) {
        return;
    }

    isReleased_ = true;
    if (const SharedPtr<RelatedAssetBar> related = Move(relatedAssets_)) {
        related->Release();
    }

    watch_.Reset();
    // World와 적용한 상태를 문서보다 먼저 놓는다.
    ReleasePreview();
    // edits_를 쓰는 것부터 놓는다.
    if (commands_) {
        commands_->Release();
    }

    if (drops_) {
        drops_->Stop();
    }

    // 칸이 끌던 묶음을 닫고 edits_를 놓는다.
    if (samples_) {
        samples_->Release();
    }

    if (layout_) {
        layout_->Release();
    }

    cells_.Clear();
    analyzer_.Release();
    refreshClips_.Unbind();
    clips_.Reset();
    if (grid_) {
        grid_->SetOnMoveRefused({});
        grid_->SetSource(nullptr);
    }

    measurements_.Release();
    edits_.Release();
    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    window_ = nullptr;
    browsing_ = nullptr;
    kinds_ = nullptr;
    session_ = nullptr;
}

AnimationBlendStatus AnimationBlendWindow::Status() noexcept {
    (void)edits_.Revision();
    return SummarizeAnimationBlend(edits_.Issues(), edits_.Samples().Size());
}

Result<void> AnimationBlendWindow::FillToolBar(ui::ToolBarBuilder& bar) noexcept {
    using namespace animation_blend_window;
    if (isReleased_) {
        return Result<void>::Success();
    }

    StartWatching();
    shown_ = Status();
    watched_ = edits_.Revision();
    const StatusLook look = LookOf(shown_.state);
    // 툴바 그림은 한 색이다. 같은 그림을 상태의 색으로 겹친다.
    bar.SetNextBlockOverlay(look.icon, ui::ColorRef::FromTheme(look.color));
    // 툴바가 창 내용보다 오래 남을 수 있다.
    bar.AddComboButton(
        LabelOf(shown_), look.icon,
        ui::MenuFill::CreateLambda([weak = WeakPtr<AnimationBlendWindow>(SharedFromThis())](
                                       ui::MenuBuilder& menu) noexcept {
            const SharedPtr<AnimationBlendWindow> self = weak.Lock();
            return self ? self->FillStatusMenu(menu) : Result<void>::Success();
        }),
        Text(look.toolTip));
    return Result<void>::Success();
}

Result<void> AnimationBlendWindow::FillStatusMenu(ui::MenuBuilder& menu) noexcept {
    using namespace animation_blend_window;
    if (isReleased_) {
        return Result<void>::Success();
    }

    const AnimationBlendStatus status = Status();
    const StatusLook look = LookOf(status.state);
    if (status.state != AnimationBlendState::HasIssues) {
        menu.AddEntry(Text(look.toolTip), {.icon = look.icon});
        return Result<void>::Success();
    }

    for (const AnimationBlendDiagnostic& issue : edits_.Issues()) {
        const Optional<uint32> sample = edits_.IssueSample(issue);
        menu.AddEntry(
            AnimationBlendIssueText(issue),
            {.execute = Delegate<void()>::CreateLambda(
                 [weak = WeakPtr<AnimationBlendWindow>(SharedFromThis()), sample]() noexcept {
                     if (const SharedPtr<AnimationBlendWindow> self = weak.Lock()) {
                         self->ShowIssue(sample);
                     }
                 }),
             .icon = look.icon});
    }

    return Result<void>::Success();
}

void AnimationBlendWindow::ShowIssue(const Optional<uint32>& sample) noexcept {
    if (isReleased_) {
        return;
    }

    const StringView tab = sample ? AnimationBlendGridTab : AnimationBlendDetailsTab;
    if (auto shown = docks_->InvokeTab(tab); !shown) {
        Log::Warning(LogEditorAnimation, "The tab {Tab} could not be shown ({Error})", tab,
                     ErrorCodeName(shown.Error()));
    }

    if (sample) {
        SelectSample(*sample);
    }
}

void AnimationBlendWindow::SelectSample(uint32 sample) noexcept {
    if (isReleased_ || !grid_) {
        return;
    }

    // 화면이 새 표본을 읽은 뒤에 고른다.
    grid_->View().Refresh();
    grid_->View().Select(sample);
}

void AnimationBlendWindow::StartWatching() noexcept {
    ui::Application* const app = !watch_ && docks_ ? ui::Application::Find(*docks_) : nullptr;
    if (app == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(
        docks_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Watch(); }));
    if (!timer) {
        Log::Warning(LogEditorAnimation, "The blend editor cannot follow its issues ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    watch_ = Move(timer.Value());
}

void AnimationBlendWindow::Watch() noexcept {
    const uint64 revision = edits_.Revision();
    UpdatePreview();
    if (const Optional<uint32>& selected = grid_->View().Selected();
        revision != followed_ || !(selected == followedSample_)) {
        followed_ = revision;
        followedSample_ = selected;
        cells_.Refresh();
        layout_->Refresh();
    }

    if (const Optional<AdditiveType> additive = edits_.FindAdditiveType({});
        session_->Revision() != listedIndex_ || !(additive == listedAdditive_)) {
        listedIndex_ = session_->Revision();
        listedAdditive_ = additive;
        refreshClips_.ExecuteIfBound();
    }

    if (revision == watched_) {
        return;
    }

    watched_ = revision;

    if (Status() != shown_ && window_ != nullptr) {
        window_->RequestToolBarRebuild();
    }
}

Result<void> AnimationBlendWindow::AskBeforeSave(AssetEditorCloseReply&& reply) noexcept {
    using namespace animation_blend_window;
    if (isReleased_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (Status().state != AnimationBlendState::Ready) {
        const Span<const AnimationBlendDiagnostic> issues = edits_.Issues();
        Notify(Text(NotPlayableText),
               issues.IsEmpty() ? Text(EmptyToolTip) : AnimationBlendIssueText(issues[0]), false);
    }

    reply.ExecuteIfBound(true);
    return Result<void>::Success();
}

void AnimationBlendWindow::OpenClip(AssetId clip) noexcept {
    using namespace animation_blend_window;
    const TypeId type = ObjectTypeIdOf<AnimationClip>();
    if (kinds_ != nullptr && kinds_->CanOpen(type)) {
        // 실패는 여는 쪽이 알린다(AssetOpener).
        (void)kinds_->Open(type, clip);
        return;
    }

    Log::Warning(LogEditorAnimation, "Nothing can open the animation clip {Clip}", clip);
    Notify(Text(OpenClipFailedText), Text(NoClipEditorText), true);
}

void AnimationBlendWindow::BrowseClip(AssetId clip) noexcept {
    using namespace animation_blend_window;
    const auto shown = browsing_ != nullptr ? browsing_->ShowAsset(clip)
                                            : Result<void>::Failure(ErrorCode::NotReady);
    if (!shown) {
        Log::Warning(LogEditorAnimation, "The animation clip {Clip} could not be shown ({Error})",
                     clip, ErrorCodeName(shown.Error()));
        Notify(Text(BrowseClipFailedText), Text::FromValue(ErrorCodeName(shown.Error())), true);
    }
}

void AnimationBlendWindow::Notify(const Text& title, const Text& detail, bool isFailure) noexcept {
    if (window_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = title.Clone();
    info.subText = detail.Clone();
    info.expireDuration = animation_blend_window::NoticeSeconds;
    info.defaultState =
        isFailure ? ui::NotificationCompletionState::Fail : ui::NotificationCompletionState::None;
    window_->Notify(Move(info), false);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
