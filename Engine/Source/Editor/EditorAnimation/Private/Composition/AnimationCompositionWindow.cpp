#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionWindow.h"

#include "../Curves/AnimationCurveEditorPanel.h"
#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationRelatedAssets.h"
#include "../Slots/AnimationSlotManagerPanel.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "../Timeline/AnimationTimelinePreferences.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionCommands.h"
#include "AnimationCompositionDetails.h"
#include "AnimationCompositionDropTarget.h"
#include "AnimationCompositionIssueTexts.h"
#include "AnimationCompositionItemDetails.h"
#include "AnimationCompositionParentDocument.h"
#include "AnimationCompositionRows.h"
#include "AnimationCompositionSectionCommands.h"
#include "AnimationCompositionSegmentCommands.h"
#include "AnimationCompositionWorkspace.h"
#include "Preview/AnimationCompositionPreview.h"
#include "Preview/AnimationCompositionSectionsPanel.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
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
#include <ToolElements/Time/TrackLaneView.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace animation_composition_window {

// 양옆 기둥의 몫이다(13.3절).
constexpr float SideShare = 0.2f;
// 오른쪽 기둥에서 Asset Browser의 몫이다.
constexpr float BrowserShare = 0.4f;
// 가운데 기둥에서 Viewport의 몫이다.
constexpr float ViewportShare = 0.6f;
// 까닭을 읽을 만큼 알림을 둔다(초).
constexpr float NoticeSeconds = 5.0f;

constexpr TextLiteral ViewportText = Loc("AnimationCompositionEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral TimelineText = Loc("AnimationCompositionEditor.Tab.Timeline", "Timeline");
constexpr TextLiteral AssetDetailsText =
    Loc("AnimationCompositionEditor.Tab.AssetDetails", "Asset Details");
constexpr TextLiteral DetailsText = Loc("AnimationCompositionEditor.Tab.Details", "Details");
constexpr TextLiteral NothingSelectedText =
    Loc("AnimationCompositionEditor.Details.NothingSelected",
        "Select a section, a segment or an event to see its details");
constexpr TextLiteral NoParentText =
    Loc("AnimationCompositionEditor.Details.NoParent",
        "The details come from the parent, and the parent cannot be used");
constexpr TextLiteral SectionsText =
    Loc("AnimationCompositionEditor.Tab.Sections", "Composition Sections");
constexpr TextLiteral CurveEditorText =
    Loc("AnimationCompositionEditor.Tab.CurveEditor", "Curve Editor");
constexpr TextLiteral ClipsText =
    Loc("AnimationCompositionEditor.Tab.AssetBrowser", "Asset Browser");

constexpr TextLiteral ReadyText =
    Loc("AnimationCompositionEditor.Status.Ready", "Ready",
        {.note = "Tool bar status of an animation composition that has no issues."});
constexpr TextLiteral ReadyToolTip =
    Loc("AnimationCompositionEditor.Status.ReadyToolTip", "The composition can be played.");
constexpr TextLiteral NoticeText =
    Loc("AnimationCompositionEditor.Status.Notice", "Notice",
        {.note = "Tool bar status of an animation composition that can be played but has "
                 "something to check."});
constexpr TextLiteral NoticeToolTip =
    Loc("AnimationCompositionEditor.Status.NoticeToolTip",
        "The composition can be played, but there is something to check. Click to see it.");
constexpr TextLiteral EmptyText =
    Loc("AnimationCompositionEditor.Status.Empty", "Empty",
        {.note = "Tool bar status of an animation composition that has no segments."});
constexpr TextLiteral EmptyToolTip = Loc("AnimationCompositionEditor.Status.EmptyToolTip",
                                         "Add an animation to a slot to play the composition.");
constexpr TextLiteral IssuesText = Loc("AnimationCompositionEditor.Status.Issues",
                                       "{Count, plural, one {# Issue} other {# Issues}}");
constexpr TextLiteral IssuesToolTip =
    Loc("AnimationCompositionEditor.Status.IssuesToolTip",
        "The composition cannot be played yet. Click to see the issues.");
constexpr TextLiteral NotPlayableText =
    Loc("AnimationCompositionEditor.Save.NotPlayable",
        "The composition cannot play until its problems are fixed");

constexpr TextLiteral OpenClipFailedText =
    Loc("AnimationCompositionEditor.Clip.OpenFailed", "The animation clip could not be opened");
constexpr TextLiteral NoClipEditorText =
    Loc("AnimationCompositionEditor.Clip.NoEditor", "Animation clips have no editor.");
constexpr TextLiteral BrowseClipFailedText =
    Loc("AnimationCompositionEditor.Clip.BrowseFailed", "The animation clip could not be shown");
constexpr TextLiteral OpenParentFailedText =
    Loc("AnimationCompositionEditor.Parent.OpenFailed", "The parent could not be opened");
constexpr TextLiteral NoParentEditorText =
    Loc("AnimationCompositionEditor.Parent.NoEditor", "Animation compositions have no editor.");
constexpr TextLiteral BrowseParentFailedText =
    Loc("AnimationCompositionEditor.Parent.BrowseFailed", "The parent could not be shown");
constexpr TextLiteral UnusedReplacementText =
    Loc("AnimationCompositionEditor.Notice.UnusedReplacement",
        "The parent no longer uses {Name}. Click to remove its replacement.",
        {.note = "Notice of a child composition. {Name} is an animation."});
constexpr StringView RemoveUnusedTitle = "Remove Unused Replacement";
constexpr TextLiteral EditFailedText =
    Loc("AnimationCompositionEditor.Edit.NotChanged", "The animation composition was not changed");

// 단추 하나로 보이는 상태다.
struct StatusLook {
    TextLiteral toolTip;
    ui::VectorImageKey icon;
    ui::ThemeSlot color;
};

StatusLook LookOf(AnimationCompositionState state) noexcept {
    switch (state) {
    case AnimationCompositionState::Ready:
        return {ReadyToolTip, ui::icons::Success, ui::ThemeSlot::Success};
    case AnimationCompositionState::Notice:
        return {NoticeToolTip, ui::icons::Warning, ui::ThemeSlot::Warning};
    case AnimationCompositionState::Empty:
        break;
    case AnimationCompositionState::HasIssues:
        return {IssuesToolTip, ui::icons::Error, ui::ThemeSlot::Error};
    }

    return {EmptyToolTip, ui::icons::Warning, ui::ThemeSlot::Foreground};
}

Text LabelOf(const AnimationCompositionStatus& status) noexcept {
    switch (status.state) {
    case AnimationCompositionState::Ready:
        return Text(ReadyText);
    case AnimationCompositionState::Notice:
        return Text(NoticeText);
    case AnimationCompositionState::Empty:
        break;
    case AnimationCompositionState::HasIssues:
        return Text::Format(IssuesText, {{"Count", static_cast<int64>(status.issues)}});
    }

    return Text(EmptyText);
}

// 다음 편집이 스스로 고치는 문제인지다. 갈 자리가 없다.
bool IsFixedByEditing(AnimationCompositionIssue issue) noexcept {
    return issue == AnimationCompositionIssue::DuplicateClip ||
           issue == AnimationCompositionIssue::UnusedClip;
}

} // namespace animation_composition_window

