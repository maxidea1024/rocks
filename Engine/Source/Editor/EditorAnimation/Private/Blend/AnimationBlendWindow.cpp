#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendWindow.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendDropTarget.h"
#include "AnimationBlendGrid.h"
#include "AnimationBlendGridCommands.h"
#include "AnimationBlendIssueTexts.h"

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
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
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

// Asset Details 탭의 몫이다(10.2절).
constexpr float DetailsShare = 0.25f;
// 까닭을 읽을 만큼 알림을 둔다(초).
constexpr float NoticeSeconds = 5.0f;
constexpr TextLiteral GridText = Loc("AnimationBlendEditor.Tab.Grid", "Blend Grid");
constexpr TextLiteral DetailsText = Loc("AnimationBlendEditor.Tab.Details", "Asset Details");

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

// 축마다 범위의 가운데다. UE도 미리 보기 점을 여기서 시작한다.
Optional<Vec2d> CenterOf(Span<const AnimationBlendAxis> axes) noexcept {
    const auto center = [axes](usize axis) noexcept {
        return axis < axes.Size() ? 0.5 * (static_cast<double>(axes[axis].min) +
                                           static_cast<double>(axes[axis].max))
                                  : 0.0;
    };
    return axes.IsEmpty() ? Optional<Vec2d>() : Optional<Vec2d>(Vec2d{center(0), center(1)});
}

} // namespace animation_blend_window

AnimationBlendWindow::AnimationBlendWindow(Allocator& allocator) noexcept
    : allocator_(allocator), edits_(allocator), measurements_(allocator) {
}

AnimationBlendWindow::~AnimationBlendWindow() noexcept {
    Release();
}

Result<void> AnimationBlendWindow::Build(const AnimationBlendWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr ||
        args.editor->details.document == nullptr || args.editor->details.assets == nullptr ||
        args.editor->details.object.IsNull() || !args.editor->details.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetDetailsArgs& details = args.editor->details;
    shaper_ = details.shaper;
    window_ = args.editor->window;
    browsing_ = details.browsing;
    kinds_ = details.kinds;
    session_ = details.assets;
    blend_ = details.object;
    Result<void> built = BuildGrid(args);
    if (built) {
        auto made = args.extensions->MakeAssetDetails(details);
        if (made) {
            details_ = Move(made.Value());
            built = BuildDocks();
        } else {
            built = Result<void>::Failure(made.Error());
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
    grid_->View().SetPreview(CenterOf(edits_.Axes()), {});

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

Result<void> AnimationBlendWindow::BuildDocks() noexcept {
    using namespace animation_blend_window;
    auto made = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::DockManager& area = *made.Value();
    area.SetTextShaper(shaper_);
    auto grid =
        ui::MakeDockTabSpawner(allocator_, shaper_, GridText, SharedPtr<ui::Element>(grid_));
    auto details =
        ui::MakeDockTabSpawner(allocator_, shaper_, DetailsText, details_.element, details_.lease);
    if (!grid || !details) {
        return Result<void>::Failure(!grid ? grid.Error() : details.Error());
    }

    Result<void> ready = area.RegisterSpawner(AnimationBlendGridTab, Text(GridText), {},
                                              ui::DockRole::Panel, true, true, Move(grid.Value()));
    if (ready) {
        ready = area.RegisterSpawner(AnimationBlendDetailsTab, Text(DetailsText), {},
                                     ui::DockRole::Panel, true, true, Move(details.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(AnimationBlendDetailsTab, panel_icons::Details);
    }

    // 격자 화면이 남은 자리를 쓰고(탭 줄 숨김) Asset Details가 왼쪽 기둥이다.
    if (ready) {
        ready = area.OpenTab(AnimationBlendGridTab);
    }

    if (ready) {
        ready = area.DockAtEdge(AnimationBlendDetailsTab, ui::DockSide::Left, DetailsShare);
    }

    if (ready) {
        ready = area.SetHideTabWell(AnimationBlendGridTab, true);
    }

    if (ready) {
        docks_ = Move(made.Value());
    }

    return ready;
}

void AnimationBlendWindow::Release() noexcept {
    if (isReleased_) {
        return;
    }

    isReleased_ = true;
    watch_.Reset();
    // edits_를 쓰는 것부터 놓는다.
    if (commands_) {
        commands_->Release();
    }

    if (drops_) {
        drops_->Stop();
    }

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
        grid_->View().Refresh();
        grid_->View().Select(sample);
    }
}

void AnimationBlendWindow::StartWatching() noexcept {
    ui::Application* const app = !watch_ && docks_ ? ui::Application::Find(*docks_) : nullptr;
    if (app == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(
        docks_, Delegate<void(double)>::CreateLambda([this](double) noexcept { WatchStatus(); }));
    if (!timer) {
        Log::Warning(LogEditorAnimation, "The blend editor cannot follow its issues ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    watch_ = Move(timer.Value());
}

void AnimationBlendWindow::WatchStatus() noexcept {
    const uint64 revision = edits_.Revision();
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
    const auto opened = kinds_ != nullptr ? kinds_->Open(ObjectTypeIdOf<AnimationClip>(), clip)
                                          : Result<void>::Failure(ErrorCode::NotReady);
    if (!opened) {
        Log::Warning(LogEditorAnimation, "The animation clip {Clip} could not be opened ({Error})",
                     clip, ErrorCodeName(opened.Error()));
        Notify(Text(OpenClipFailedText), Text::FromValue(ErrorCodeName(opened.Error())), true);
    }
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
