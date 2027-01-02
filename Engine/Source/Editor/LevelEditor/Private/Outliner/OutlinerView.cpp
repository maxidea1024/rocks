#include "OutlinerView.h"

#include "OutlinerRow.h"
#include "OutlinerRowSource.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 이름과 타입 열이 남은 폭을 나누는 무게다(UE FSceneOutlinerItemLabelColumn 5, FTypeInfoColumn 2).
constexpr float OutlinerLabelColumnWeight = 5.0f;
constexpr float OutlinerTypeColumnWeight = 2.0f;
// 보이기 눈 열의 고정 폭이다(UE FSceneOutlinerGutter::ConstructHeaderRowColumn).
constexpr float OutlinerVisibilityColumnWidth = 24.0f;
// 도구 줄 둘레, 검색 상자와 Create Folder 단추 사이, 상태 줄 둘레다(UE SSceneOutliner::Construct).
constexpr Vec4 OutlinerBarPadding{8, 8, 8, 4};
constexpr float OutlinerCreateFolderGap = 4.0f;
constexpr Vec4 OutlinerFooterPadding{14, 9, 14, 9};

// 패널 문구다(현지화 — 원문 + 안정 키).
constexpr TextLiteral VisibilityColumnText = Loc("Outliner.Column.Visibility", "Visibility");
constexpr TextLiteral LabelColumnText = Loc("Outliner.Column.Label", "Item Label");
constexpr TextLiteral TypeColumnText = Loc("Outliner.Column.Type", "Type");
constexpr TextLiteral NoLevelText = Loc("Outliner.NoLevel", "No level is open");
// UE ActorBrowsingMode.cpp 354–383행과 같은 글이다.
constexpr TextLiteral FooterText =
    Loc("Outliner.Footer", "{Count, plural, one {# actor} other {# actors}}");
constexpr TextLiteral FooterSelectedText =
    Loc("Outliner.Footer.Selected",
        "{Count, plural, one {# actor} other {# actors}} ({Selected} selected)");
constexpr TextLiteral FooterNoMatchText =
    Loc("Outliner.Footer.NoMatch", "No matching actors ({Total} total)");
constexpr TextLiteral FooterShowingText =
    Loc("Outliner.Footer.Showing",
        "Showing {Shown} of {Total, plural, one {# actor} other {# actors}}");
constexpr TextLiteral FooterShowingSelectedText =
    Loc("Outliner.Footer.ShowingSelected",
        "Showing {Shown} of {Total, plural, one {# actor} other {# actors}} ({Selected} selected)");

// 메뉴 Rename 뒤 행이 생기기를 기다리는 프레임 수다(넘으면 Warning — 견본과 같다).
constexpr uint32 PendingRenameMaxFrames = 8;
// 게임 도중에는 다시 만드는 데 든 시간의 이 배만큼 쉰 뒤에 다시 만든다. 큰 World에서도 목록이
// 프레임 시간의 10분의 1을 넘게 쓰지 않는다.
constexpr uint64 GameRebuildRest = 10;

ui::StackSlot OutlinerBarSlot() noexcept {
    return {.before = OutlinerBarPadding.y,
            .after = OutlinerBarPadding.w,
            .crossBefore = OutlinerBarPadding.x,
            .crossAfter = OutlinerBarPadding.z};
}

} // namespace

OutlinerView::OutlinerView(Allocator& allocator, EditorLevelSession& session,
                           EditorWorldSource& worldSource, SharedPtr<ui::TextShaper> shaper,
                           EditorAssetSession* assets) noexcept
    : Element(allocator), allocator_(allocator), session_(session), worldSource_(worldSource),
      assets_(assets), shaper_(Move(shaper)), model_(allocator), emptyButtons_(allocator),
      actorMenu_(allocator), levelScriptEvents_(allocator), classIcons_(allocator),
      deletion_(allocator), syncedActors_(allocator), ownSelection_(allocator),
      collapsed_(allocator), expandedBeforeFilter_(allocator), pendingDuplicates_(allocator) {
}