AnimationCompositionWindow::AnimationCompositionWindow(Allocator& allocator) noexcept
    : allocator_(allocator), edits_(allocator), tracks_(edits_), eventEditing_(edits_),
      eventTracks_(eventEditing_), curveEditing_(edits_), curveTracks_(curveEditing_),
      timingNumbers_(edits_), timingTracks_(edits_, timingNumbers_), rows_(allocator),
      follower_(rows_), saveQuestion_(allocator), cells_(allocator) {
}

AnimationCompositionWindow::~AnimationCompositionWindow() noexcept {
    Release();
}

Result<void>
AnimationCompositionWindow::Build(const AnimationCompositionWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || args.preferences == nullptr ||
        args.editor->details.document == nullptr || args.editor->details.assets == nullptr ||
        args.editor->details.object.IsNull() || !args.editor->details.shaper ||
        args.editor->details.browsing == nullptr || args.editor->bindings == nullptr ||
        !args.commandSet) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetDetailsArgs& details = args.editor->details;
    shaper_ = details.shaper;
    window_ = args.editor->window;
    browsing_ = details.browsing;
    kinds_ = details.kinds;
    session_ = details.assets;
    composition_ = details.object;
    auto built = edits_.Start({.document = details.document,
                               .packages = &session_->Packages(),
                               .composition = composition_,
                               .onFailed = AnimationCompositionEdits::FailedHandler::CreateLambda(
                                   [this](const Text& reason) noexcept {
                                       Notify(Text(animation_composition_window::EditFailedText),
                                              reason, true);
                                   })});
    if (built) {
        built = BuildTimeline(args);
    }

    if (built) {
        built = BuildCurveEditor(args);
    }

    if (built) {
        built = BuildSlotManager(args);
    }

    if (built) {
        built = BuildPreview(args);
    }

    if (built) {
        built = BuildCommands(args);
    }

    if (built) {
        built = BuildSections();
    }

    if (built) {
        built = BuildDetails(args);
    }

    if (built) {
        built = BuildClips();
    }

    if (built) {
        built = BuildDocks(args);
    }

    if (built) {
        ConnectPreviewScene();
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
        return built;
    }

    Update();
    return built;
}