OutlinerView::~OutlinerView() noexcept {
    frameTimer_.Reset();
    EndVisibilityPaint();
    actorMenu_.CloseEditConfirm();
    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }

    if (settings_) {
        settings_->DisconnectMenu();
    }

    preferences_.Detach();

    StopWatchingDocument();
    if (listening_) {
        worldSource_.RemoveListener(*this);
    }
}

ui::Platform OutlinerView::ClipboardPlatform() noexcept {
    return ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                        .writeClipboardText = &platform::WriteClipboardText};
}

Result<void> OutlinerView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = SharedPtr<OutlinerRowSource>::TryMake(allocator_, *this);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto footer = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto empty = ui::MakePlainLabel(allocator_, shaper_, NoLevelText, ui::NormalFontSize);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!source || !stack || !footer || !empty || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    stack_ = stack.Value();
    footer_ = footer.Value();
    empty_ = empty.Value();
    contextMenu_ = menu.Value();
    contextMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &OutlinerView::MakeContextMenu));
    empty_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto built = BuildCommands();
    if (built) {
        built = BuildTopBar();
    }

    if (built) {
        built = BuildHeader();
    }

    if (built) {
        built = BuildTree();
    }

    if (built) {
        built = BuildFooter();
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = BuildEmptyArea();
    }

    if (built) {
        built = TryAddChild(contextMenu_);
    }

    if (built) {
        built = worldSource_.AddListener(*this);
    }

    if (!built) {
        return built;
    }

    listening_ = true;
    initialized_ = true;
    // 처음은 Item Label 오름차순이다(UE 기본 정렬).
    WarnOutlinerFailure(header_->SetSortMode(OutlinerLabelColumn, ui::ColumnSortMode::Ascending),
                        "show the label sort");
    AttachPreferences();
    WatchDocument();
    levelChangedPending_ = true;
    Rebuild();
    return Result<void>::Success();
}

Result<void> OutlinerView::BuildFooter() noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    auto built = frame.Value()->Construct({.content = footer_,
                                           .padding = OutlinerFooterPadding,
                                           .horizontalAlignment = ui::StackAlignment::Start,
                                           .verticalAlignment = ui::StackAlignment::Center});
    if (built) {
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Header));
    }

    if (built) {
        built = stack_->TryAddSlot(frame.Value(), {});
    }

    return built;
}

Result<void> OutlinerView::BuildTopBar() noexcept {
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, ClipboardPlatform());
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    OutlinerView* self = this;
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto create = MakeCreateFolderButton();
    auto settings = MakeSettingsButton();
    if (!bar || !create || !settings) {
        return Result<void>::Failure(!bar      ? bar.Error()
                                     : !create ? create.Error()
                                               : settings.Error());
    }

    auto ready = search.Value()->Initialize(
        {.hint = OutlinerSearchHintText,
         .fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->ApplyFilter(text); })});
    // 검색 상자 오른쪽이 Create Folder·설정 단추다(UE SSceneOutliner 도구 줄).
    if (ready) {
        ready = bar.Value()->TryAddSlot(search.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .alignment = ui::StackAlignment::Center});
    }

    // 단추는 줄 높이를 채우지 않고 자기 높이로 가운데 놓는다(채우면 그림이 세로로 늘어난다).
    if (ready) {
        ready = bar.Value()->TryAddSlot(create.Value(), {.before = OutlinerCreateFolderGap,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready =
            bar.Value()->TryAddSlot(settings.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = stack_->TryAddSlot(bar.Value(), OutlinerBarSlot());
    }

    if (!ready) {
        return ready;
    }

    createFolder_ = create.Value();
    settings_ = settings.Value();
    search_ = search.Value();
    return Result<void>::Success();
}

Result<void> OutlinerView::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    ui::HeaderRow& row = *header.Value();
    auto ready = row.Initialize(ui::NormalFontSize);
    auto eye = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (ready) {
        ready = eye ? eye.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(
                          OutlinerVisibleIcon, OutlinerVisibilityIconSize))
                    : Result<void>::Failure(eye.Error());
    }

    if (ready) {
        // 머리는 눈 그림이고 이름은 열 메뉴·툴팁이 쓴다(UE Gutter).
        eye.Value()->SetDesiredSize(OutlinerVisibilityIconSize);
        eye.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        auto added = row.AddColumn({.id = "Visibility",
                                    .label = VisibilityColumnText,
                                    .toolTip = VisibilityColumnText,
                                    .sizing = ui::HeaderColumnSizing::Fixed,
                                    .width = OutlinerVisibilityColumnWidth,
                                    .content = eye.Value()});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        auto added = row.AddColumn({.id = "ItemLabel",
                                    .label = LabelColumnText,
                                    .width = OutlinerLabelColumnWeight,
                                    .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        auto added = row.AddColumn(
            {.id = "Type", .label = TypeColumnText, .width = OutlinerTypeColumnWeight});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        ready = stack_->TryAddSlot(header.Value(), {});
    }

    if (!ready) {
        return ready;
    }

    OutlinerView* self = this;
    row.SetCanSelectColumns(true);
    row.SetOnSort(ui::HeaderRow::SortRequest::CreateLambda(
        [self](usize column, ui::ColumnSortMode mode) noexcept { self->ApplySort(column, mode); }));
    // 열 폭·보이기가 바뀌면 행이 칸을 다시 놓는다(행 자리는 그대로라 스스로 다시 놓지 않는다).
    row.SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        if (!self->tree_) {
            return;
        }

        for (usize i = 0; i < self->tree_->RowCount(); ++i) {
            self->tree_->ChildAt(i)->InvalidateArrangement();
        }
    }));
    header_ = header.Value();
    return Result<void>::Success();
}