Result<void>
AnimationCompositionWindow::BuildTimeline(const AnimationCompositionWindowArgs& args) noexcept {
    auto view = SharedPtr<AnimationTimelineView>::TryMake(allocator_, allocator_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    timeline_ = Move(view.Value());
    timeline_->SetOnOptionsChanged(AnimationTimelineView::OptionsHandler::CreateLambda(
        [this](const AnimationTimelineOptions& options) noexcept {
            ApplyTimelineOptions(options);
        }));
    // 메뉴는 화면이 사는 동안만 열린다.
    timingTracks_.SetRowMenu(AnimationCompositionTimingTracks::RowMenu::CreateLambda(
        [this](ui::MenuBuilder& menu) noexcept {
            timeline_->FillTimingOptions(menu);
            return Result<void>::Success();
        }));
    if (auto connected = ConnectAnimationCompositionRows(rows_, edits_, tracks_, eventTracks_,
                                                         curveTracks_, &timingTracks_);
        !connected) {
        return connected;
    }

    return timeline_->Initialize({.source = &rows_,
                                  .listener = &follower_,
                                  .shaper = shaper_,
                                  .platform = args.platform,
                                  .preferences = args.preferences});
}

void AnimationCompositionWindow::ApplyTimelineOptions(
    const AnimationTimelineOptions& options) noexcept {
    tracks_.SetTimeDisplay(options.display);
    tracks_.SetSnapping({.sections = options.snapsToSections, .segments = options.snapsToSegments});
    eventTracks_.SetTimeDisplay(options.display);
    eventTracks_.SetSnapsToEvents(options.snapsToEvents);
    curveTracks_.SetShowsKeys(options.showsCurveKeys);
    timingTracks_.SetOptions(options.timing);
    if (!options.timing.showsInTracks) {
        tracks_.SetTimingNumbers({});
        eventTracks_.SetTimingNumbers({});
        return;
    }

    tracks_.SetTimingNumbers(AnimationTimelineTimingNumber::CreateLambda(
        [this](uint32 section) noexcept { return timingNumbers_.FindSection(section); }));
    eventTracks_.SetTimingNumbers(AnimationTimelineTimingNumber::CreateLambda(
        [this](uint32 event) noexcept { return timingNumbers_.FindEvent(event); }));
}

Result<void>
AnimationCompositionWindow::BuildCurveEditor(const AnimationCompositionWindowArgs& args) noexcept {
    auto panel = SharedPtr<AnimationCurveEditorPanel>::TryMake(allocator_, allocator_);
    auto ruler = timeline_->MakeRuler();
    if (!panel || !ruler) {
        return Result<void>::Failure(!panel ? panel.Error() : ruler.Error());
    }

    curveEditor_ = Move(panel.Value());
    return curveEditor_->Build({.shaper = shaper_,
                                .platform = args.platform,
                                .editing = &curveEditing_,
                                .scale = timeline_->SharedScale(),
                                .ruler = Move(ruler.Value())});
}

void AnimationCompositionWindow::EditCurve(uint32 curve) noexcept {
    if (isReleased_ || !docks_) {
        return;
    }

    curveEditor_->Show(curve);
    ShowTab(AnimationCompositionCurveEditorTab);
}

Result<void>
AnimationCompositionWindow::BuildSlotManager(const AnimationCompositionWindowArgs& args) noexcept {
    auto panel = SharedPtr<AnimationSlotManagerPanel>::TryMake(allocator_, allocator_, shaper_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    slotManager_ = Move(panel.Value());
    auto started = slotManager_->Start({.packages = &session_->Packages(),
                                        .history = &args.editor->details.document->History(),
                                        .window = window_,
                                        .kinds = kinds_,
                                        .shell = args.editor->preview.commands,
                                        .platform = args.platform});
    if (started) {
        slotManager_->SetSkeleton(edits_.Skeleton());
    }

    return started;
}

void AnimationCompositionWindow::OpenSlotManager(Name slot) noexcept {
    if (isReleased_ || !docks_) {
        return;
    }

    ShowTab(AnimationCompositionSlotManagerTab);
    slotManager_->SetSkeleton(edits_.Skeleton());
    if (!slot.IsNone()) {
        slotManager_->SelectSlot(slot);
    }
}

AnimationCompositionWorkspace
AnimationCompositionWindow::MakeWorkspace(const ui::Platform& platform) noexcept {
    return {.edits = &edits_,
            .tracks = &tracks_,
            .eventEditing = &eventEditing_,
            .eventTracks = &eventTracks_,
            .curveEditing = &curveEditing_,
            .curveTracks = &curveTracks_,
            .rows = &rows_,
            .packages = &session_->Packages(),
            .timeline = timeline_,
            .preview = WeakPtr<AnimationCompositionPreview>(preview_),
            .shaper = shaper_,
            .platform = platform,
            .onNotice =
                Delegate<void(const Text&)>::CreateLambda([this](const Text& reason) noexcept {
                    Notify(Text(animation_composition_window::EditFailedText), reason, true);
                }),
            .openSlotManager = Delegate<void(Name)>::CreateWeak(
                SharedFromThis(), &AnimationCompositionWindow::OpenSlotManager)};
}

Result<void>
AnimationCompositionWindow::BuildCommands(const AnimationCompositionWindowArgs& args) noexcept {
    auto commands = SharedPtr<AnimationCompositionCommands>::TryMake(allocator_, allocator_);
    auto drops = SharedPtr<AnimationCompositionDropTarget>::TryMake(allocator_, allocator_);
    if (!commands || !drops) {
        return Result<void>::Failure(!commands ? commands.Error() : drops.Error());
    }

    // 클립을 열다가 이 창이 닫힐 수 있다.
    const SharedPtr<AnimationCompositionWindow> self = SharedFromThis();
    commands_ = Move(commands.Value());
    drops_ = Move(drops.Value());
    auto started =
        commands_->Start({.workspace = MakeWorkspace(args.platform),
                          .shell = args.editor->preview.commands,
                          .browsing = browsing_,
                          .openAsset = AnimationCompositionCommands::AssetHandler::CreateWeak(
                              self, &AnimationCompositionWindow::OpenClip),
                          .browseAsset = AnimationCompositionCommands::AssetHandler::CreateWeak(
                              self, &AnimationCompositionWindow::BrowseClip),
                          .openParent = AnimationCompositionCommands::AssetHandler::CreateWeak(
                              self, &AnimationCompositionWindow::OpenParent),
                          .browseParent = AnimationCompositionCommands::AssetHandler::CreateWeak(
                              self, &AnimationCompositionWindow::BrowseParent),
                          .editCurve = Delegate<void(uint32)>::CreateWeak(
                              self, &AnimationCompositionWindow::EditCurve)});
    return started ? drops_->Start(MakeWorkspace(args.platform)) : Move(started);
}

Result<void>
AnimationCompositionWindow::BuildDetails(const AnimationCompositionWindowArgs& args) noexcept {
    const AssetDetailsArgs& details = args.editor->details;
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
    auto layout = SharedPtr<AnimationCompositionDetails>::TryMake(allocator_, allocator_);
    auto itemLayout = SharedPtr<AnimationCompositionItemDetails>::TryMake(allocator_, allocator_);
    if (!layout || !itemLayout) {
        return Result<void>::Failure(!layout ? layout.Error() : itemLayout.Error());
    }

    document_ = details.document;
    editCommands_ = details.commands;
    layout_ = Move(layout.Value());
    layout_->Start({.edits = &edits_, .packages = &session_->Packages(), .cells = &cells_});
    itemLayout_ = Move(itemLayout.Value());
    // 명령은 Release에서 이 배치보다 늦게 놓는다.
    AnimationCompositionSectionCommands& sections = commands_->Sections();
    AnimationCompositionSegmentCommands& segments = commands_->Segments();
    auto started =
        itemLayout_->Start({.edits = &edits_,
                            .cells = &cells_,
                            .eventEditing = &eventEditing_,
                            .eventCommands = commands_->Events(),
                            .renameSection = Delegate<void(uint32, StringView)>::CreateRaw(
                                &sections, &AnimationCompositionSectionCommands::Rename),
                            .setSectionTime = Delegate<void(uint32, double)>::CreateRaw(
                                &sections, &AnimationCompositionSectionCommands::SetTime),
                            .replaceClip = Delegate<void(uint32, AssetId)>::CreateRaw(
                                &segments, &AnimationCompositionSegmentCommands::ReplaceClip),
                            .couldReplace = Delegate<bool(uint32, AssetId)>::CreateRaw(
                                &segments, &AnimationCompositionSegmentCommands::CouldReplace)});
    if (!started) {
        return started;
    }

    shown.instanceLayouts = layout_->Layouts();
    shown.emptyText = animation_composition_window::NoParentText;
    // 자식이면 부모를 보인다. 대상은 아래에서 준다.
    detailsOwner_ = edits_.IsChild() ? ObjectHandle{} : composition_;
    shown.object = detailsOwner_;
    auto made = args.extensions->MakeAssetDetails(shown);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    details_ = Move(made.Value());
    // 고른 것이 생기면 대상을 준다.
    shown.object = {};
    shown.instanceLayouts = itemLayout_->Layouts();
    shown.emptyText = animation_composition_window::NothingSelectedText;
    auto items = args.extensions->MakeAssetDetails(shown);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    itemDetails_ = Move(items.Value());
    UpdateDetailsOwner();
    return Result<void>::Success();
}

Result<void> AnimationCompositionWindow::BuildClips() noexcept {
    const TypeId types[] = {ObjectTypeIdOf<AnimationClip>()};
    listedIndex_ = session_->Revision();
    listedSkeleton_ = edits_.Skeleton();
    // 탭의 내용은 창보다 오래 남을 수 있다.
    const SharedPtr<AnimationCompositionWindow> self = SharedFromThis();
    auto made = browsing_->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateWeakLambda(
             self, [this](AssetId clip) noexcept { return CanUseClip(clip); }),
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

Result<void>
AnimationCompositionWindow::BuildDocks(const AnimationCompositionWindowArgs& args) noexcept {
    auto made = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::DockManager& area = *made.Value();
    area.SetTextShaper(shaper_);
    auto ready = RegisterTabs(area);
    if (ready) {
        ready = BuildSkeletonTree(args, area);
    }

    if (ready) {
        ready = PlaceTabs(args, area);
    }

    if (ready) {
        docks_ = Move(made.Value());
    }

    return ready;
}

Result<void> AnimationCompositionWindow::RegisterTabs(ui::DockManager& area) noexcept {
    using namespace animation_composition_window;
    struct Row {
        StringView id;
        TextLiteral text;
        SharedPtr<ui::Element> content;
        Optional<ui::VectorImageKey> icon{};
        // 속성 화면은 모듈이 내려가지 않게 lease를 함께 쥔다.
        ModuleLease lease{};
    };
    const Row rows[] = {
        {AnimationCompositionViewportTab, ViewportText, preview_->Viewport(), {}},
        {AnimationCompositionTimelineTab, TimelineText, SharedPtr<ui::Element>(timeline_), {}},
        {AnimationCompositionAssetDetailsTab, AssetDetailsText, details_.element,
         panel_icons::Details, details_.lease},
        {AnimationCompositionDetailsTab, DetailsText, itemDetails_.element, panel_icons::Details,
         itemDetails_.lease},
        {AnimationCompositionAssetBrowserTab, ClipsText, clips_, ui::icons::BrowseContent},
        {AnimationCompositionSectionsTab, SectionsText, sections_->Element(), {}},
        {AnimationCompositionCurveEditorTab, CurveEditorText, curveEditor_->Element(), {}},
        {AnimationCompositionSlotManagerTab,
         AnimationSlotManagerTitle,
         SharedPtr<ui::Element>(slotManager_),
         {}}};
    for (const Row& row : rows) {
        auto spawner =
            ui::MakeDockTabSpawner(allocator_, shaper_, row.text, row.content, row.lease);
        if (!spawner) {
            return Result<void>::Failure(spawner.Error());
        }

        auto ready = area.RegisterSpawner(row.id, Text(row.text), {}, ui::DockRole::Panel, true,
                                          true, Move(spawner.Value()));
        if (ready && row.icon) {
            ready = area.SetTabIcon(row.id, *row.icon);
        }

        if (!ready) {
            return ready;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionWindow::PlaceTabs(const AnimationCompositionWindowArgs& args,
                                                   ui::DockManager& area) noexcept {
    using namespace animation_composition_window;
    auto ready = area.OpenTab(AnimationCompositionTimelineTab);
    if (ready) {
        // 비율은 창 전체의 것이다. 그다음에 붙는 왼쪽 기둥이 줄이는 만큼 미리 키운다.
        ready = area.DockAtEdge(AnimationCompositionDetailsTab, ui::DockSide::Right,
                                SideShare / (1.0f - SideShare));
    }

    if (ready) {
        ready = area.Dock(AnimationCompositionAssetBrowserTab, AnimationCompositionDetailsTab,
                          ui::DockSide::Bottom, BrowserShare);
    }

    if (ready) {
        ready = area.Dock(AnimationCompositionSectionsTab, AnimationCompositionAssetBrowserTab,
                          ui::DockSide::Center);
    }

    if (ready) {
        // 새로 넣은 탭이 앞에 온다.
        ready = area.ActivateTab(AnimationCompositionAssetBrowserTab);
    }

    if (ready) {
        ready = area.DockAtEdge(AnimationCompositionSkeletonTreeTab, ui::DockSide::Left, SideShare);
    }

    if (ready) {
        // 나중에 넣은 Asset Details가 앞에 온다.
        ready = area.Dock(AnimationCompositionAssetDetailsTab, AnimationCompositionSkeletonTreeTab,
                          ui::DockSide::Center);
    }

    if (ready) {
        ready = area.Dock(AnimationCompositionViewportTab, AnimationCompositionTimelineTab,
                          ui::DockSide::Top, ViewportShare);
    }

    if (ready) {
        // 처음에는 닫혀 있고, 열면 타임라인과 같은 묶음에 온다(UE와 같다).
        ready = area.SetClosedPlace(AnimationCompositionCurveEditorTab,
                                    AnimationCompositionTimelineTab, ui::DockSide::Center);
    }

    if (ready) {
        ready = area.SetClosedPlace(AnimationCompositionSlotManagerTab,
                                    AnimationCompositionAssetBrowserTab, ui::DockSide::Center);
    }

    if (ready) {
        ready = BuildPreviewScene(args, area);
    }

    for (const StringView tab :
         {AnimationCompositionViewportTab, AnimationCompositionTimelineTab}) {
        if (ready) {
            ready = area.SetHideTabWell(tab, true);
        }
    }

    return ready;
}

void AnimationCompositionWindow::Release() noexcept {
    if (isReleased_) {
        return;
    }

    isReleased_ = true;
    if (const SharedPtr<RelatedAssetBar> related = Move(relatedAssets_)) {
        related->Release();
    }

    watch_.Reset();
    refreshClips_.Unbind();
    clips_.Reset();
    ReleaseDetails();
    DisconnectPreview();
    // 명령과 미리 보기를 부르지 않게 먼저 놓는다.
    if (sections_) {
        sections_->Release();
    }

    saveQuestion_.Cancel();
    if (slotManager_) {
        slotManager_->Stop();
    }

    // 열린 메뉴와 물음을 먼저 닫는다. 메뉴의 칸이 닫히며 확정할 수 있어 edits_가 있어야 한다.
    if (commands_) {
        commands_->Release();
    }

    if (drops_) {
        drops_->Stop();
    }

    commands_.Reset();
    drops_.Reset();
    ReleasePreview();
    // 끌던 것은 여기서 취소된다. edits_가 아직 문서를 쥐고 있어야 한다.
    if (curveEditor_) {
        curveEditor_->Release();
    }

    if (timeline_) {
        timeline_->Release();
    }

    edits_.Release();
    for (AssetDetailsContent* const content : {&itemDetails_, &details_}) {
        content->retarget = {};
        if (content->release.IsBound()) {
            Delegate<void()> release = Move(content->release);
            release.Execute();
        }
    }

    parentDocument_.Reset();
    detailsOwner_ = {};
    document_ = nullptr;
    editCommands_ = nullptr;
    window_ = nullptr;
    browsing_ = nullptr;
    kinds_ = nullptr;
    session_ = nullptr;
}

void AnimationCompositionWindow::ReleaseDetails() noexcept {
    // 닫을지 이미 물었다. 치던 칸이 이제 확정해 에셋을 바꾸지 않게 칸부터 비운다.
    cells_.Clear();
    if (itemLayout_) {
        itemLayout_->Release();
    }

    if (layout_) {
        layout_->Release();
    }
}

// ---- 상태 ----

AnimationCompositionStatus AnimationCompositionWindow::Status() noexcept {
    // 놓은 뒤에도 읽은 값은 남아 있다. 재생할 수 있다고 보이지 않게 한다.
    if (isReleased_) {
        return {.state = AnimationCompositionState::Empty};
    }

    (void)edits_.Revision();
    return SummarizeAnimationComposition(edits_);
}

Result<void> AnimationCompositionWindow::FillToolBar(ui::ToolBarBuilder& bar) noexcept {
    using namespace animation_composition_window;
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
        ui::MenuFill::CreateLambda([weak = WeakPtr<AnimationCompositionWindow>(SharedFromThis())](
                                       ui::MenuBuilder& menu) noexcept {
            const SharedPtr<AnimationCompositionWindow> self = weak.Lock();
            return self ? self->FillStatusMenu(menu) : Result<void>::Success();
        }),
        Text(look.toolTip));
    return Result<void>::Success();
}

Result<void> AnimationCompositionWindow::FillStatusMenu(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_window;
    if (isReleased_) {
        return Result<void>::Success();
    }

    const AnimationCompositionStatus status = Status();
    const StatusLook look = LookOf(status.state);
    const WeakPtr<AnimationCompositionWindow> weak(SharedFromThis());
    if (status.state == AnimationCompositionState::HasIssues) {
        for (const AnimationCompositionProblem& problem : edits_.Problems()) {
            auto show = Delegate<void()>::TryCreateLambda(allocator_, [weak, problem]() noexcept {
                if (const auto self = weak.Lock()) {
                    self->ShowProblem(problem);
                }
            });
            if (!show) {
                return Result<void>::Failure(show.Error());
            }

            menu.AddEntry(AnimationCompositionIssueText(problem.diagnostic),
                          {.execute = Move(show.Value()), .icon = look.icon});
        }

        return Result<void>::Success();
    }

    if (status.state != AnimationCompositionState::Notice) {
        menu.AddEntry(Text(look.toolTip), {.icon = look.icon});
        return Result<void>::Success();
    }

    for (uint32 track = 0; track < edits_.Draft().TrackCount(); ++track) {
        if (!edits_.IsShortTrack(track)) {
            continue;
        }

        const uint32 number = edits_.TrackNumber(track);
        menu.AddEntry(AnimationCompositionShortTrackText(),
                      {.execute = Delegate<void()>::CreateLambda([weak, number]() noexcept {
                           if (const auto self = weak.Lock()) {
                               self->ShowProblem(
                                   {.kind = AnimationTimelineItemKind::Track, .number = number});
                           }
                       }),
                       .icon = look.icon});
    }

    if (edits_.HasUnevenFrameRates()) {
        menu.AddEntry(AnimationCompositionFrameRateText(), {.icon = look.icon});
    }

    for (const AssetId source : edits_.UnusedSubstitutions()) {
        menu.AddEntry(UnusedReplacementText.Format({{"Name", edits_.ClipName(source)}}),
                      {.execute = Delegate<void()>::CreateLambda([weak, source]() noexcept {
                           const SharedPtr<AnimationCompositionWindow> self = weak.Lock();
                           if (self && !self->isReleased_) {
                               (void)self->edits_.Substitute(RemoveUnusedTitle, source, source);
                           }
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [allowed = edits_.CanSubstitute()]() noexcept { return allowed; }),
                       .icon = look.icon});
    }

    return Result<void>::Success();
}

Result<void>
AnimationCompositionWindow::CollectProblemItems(const AnimationCompositionProblem& problem,
                                                Array<ui::TrackItemId>& out) const noexcept {
    if (problem.kind == AnimationTimelineItemKind::Section) {
        return edits_.FindSection(problem.number)
                   ? out.TryPushBack(ToTrackItemId(problem.kind, problem.number))
                   : Result<void>::Success();
    }

    if (problem.kind == AnimationTimelineItemKind::Event) {
        return edits_.FindEvent(problem.number)
                   ? out.TryPushBack(ToTrackItemId(problem.kind, problem.number))
                   : Result<void>::Success();
    }

    const AnimationCompositionDraft& draft = edits_.Draft();
    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        for (uint32 segment = 0; segment < draft.SegmentCount(track); ++segment) {
            if (!edits_.IsProblemOf(problem, track, segment)) {
                continue;
            }

            if (auto added = out.TryPushBack(ToTrackItemId(AnimationTimelineItemKind::Segment,
                                                           edits_.SegmentNumber(track, segment)));
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void AnimationCompositionWindow::ShowProblem(const AnimationCompositionProblem& problem) noexcept {
    using namespace animation_composition_window;
    if (isReleased_ || !docks_ || IsFixedByEditing(problem.diagnostic.issue)) {
        return;
    }

    (void)edits_.Revision();
    // 고를 항목이 없는 줄의 문제다.
    if (problem.kind == AnimationTimelineItemKind::Track ||
        problem.kind == AnimationTimelineItemKind::Curve) {
        ShowTab(AnimationCompositionTimelineTab);
        ShowAnimationTimelineRow(*timeline_, rows_, ToTrackItemId(problem.kind, problem.number));
        return;
    }

    Array<ui::TrackItemId> items(allocator_);
    if (auto collected = CollectProblemItems(problem, items); !collected) {
        Log::Warning(LogEditorAnimation, "The problem could not be shown: {Error}",
                     ErrorCodeName(collected.Error()));
        return;
    }

    if (!items.IsEmpty()) {
        ShowTab(AnimationCompositionTimelineTab);
        SelectAnimationTimelineItems(*timeline_, rows_, items.View());
    } else if (problem.kind != AnimationTimelineItemKind::Section &&
               problem.kind != AnimationTimelineItemKind::Segment &&
               problem.kind != AnimationTimelineItemKind::Event) {
        ShowTab(AnimationCompositionAssetDetailsTab);
    }
}

void AnimationCompositionWindow::ShowTab(StringView tab) noexcept {
    if (auto shown = docks_->InvokeTab(tab); !shown) {
        Log::Warning(LogEditorAnimation, "The tab {Tab} could not be shown ({Error})", tab,
                     ErrorCodeName(shown.Error()));
    }
}

// ---- 프레임마다 ----

void AnimationCompositionWindow::StartWatching() noexcept {
    ui::Application* const app = !watch_ && docks_ ? ui::Application::Find(*docks_) : nullptr;
    if (app == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(
        docks_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Update(); }));
    if (!timer) {
        Log::Warning(LogEditorAnimation,
                     "The composition editor cannot follow its issues ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    watch_ = Move(timer.Value());
}

void AnimationCompositionWindow::Update() noexcept {
    if (isReleased_) {
        return;
    }

    const uint64 revision = edits_.Revision();
    UpdateTimeline();
    UpdatePreview();
    curveEditor_->Update();
    slotManager_->SetSkeleton(edits_.Skeleton());
    slotManager_->Update();
    if (session_->Revision() != listedIndex_ || !(edits_.Skeleton() == listedSkeleton_)) {
        listedIndex_ = session_->Revision();
        listedSkeleton_ = edits_.Skeleton();
        refreshClips_.ExecuteIfBound();
    }

    const bool isChanged = revision != watched_;
    UpdateDetails(isChanged);
    if (!isChanged) {
        return;
    }

    watched_ = revision;
    if (window_ != nullptr && watch_ && Status() != shown_) {
        window_->RequestToolBarRebuild();
    }
}

bool AnimationCompositionWindow::ReadSelectedItems() noexcept {
    // 상자로 고르는 동안에는 프레임마다 바뀐다. 끄는 동안에는 고른 것이 그대로다.
    if (edits_.IsEditing()) {
        return false;
    }

    Array<ui::TrackItemId> items(allocator_);
    auto read = Result<void>::Success();
    timeline_->Lanes().ForEachSelected(
        [&](ui::TrackItemId id) noexcept { read = read ? items.TryPushBack(id) : Move(read); });
    const auto changed =
        read ? itemLayout_->SetItems(items.View()) : Result<bool>::Failure(read.Error());
    if (!changed) {
        Log::Warning(LogEditorAnimation, "The selected items could not be read: {Error}",
                     ErrorCodeName(changed.Error()));
        return false;
    }

    return changed.Value();
}

Result<void> AnimationCompositionWindow::OpenParentDocument(ObjectHandle parent) noexcept {
    EditorPackageSet& packages = session_->Packages();
    const auto package = packages.Registry().GetOutermost(packages.Access(), parent);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto made = UniquePtr<AnimationCompositionParentDocument>::TryMake(
        allocator_, allocator_, document_->Editing(), edits_.ParentAsset(), package.Value());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto started = made.Value()->Start(); !started) {
        return started;
    }

    parentDocument_ = Move(made.Value());
    return Result<void>::Success();
}

bool AnimationCompositionWindow::ShowDetails(const AssetDetailsContent& content,
                                             ObjectHandle object) noexcept {
    if (!content.retarget.IsBound()) {
        return false;
    }

    // 문서를 비우면 처음 대상으로 돌아간다. 보일 것이 없어도 문서는 준다.
    AssetDetailsTargets targets{.document = document_, .commands = editCommands_};
    const Span<const ObjectHandle> objects(&object, 1);
    if (!object.IsNull()) {
        targets.objects = objects;
        if (parentDocument_) {
            targets.document = parentDocument_.Get();
            targets.commands = nullptr;
        }
    }

    const auto shown = content.retarget.Execute(targets);
    if (!shown) {
        Log::Warning(LogEditorAnimation, "The details could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    return shown.IsOk();
}

void AnimationCompositionWindow::UpdateDetailsOwner() noexcept {
    const ObjectHandle wanted = edits_.IsChild() ? edits_.Parent() : composition_;
    if (wanted == detailsOwner_) {
        return;
    }

    // 앞의 부모 문서를 부수기 전에 두 화면이 놓게 한다.
    (void)ShowDetails(details_, {});
    (void)ShowDetails(itemDetails_, {});
    showsItems_ = false;
    detailsOwner_ = {};
    parentDocument_.Reset();
    if (wanted.IsNull()) {
        return;
    }

    if (edits_.IsChild()) {
        if (auto opened = OpenParentDocument(wanted); !opened) {
            Log::Warning(LogEditorAnimation,
                         "The details of the parent could not be shown: {Error}",
                         ErrorCodeName(opened.Error()));
            return;
        }
    }

    // 실패하면 다음 프레임에 다시 해 본다.
    detailsOwner_ = ShowDetails(details_, wanted) ? wanted : ObjectHandle{};
}

void AnimationCompositionWindow::UpdateDetails(bool isChanged) noexcept {
    // 화면을 짓다가 실패한 창은 여기 오지 않는다.
    UpdateDetailsOwner();
    const bool isSelectionChanged = ReadSelectedItems();
    const bool hasItems = itemLayout_->HasItems() && !detailsOwner_.IsNull();
    if (hasItems != showsItems_) {
        // 실패하면 다음 프레임에 다시 해 본다.
        const bool isShown = ShowDetails(itemDetails_, hasItems ? detailsOwner_ : ObjectHandle{});
        showsItems_ = isShown ? hasItems : showsItems_;
    } else if (isChanged || isSelectionChanged) {
        // 다른 것을 골랐으면 행을 다시 짓는다.
        itemLayout_->Refresh();
    }

    if (isChanged) {
        layout_->Refresh();
        cells_.Refresh();
    }
}

Result<void> AnimationCompositionWindow::AskBeforeSave(AssetEditorCloseReply&& reply) noexcept {
    using namespace animation_composition_window;
    if (isReleased_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (Status().state == AnimationCompositionState::HasIssues) {
        Notify(Text(NotPlayableText),
               AnimationCompositionIssueText(edits_.Problems()[0].diagnostic), false);
    }

    return saveQuestion_.Ask(*docks_, shaper_,
                             {.packages = &session_->Packages(),
                              .window = window_,
                              .object = composition_,
                              .type = ObjectTypeIdOf<AnimationComposition>()},
                             Move(reply));
}

// ---- 클립 ----

bool AnimationCompositionWindow::CanUseClip(AssetId clip) noexcept {
    return !isReleased_ && edits_.CouldUse(clip);
}

void AnimationCompositionWindow::OpenClip(AssetId clip) noexcept {
    using namespace animation_composition_window;
    OpenAsset(ObjectTypeIdOf<AnimationClip>(), clip, OpenClipFailedText, NoClipEditorText);
}

void AnimationCompositionWindow::BrowseClip(AssetId clip) noexcept {
    BrowseAsset(clip, animation_composition_window::BrowseClipFailedText);
}

void AnimationCompositionWindow::OpenParent(AssetId parent) noexcept {
    using namespace animation_composition_window;
    OpenAsset(ObjectTypeIdOf<AnimationComposition>(), parent, OpenParentFailedText,
              NoParentEditorText);
}

void AnimationCompositionWindow::BrowseParent(AssetId parent) noexcept {
    BrowseAsset(parent, animation_composition_window::BrowseParentFailedText);
}

void AnimationCompositionWindow::OpenAsset(TypeId type, AssetId asset, TextLiteral title,
                                           TextLiteral noEditor) noexcept {
    if (kinds_ != nullptr && kinds_->CanOpen(type)) {
        // 실패는 여는 쪽이 알린다(AssetOpener).
        (void)kinds_->Open(type, asset);
        return;
    }

    Log::Warning(LogEditorAnimation, "Nothing can open the asset {Asset}", asset);
    Notify(Text(title), Text(noEditor), true);
}

void AnimationCompositionWindow::BrowseAsset(AssetId asset, TextLiteral title) noexcept {
    const auto shown = browsing_ != nullptr ? browsing_->ShowAsset(asset)
                                            : Result<void>::Failure(ErrorCode::NotReady);
    if (!shown) {
        Log::Warning(LogEditorAnimation, "The asset {Asset} could not be shown ({Error})", asset,
                     ErrorCodeName(shown.Error()));
        Notify(Text(title), Text::FromValue(ErrorCodeName(shown.Error())), true);
    }
}

void AnimationCompositionWindow::Notify(const Text& title, const Text& detail,
                                        bool isFailure) noexcept {
    if (window_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = title.Clone();
    info.subText = detail.Clone();
    info.expireDuration = animation_composition_window::NoticeSeconds;
    info.defaultState =
        isFailure ? ui::NotificationCompletionState::Fail : ui::NotificationCompletionState::None;
    window_->Notify(Move(info), false);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