Result<void> OutlinerView::BuildTree() noexcept {
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *source_);
    auto back = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!tree || !back) {
        return Result<void>::Failure(tree ? back.Error() : tree.Error());
    }

    ui::TreeView& view = *tree.Value();
    auto ready = view.SetRowHeight(OutlinerRowHeight);
    if (ready) {
        // 행이 없는 빈자리와 막대 칸도 행과 같은 바탕이다(UE SSceneOutliner 270행 Recessed).
        ready = back.Value()->Construct({.content = tree.Value()});
    }

    if (ready) {
        ready = back.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Recessed));
    }

    if (ready) {
        ready = stack_->TryAddSlot(back.Value(), ui::Fill(1));
    }

    if (!ready) {
        return ready;
    }

    OutlinerView* self = this;
    view.SetRowStyle(ui::DefaultAlternatingTableRowStyle());
    view.SetHighlightsSelectionAncestors(true);
    view.SetSelectionMode(ui::ListSelectionMode::Multi);
    view.SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [self](ui::SelectionCause cause) noexcept { self->OnTreeSelectionChanged(cause); }));
    // 펼치면 숨어 있던 문서 선택을 트리에 다시 보인다(접을 때 다시 채움이 뺀다 — 세부 11).
    view.SetOnExpansionChanged(
        Delegate<void(uint64, bool)>::CreateLambda([self](uint64, bool expanded) noexcept {
            if (expanded && !self->rebuildPending_) {
                self->SyncTreeSelection();
            }
        }));
    view.SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [self](uint64 key, const ui::PointerEvent& event) noexcept {
            return self->BeginRowDrag(key, event);
        }));
    view.SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda(
        [self](uint64 key) noexcept { self->OnItemDoubleClicked(key); }));
    tree_ = tree.Value();
    // 막대 칸만큼 열 머리 오른쪽을 비워 머리와 행 칸을 맞춘다(UE SetAssociatedVerticalScrollBar).
    tree_->SetHeaderRow(header_);
    return Result<void>::Success();
}

ui::TreeView* OutlinerView::Tree() const noexcept {
    return tree_.Get();
}

ui::HeaderRow* OutlinerView::Header() const noexcept {
    return header_.Get();
}

ui::SearchBox* OutlinerView::Search() const noexcept {
    return search_.Get();
}

ui::MenuAnchor* OutlinerView::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

void OutlinerView::OnWorldReleasing(EditorWorldSource&) noexcept {
    // 칠하던 기록은 World를 놓는 쪽이 취소한다.
    paint_.Reset();
    visibilitySortPending_ = false;
    // 앞 World에 대한 물음이다.
    actorMenu_.CloseEditConfirm();
    deletion_.Close();
    StopWatchingDocument();
    releasedTryout_ = ShowsTryout();
    RememberCollapsed();
}

void OutlinerView::OnWorldChanged(EditorWorldSource&) noexcept {
    pendingFolder_.Reset();
    pendingDuplicates_.Clear();
    pendingRename_.Reset();
    pendingExpand_.Reset();
    pendingReveal_.Reset();
    // 트리에만 있던 고름은 앞 레벨의 것이다.
    syncedActors_.Clear();
    ownSelection_.Clear();
    WarnOutlinerFailure(model_.KeepFolders({}), "forget the new folders");
    WatchHoverExpand(OutlinerNoItem);
    // 편집 World와 게임 World를 오가면 접힘과 스크롤을 지킨다. 게임이 맵을 옮겨도 편집 World의
    // 접힘은 남는다. 다른 레벨을 열면 새로 시작한다.
    worldSwitched_ = releasedTryout_ || ShowsTryout();
    if (!worldSwitched_) {
        collapsed_.Clear();
    }

    gameRebuildPending_ = false;
    nextGameRebuild_ = 0;
    WatchDocument();
    ScheduleRebuild(true);
}

void OutlinerView::OnWorldAdvanced(EditorWorldSource&, bool structureChanged) noexcept {
    if (structureChanged || gameRebuildPending_) {
        ScheduleGameRebuild();
    }
}

void OutlinerView::ScheduleGameRebuild() noexcept {
    gameRebuildPending_ = true;
    if (rebuildPending_) {
        return;
    }

    // 탭이 숨어 있으면 다시 보일 때까지 미룬다(게임 프레임마다 다시 묻는다).
    if (auto started = StartFrameWork(); !started && started.Error() != ErrorCode::NotReady) {
        Log::Warning(LogLevelEditor,
                     "The Outliner could not schedule listing the game actors ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

bool OutlinerView::ShowsTryout() const noexcept {
    return worldView_ != nullptr && worldView_->ShowsTryout();
}

bool OutlinerView::AllowsStructure() const noexcept {
    return Target().AllowsStructure();
}

void OutlinerView::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    // 게임 World에서는 값만 바뀐다. 끌어서 고치는 동안 큰 목록을 프레임마다 다시 만들지 않는다.
    if (ShowsTryout()) {
        ScheduleGameRebuild();
    } else {
        ScheduleRebuild(false);
    }
}

void OutlinerView::OnActorListChanged(const EditDocument&) noexcept {
    ScheduleRebuild(false);
}

void OutlinerView::OnSelectionChanged(const SelectionSet&, const SelectionEvent& event) noexcept {
    // Outliner가 보낸 선택은 트리가 이미 보인다 — 트리에만 있는 고름(World 줄·폴더)을 남긴다.
    if (applyingSelection_) {
        RememberSyncedActors();
    }

    // 다시 만들기가 밀려 있으면 그때 맞춘다(모델이 아직 앞 상태다).
    if (!rebuildPending_) {
        SyncTreeSelection();
    }

    // 밖에서 바뀐 선택(배치·다른 보기·Undo)이면 다시 만든 뒤 마지막 고른 항목을 보이게 굴린다(UE
    // SSceneOutliner::OnLevelSelectionChanged → ScrollItemIntoView, 36장 36.3절 17).
    // 게임이 고른 Actor를 지워 선택에서 빠진 것은 사용자가 고른 것이 아니다.
    if (applyingSelection_ || event.cause == SelectionCause::Prune) {
        return;
    }

    // 화면 트리에 붙지 않았으면(탭 숨김) 요청을 남긴다 — 다음 프레임 일·FlushRebuild가 한다(UE도
    // 요청으로 남긴다).
    revealSelectionPending_ = true;
    if (auto started = StartFrameWork(); !started && started.Error() != ErrorCode::NotReady) {
        Log::Warning(LogLevelEditor,
                     "The Outliner could not schedule showing the selection ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

void OutlinerView::StopWatchingDocument() noexcept {
    if (document_ == nullptr) {
        return;
    }

    if (watchingSelection_) {
        document_->Selection().RemoveListener(*this);
        watchingSelection_ = false;
    }

    document_->RemoveListener(*this);
    document_ = nullptr;
}

void OutlinerView::WatchDocument() noexcept {
    StopWatchingDocument();
    WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        return;
    }

    if (auto added = document->AddListener(*this); !added) {
        // 구독 없이는 편집이 Outliner에 닿지 않는다 — 레벨 바뀜에서 다시 한다.
        Log::Warning(LogLevelEditor,
                     "The Outliner could not watch the level document; edits will not refresh it "
                     "({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    document_ = document;
    if (auto added = document->Selection().AddListener(*this); !added) {
        Log::Warning(LogLevelEditor,
                     "The Outliner could not watch the level selection; other views' selection "
                     "will show after the next edit ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    watchingSelection_ = true;
}

Result<void> OutlinerView::StartFrameWork() noexcept {
    if (frameTimer_) {
        return Result<void>::Success();
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { RunFrameWork(); }));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    frameTimer_ = Move(timer.Value());
    return Result<void>::Success();
}

void OutlinerView::RunFrameWork() noexcept {
    if (rebuildPending_ ||
        (gameRebuildPending_ && platform::MonotonicTicks() >= nextGameRebuild_)) {
        Rebuild();
    }

    RunPendingExpand();

    RunSelectionReveal();

    RunPendingFolder();

    RunPendingDuplicates();

    if (pendingRename_) {
        // 행은 다시 채운 뒤의 배치에서 생긴다 — 그때까지 프레임마다 본다.
        OutlinerRow* row = tree_ && !tree_->IsRefreshPending() ? RowFor(*pendingRename_) : nullptr;
        if (row != nullptr) {
            pendingRename_.Reset();
            row->Label()->EnterEditingMode(pendingRenameUser_);
        } else if (++pendingRenameFrames_ > PendingRenameMaxFrames) {
            Log::Warning(LogLevelEditor, "Outliner item {Key} has no visible row to rename",
                         *pendingRename_);
            pendingRename_.Reset();
        }
    }

    // 타이머 콜백 안에서 토큰을 놓아도 된다(다음 프레임부터 멈춘다).
    if (!rebuildPending_ && !pendingReveal_ && !pendingExpand_ && !pendingRename_ &&
        !pendingFolder_ && pendingDuplicates_.IsEmpty() && !revealSelectionPending_ &&
        !gameRebuildPending_) {
        frameTimer_.Reset();
    }
}

void OutlinerView::ScheduleRebuild(bool levelChanged) noexcept {
    rebuildPending_ = true;
    levelChangedPending_ = levelChangedPending_ || levelChanged;
    auto started = StartFrameWork();
    if (started) {
        return;
    }

    // 화면 트리에 붙지 않았으면(탭 숨김) 합칠 프레임이 없다 — 바로 다시 만든다.
    if (started.Error() != ErrorCode::NotReady) {
        Log::Warning(LogLevelEditor,
                     "The Outliner could not defer its rebuild; rebuilding now ({Error})",
                     ErrorCodeName(started.Error()));
    }

    Rebuild();
}

void OutlinerView::FlushRebuild() noexcept {
    if (rebuildPending_ || gameRebuildPending_) {
        Rebuild();
    }

    RunPendingExpand();
    RunSelectionReveal();
    RunPendingFolder();
    RunPendingDuplicates();
}

void OutlinerView::Rebuild() noexcept {
    const bool levelChanged = levelChangedPending_;
    rebuildPending_ = false;
    gameRebuildPending_ = false;
    levelChangedPending_ = false;
    if (!tree_) {
        return;
    }

    const uint64 started = platform::MonotonicTicks();

    World* world = worldSource_.GetWorld();
    const bool open = world != nullptr && worldSource_.IsOpen();
    if (open) {
        String levelName(allocator_);
        LevelName(levelName);
        const World* editWorld = ShowsTryout() ? worldView_->EditorSource().GetWorld() : nullptr;
        if (auto rebuilt =
                model_.Rebuild(*world, worldSource_.Level(), levelName.View(), editWorld);
            !rebuilt) {
            Log::Warning(LogLevelEditor, "The Outliner could not list the level actors ({Error})",
                         ErrorCodeName(rebuilt.Error()));
        }
    } else {
        model_.Clear();
    }

    ShowLevel(open);
    tree_->Refresh();
    if (levelChanged || model_.IsFiltering()) {
        // 새 레벨은 모두 펼친다(UE Outliner 처음 펼침), 검색 중이면 맞는 것이 다 보이게 한다.
        WarnOutlinerFailure(tree_->ExpandAll(), "expand the actors");
    }

    if (levelChanged) {
        // World 줄은 자식이 없어도(빈 레벨) 펼쳐 둔다 — 놓는 Actor가 바로 보인다(UE World 줄
        // 처음 펼침, 41장 41.4절 1). ExpandAll은 자식이 있는 마디만 펼친다.
        WarnOutlinerFailure(tree_->SetExpanded(OutlinerWorldItemKey, true), "expand the World row");
        if (!worldSwitched_) {
            WarnOutlinerFailure(tree_->SetScrollOffset(0), "scroll to the top");
        } else if (!model_.IsFiltering()) {
            // 검색 중이면 맞는 줄을 접어 가리지 않는다.
            RestoreCollapsed();
        }

        worldSwitched_ = false;
    }

    // 지워진 항목·새 레벨의 선택을 문서 선택으로 맞춘다.
    ExpandPendingParent();
    SyncTreeSelection();
    UpdateFooter();
    const uint64 now = platform::MonotonicTicks();
    nextGameRebuild_ = now + (now - started) * GameRebuildRest;
}

void OutlinerView::RememberCollapsed() noexcept {
    if (!releasedTryout_) {
        collapsed_.Clear();
    }

    // 검색 중의 펼침은 사용자가 정한 것이 아니다.
    if (worldView_ == nullptr || !tree_ || model_.IsFiltering()) {
        return;
    }

    const auto remember = [this](uint64 key) noexcept {
        if (tree_->IsExpanded(key)) {
            (void)collapsed_.Erase(key);
            return true;
        }

        return collapsed_.Add(key).IsOk();
    };
    bool stored = !model_.HasWorldItem() || remember(OutlinerWorldItemKey);
    for (uint32 i = 0; stored && i < model_.ItemCount(); ++i) {
        stored = model_.ChildCount(i) == 0 || remember(model_.Item(i).key);
    }

    if (!stored) {
        Log::Warning(LogLevelEditor, "The Outliner expansion could not be remembered");
        collapsed_.Clear();
    }
}

void OutlinerView::RestoreCollapsed() noexcept {
    for (const uint64 key : collapsed_) {
        if (key == OutlinerWorldItemKey || model_.FindByKey(key) != OutlinerNoItem) {
            WarnOutlinerFailure(tree_->SetExpanded(key, false), "restore a collapsed row");
        }
    }
}

void OutlinerView::ShowLevel(bool open) noexcept {
    const ui::Visibility stack = open ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    // 빈 자리 안의 단추는 누를 수 있어야 하고 자리 자체는 맞음 대상이 아니다(38장 STD207 — UE
    // SVerticalBox 기본 SelfHitTestInvisible).
    const ui::Visibility empty =
        open ? ui::Visibility::Collapsed : ui::Visibility::SelfHitTestInvisible;
    if (stack_->GetVisibility() != stack || emptyArea_->GetVisibility() != empty) {
        stack_->SetVisibility(stack);
        emptyArea_->SetVisibility(empty);
        InvalidateLayout();
    }
}

void OutlinerView::ApplyFilter(StringView query) noexcept {
    if (!tree_) {
        return;
    }

    const bool wasFiltering = model_.IsFiltering();
    if (!wasFiltering && !query.IsEmpty()) {
        // 검색 전 펼침을 기억한다(지우면 되돌린다 — UE와 같다).
        expandedBeforeFilter_.Clear();
        // World 줄도 기억한다(접어 둔 World 줄은 검색 뒤에도 접혀 있다 — 41장 41.4절 1).
        if (tree_->IsExpanded(OutlinerWorldItemKey) &&
            !expandedBeforeFilter_.TryPushBack(OutlinerWorldItemKey)) {
            Log::Warning(LogLevelEditor, "The Outliner expansion could not be remembered");
        }

        for (uint32 i = 0; i < model_.ItemCount(); ++i) {
            const uint64 key = model_.Item(i).key;
            if (tree_->IsExpanded(key) && !expandedBeforeFilter_.TryPushBack(key)) {
                Log::Warning(LogLevelEditor, "The Outliner expansion could not be remembered");
                break;
            }
        }
    }

    if (auto filtered = model_.SetFilter(query); !filtered) {
        WarnOutlinerFailure(filtered, "apply the search");
        return;
    }

    tree_->Refresh();
    if (model_.IsFiltering()) {
        WarnOutlinerFailure(tree_->ExpandAll(), "expand the matching actors");
    } else if (wasFiltering) {
        tree_->CollapseAll();
        for (const uint64 key : expandedBeforeFilter_) {
            WarnOutlinerFailure(tree_->SetExpanded(key, true), "restore an expanded actor");
        }
    }

    WarnOutlinerFailure(tree_->SetScrollOffset(0), "scroll to the top");
    // 검색으로 보이게 된 선택 항목을 표시한다.
    SyncTreeSelection();
    UpdateFooter();
}

void OutlinerView::ApplySort(usize column, ui::ColumnSortMode mode) noexcept {
    if (column != OutlinerVisibilityColumn && column != OutlinerLabelColumn &&
        column != OutlinerTypeColumn) {
        return;
    }

    const OutlinerSortColumn sortColumn =
        column == OutlinerVisibilityColumn ? OutlinerSortColumn::Visibility
        : column == OutlinerTypeColumn     ? OutlinerSortColumn::Type
                                           : OutlinerSortColumn::Label;
    WarnOutlinerFailure(model_.SetSort(sortColumn, mode != ui::ColumnSortMode::Descending),
                        "sort the actors");
    WarnOutlinerFailure(
        header_->SetSortMode(OutlinerVisibilityColumn,
                             column == OutlinerVisibilityColumn ? mode : ui::ColumnSortMode::None),
        "show the visibility sort");
    WarnOutlinerFailure(header_->SetSortMode(OutlinerLabelColumn, column == OutlinerLabelColumn
                                                                      ? mode
                                                                      : ui::ColumnSortMode::None),
                        "show the label sort");
    WarnOutlinerFailure(header_->SetSortMode(OutlinerTypeColumn, column == OutlinerTypeColumn
                                                                     ? mode
                                                                     : ui::ColumnSortMode::None),
                        "show the type sort");
    tree_->Refresh();
}

void OutlinerView::UpdateFooter() noexcept {
    if (!footer_ || !tree_) {
        return;
    }

    footerCounts_ = model_.CountActors();
    footerSelected_ = 0;
    for (const uint64 key : tree_->SelectedKeys()) {
        footerSelected_ += model_.IsActor(model_.FindByKey(key)) ? 1u : 0u;
    }

    const auto shown = static_cast<int64>(footerCounts_.shown);
    const auto total = static_cast<int64>(footerCounts_.total);
    const auto selected = static_cast<int64>(footerSelected_);
    Text text;
    // 거른 결과가 있으면 초록, 없으면 빨강이다(UE FActorBrowsingMode::GetStatusTextColor).
    ui::ColorRef color{ui::ColorSource::Foreground};
    if (model_.IsFiltering()) {
        color = ui::ColorRef::FromTheme(shown == 0 ? ui::ThemeSlot::AccentRed
                                                   : ui::ThemeSlot::AccentGreen);
    }

    footer_->SetColor(color);
    if (!model_.IsFiltering()) {
        text = selected == 0
                   ? Text::Format(FooterText, {{"Count", shown}})
                   : Text::Format(FooterSelectedText, {{"Count", shown}, {"Selected", selected}});
    } else if (shown == 0) {
        text = Text::Format(FooterNoMatchText, {{"Total", total}});
    } else if (selected != 0) {
        text = Text::Format(FooterShowingSelectedText,
                            {{"Shown", shown}, {"Total", total}, {"Selected", selected}});
    } else {
        text = Text::Format(FooterShowingText, {{"Shown", shown}, {"Total", total}});
    }

    WarnOutlinerFailure(ui::BindPlainLabel(*footer_, shaper_, text, ui::NormalFontSize),
                        "show the actor count");
}

bool OutlinerView::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    FlushRebuild();
    bool passed = true;
    const auto fail = [&passed](StringView check) noexcept {
        Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
        passed = false;
    };
    const bool open = worldSource_.IsOpen();
    if (open != (stack_->GetVisibility() == ui::Visibility::Visible) ||
        open == (emptyArea_->GetVisibility() != ui::Visibility::Collapsed)) {
        fail("the Outliner shows its tree only while a level is open");
    }

    if (!CheckEmptyArea()) {
        fail("the Outliner empty view has the New Level and Open Level buttons");
    }

    if (!open && model_.ItemCount() != 0) {
        fail("the Outliner lists no actors without a level");
    }

    // 열린 레벨이면 World 줄이 첫 줄이다(41장 41.4절 1).
    if (open != model_.HasWorldItem() ||
        (open && !(tree_->FindIndex(OutlinerWorldItemKey).IsOk() &&
                   tree_->FindIndex(OutlinerWorldItemKey).Value() == 0))) {
        fail("the Outliner shows the World row first while a level is open");
    }

    // 뿌리 Actor는 World 줄의 자식이다(접혀 있으면 보일 행이 없다).
    const bool worldExpanded = tree_->IsExpanded(OutlinerWorldItemKey);
    for (uint32 i = 0; worldExpanded && i < model_.RootCount(); ++i) {
        if (!tree_->FindIndex(model_.Item(model_.RootAt(i)).key)) {
            fail("the Outliner tree lists every root actor");
            break;
        }
    }

    if (footerCounts_.total != model_.CountActors().total) {
        fail("the Outliner footer counts every actor of the level");
    }

    // World 줄·폴더 고름은 트리에만 있다(문서 선택과 비교하지 않는다 — 41장 41.4절 3·46.5절).
    Array<uint64> wanted(allocator_);
    usize treeActorKeys = 0;
    for (const uint64 key : tree_->SelectedKeys()) {
        const uint32 index = model_.FindByKey(key);
        treeActorKeys += model_.IsActor(index) || model_.IsLevelScript(index) ? 1u : 0u;
    }

    bool same = DocumentSelectionKeys(wanted) && wanted.Size() == treeActorKeys;
    for (usize i = 0; same && i < wanted.Size(); ++i) {
        same = tree_->IsSelected(wanted[i]);
    }

    if (!same) {
        fail("the Outliner tree shows the level selection");
    }

    if (!contextMenu_) {
        fail("the Outliner has a context menu");
    } else {
        passed = CheckContextMenu() && passed;
    }

    // 레벨 흐름(STD70)은 콘텐츠를 만드므로 self-test 프로젝트에서만 한다(23장 STD58과 같다).
    if (context.scratchProject) {
        passed = CheckLevelFlow(context) && passed;
    } else {
        Log::Info(LogLevelEditor, "The Outliner level checks are skipped on a user project");
    }

    return passed;
}

Vec2 OutlinerView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> OutlinerView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    Result<void> arranged = Result<void>::Success();
    if (stack_->GetVisibility() != ui::Visibility::Collapsed) {
        arranged =
            stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    } else {
        // 안내 글·단추는 가운데에 둔다(UE SSceneOutliner 빈 목록 글).
        // 폭은 모두 준다. 좁으면 단추가 줄을 바꾼다.
        const Vec2 size{geometry.size.x, emptyArea_->MeasureForWidth(geometry.size.x).y};
        arranged = emptyArea_->ArrangeIfNeeded(
            geometry.MakeChild(size, {1, 0, 0, 1, 0, (geometry.size.y - size.y) * 0.5f}, {}, {}));
    }

    // 문맥 메뉴 자리 anchor는 원점에 크기 0이다(지점은 OpenAt이 준다 — UiToolkit 26.9절).
    if (arranged) {
        arranged =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

Result<void> OutlinerView::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    if (!tree_) {
        return Result<void>::Success();
    }

    return areaHint_.Paint(list, layer, tree_->GetGeometry());
}

void OutlinerView::ApplyStyles(const ui::UiHostServices& host) noexcept {
    areaHint_.ApplyStyles(host);
    ApplyEmptySpacing(host.Metric(ui::CustomDialogButtonGapMetric));
}

} // namespace rocks::editor
