#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionCommands.h"

#include "../EditorAnimationLog.h"
#include "../Curves/AnimationCurveCommands.h"
#include "../Events/AnimationEventCommands.h"
#include "../Events/AnimationEventEditing.h"
#include "../Preview/AnimationPreviewCommands.h"
#include "../Preview/AnimationPreviewKind.h"
#include "../Preview/AnimationPreviewMeshBar.h"
#include "../Preview/AnimationSkeletonCommands.h"
#include "../Timeline/AnimationTimelineTrackArea.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEdits.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "AnimationCompositionRows.h"
#include "AnimationCompositionTracks.h"
#include "../Timeline/AnimationTimelineRowSource.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/TrackHit.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Commands.h>

// 단축키와 트랙의 처리기다. 메뉴와 팝업의 내용은 AnimationCompositionCommandsMenu.cpp에 있다.
namespace rocks::editor {

namespace animation_composition_commands {

constexpr Guid TimelineCommands[] = {GenericCutCommand,    GenericCopyCommand,
                                     GenericPasteCommand,  GenericDuplicateCommand,
                                     GenericDeleteCommand, GenericRenameCommand};
constexpr Guid EditorOwnCommands[] = {AnimationCompositionZoomToFitCommand};

constexpr TextLiteral CategoryText =
    Loc("AnimationCompositionEditor.Commands.Category", "Animation Composition Editor");
constexpr TextLiteral ZoomToFitText =
    Loc("AnimationCompositionEditor.Commands.ZoomToFit", "Zoom to Fit");
constexpr TextLiteral ZoomToFitToolTip =
    Loc("AnimationCompositionEditor.Commands.ZoomToFitToolTip",
        "Shows the selected items, or the whole composition if nothing is selected.");
constexpr TextLiteral MixedKindsText =
    Loc("AnimationCompositionEditor.Edit.MixedKinds", "Select only events or only segments.");

} // namespace animation_composition_commands

Result<void> DefineAnimationCompositionCommands(ui::CommandSet& set,
                                                Allocator& allocator) noexcept {
    using namespace animation_composition_commands;
    const Text category(CategoryText);
    auto defined =
        set.Add(AnimationCompositionZoomToFitCommand, Text(ZoomToFitText), Text(ZoomToFitToolTip),
                {.primary = {.key = input::Key::F}, .secondary = {}}, category);
    if (defined) {
        defined = DefineAnimationPreviewMeshCommand(
            set, AnimationCompositionApplyPreviewMeshCommand, category);
    }

    if (defined) {
        defined =
            DefineAnimationSkeletonCommands(set, AnimationCompositionEditorCommandDomain, category);
    }

    return defined
               ? DefineAnimationPreviewCommands(set, AnimationCompositionEditorCommandDomain,
                                                AnimationPreviewKind::Timeline, category, allocator)
               : Move(defined);
}

AnimationCompositionCommands::AnimationCompositionCommands(Allocator& allocator) noexcept
    : allocator_(allocator), segments_(allocator, workspace_), sections_(allocator, workspace_),
      slots_(allocator, *this, workspace_) {
}

AnimationCompositionCommands::~AnimationCompositionCommands() noexcept {
    Release();
}

Result<void> AnimationCompositionCommands::Start(StartArgs&& args) noexcept {
    if (!args.workspace.IsReady() || args.workspace.timeline->TrackArea().Menu() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (workspace_.IsReady()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    workspace_ = Move(args.workspace);
    browsing_ = args.browsing;
    openAsset_ = Move(args.openAsset);
    browseAsset_ = Move(args.browseAsset);
    openParent_ = Move(args.openParent);
    browseParent_ = Move(args.browseParent);
    auto made = StartEvents();
    made = made ? StartCurves(Move(args.editCurve)) : Move(made);
    made = made ? MakeLists(args.shell) : Move(made);
    if (!made) {
        Release();
        return made;
    }

    AttachHandlers();
    return Result<void>::Success();
}

Result<void> AnimationCompositionCommands::StartEvents() noexcept {
    events_.Reset();
    auto made = SharedPtr<AnimationEventCommands>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    events_ = Move(made.Value());
    return events_->Start({.editing = workspace_.eventEditing,
                           .tracks = workspace_.eventTracks,
                           .rows = workspace_.rows,
                           .packages = workspace_.packages,
                           .timeline = workspace_.timeline,
                           .shaper = workspace_.shaper,
                           .platform = workspace_.platform,
                           .onNotice = MakeNotice()});
}

Result<void>
AnimationCompositionCommands::StartCurves(Delegate<void(uint32)>&& editCurve) noexcept {
    curves_.Reset();
    auto made = SharedPtr<AnimationCurveCommands>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    curves_ = Move(made.Value());
    return curves_->Start({.editing = workspace_.curveEditing,
                           .tracks = workspace_.curveTracks,
                           .rows = workspace_.rows,
                           .packages = workspace_.packages,
                           .timeline = workspace_.timeline,
                           .shaper = workspace_.shaper,
                           .platform = workspace_.platform,
                           .editCurve = Move(editCurve),
                           .onNotice = MakeNotice()});
}

Delegate<void(const Text&)> AnimationCompositionCommands::MakeNotice() noexcept {
    return Delegate<void(const Text&)>::CreateLambda(
        [weak = WeakFromThis()](const Text& reason) noexcept {
            if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                self->workspace_.onNotice.ExecuteIfBound(reason);
            }
        });
}

void AnimationCompositionCommands::Release() noexcept {
    if (workspace_.timeline) {
        workspace_.timeline->Lanes().SetOnRightClick({});
        workspace_.timeline->Lanes().SetOnDoubleClick({});
        workspace_.timeline->TrackArea().SetOnKey({});
        workspace_.timeline->TrackArea().SetMenuFactory({});
        workspace_.tracks->SetRowMenu({});
    }

    if (events_) {
        // 이벤트의 명령 안에서 놓을 수 있어 객체는 둔다.
        events_->Release();
    }

    if (curves_) {
        curves_->Release();
    }

    slots_.CancelQuestion();

    // 이 처리기들 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    openAsset_.Unbind();
    browseAsset_.Unbind();
    openParent_.Unbind();
    browseParent_.Unbind();
    workspace_.onNotice.Unbind();
    workspace_.openSlotManager.Unbind();
    workspace_.timeline.Reset();
    workspace_.shaper.Reset();
    workspace_.edits = nullptr;
    workspace_.tracks = nullptr;
    workspace_.eventEditing = nullptr;
    workspace_.eventTracks = nullptr;
    workspace_.curveEditing = nullptr;
    workspace_.curveTracks = nullptr;
    workspace_.rows = nullptr;
    workspace_.packages = nullptr;
    workspace_.platform = {};
    browsing_ = nullptr;
}

// ---- 명령 목록 ----

Result<SharedPtr<ui::CommandList>>
AnimationCompositionCommands::MakeList(const ui::CommandSet& set, const EditorCommands& shell,
                                       Span<const Guid> commands, bool isMenu) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, set, shell.Bindings());
    if (!list) {
        return list;
    }

    const WeakPtr<AnimationCompositionCommands> weak = WeakFromThis();
    for (const Guid& command : commands) {
        auto mapped = list.Value()->Map(
            command, {.execute = Delegate<void()>::CreateLambda([weak, command, isMenu]() noexcept {
                          if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                              self->Run(command, isMenu);
                          }
                      }),
                      .canExecute = Delegate<bool()>::CreateLambda([weak, command]() noexcept {
                          const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                          return self && self->CanRun(command);
                      }),
                      .describe = Delegate<Text()>::CreateLambda([weak, command]() noexcept {
                          const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                          return self ? self->DescribeCommand(command) : Text();
                      })});
        if (!mapped) {
            return Made::Failure(mapped.Error());
        }
    }

    return list;
}

Result<void> AnimationCompositionCommands::MakeLists(const EditorCommands* shell) noexcept {
    using namespace animation_composition_commands;
    // 다시 시작한 것이면 앞의 셸의 목록이 남아 있다. 놓을 때는 실행 중일 수 있어 두었다.
    keys_.Reset();
    menuCommands_.Reset();
    editorKeys_.Reset();
    const ui::CommandSet* const generic =
        shell != nullptr ? shell->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogEditorAnimation,
                     "The animation composition editor has no {Set} command set; the keys and menu "
                     "commands of segments and sections are unavailable",
                     GenericCommandSetName);
    } else {
        auto keys = MakeList(*generic, *shell, TimelineCommands, false);
        auto menu = keys ? MakeList(*generic, *shell, TimelineCommands, true) : Move(keys);
        if (!keys || !menu) {
            return Result<void>::Failure(!keys ? keys.Error() : menu.Error());
        }

        keys_ = Move(keys.Value());
        menuCommands_ = Move(menu.Value());
    }

    const ui::CommandSet* const own =
        shell != nullptr ? shell->FindSet(AnimationCompositionEditorCommandSetName) : nullptr;
    if (own == nullptr) {
        Log::Warning(LogEditorAnimation,
                     "The animation composition editor has no {Set} command set; Zoom to Fit is "
                     "unavailable",
                     AnimationCompositionEditorCommandSetName);
        return Result<void>::Success();
    }

    auto keys = MakeList(*own, *shell, EditorOwnCommands, false);
    if (!keys) {
        return Result<void>::Failure(keys.Error());
    }

    editorKeys_ = Move(keys.Value());
    return Result<void>::Success();
}

void AnimationCompositionCommands::AttachHandlers() noexcept {
    // 처리기가 창을 닫아 이 객체를 놓을 수 있다.
    const WeakPtr<AnimationCompositionCommands> weak = WeakFromThis();
    AnimationTimelineTrackArea& area = workspace_.timeline->TrackArea();
    ui::TrackLaneView& lanes = workspace_.timeline->Lanes();
    area.SetOnKey(AnimationTimelineTrackArea::KeyHandler::CreateLambda(
        [weak](const ui::KeyEvent& key) noexcept {
            const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
            return self && self->OnKey(key);
        }));
    area.SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateLambda([weak]() noexcept {
        const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
        return self ? self->MakePopup()
                    : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }));
    lanes.SetOnRightClick(ui::TrackLaneView::ClickHandler::CreateLambda(
        [weak](const ui::PointerEvent& event, double time, const ui::TrackHit& hit) noexcept {
            if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                self->OnRightClick(event, time, hit);
            }
        }));
    lanes.SetOnDoubleClick(ui::TrackLaneView::ClickHandler::CreateLambda(
        [weak](const ui::PointerEvent& event, double, const ui::TrackHit& hit) noexcept {
            if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                self->OnDoubleClick(event, hit);
            }
        }));
    workspace_.tracks->SetRowMenu(AnimationCompositionRowMenu::CreateLambda(
        [weak](uint32 track, ui::MenuBuilder& menu) noexcept {
            if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                self->Slots().FillTrackMenu(menu, track);
            }

            return Result<void>::Success();
        }));
}

Text AnimationCompositionCommands::DescribeCommand(Guid command) const noexcept {
    const bool copies = command == GenericCutCommand || command == GenericCopyCommand ||
                        command == GenericDuplicateCommand;
    if (!copies || !workspace_.IsReady()) {
        return Text();
    }

    return FindCopiedKind() == CopiedKind::Both
               ? Text(animation_composition_commands::MixedKindsText)
               : segments_.CopyProblem();
}

AnimationCompositionCommands::CopiedKind
AnimationCompositionCommands::FindCopiedKind() const noexcept {
    const AnimationCompositionSelection picked =
        ReadAnimationCompositionSelection(workspace_, allocator_);
    if (picked.events.IsEmpty()) {
        return picked.segments.IsEmpty() ? CopiedKind::None : CopiedKind::Segments;
    }

    return picked.segments.IsEmpty() ? CopiedKind::Events : CopiedKind::Both;
}

bool AnimationCompositionCommands::CanRun(Guid command) const noexcept {
    if (!workspace_.IsReady()) {
        return false;
    }

    const bool copies = command == GenericCutCommand || command == GenericCopyCommand ||
                        command == GenericDuplicateCommand;
    const CopiedKind kind = copies ? FindCopiedKind() : CopiedKind::None;
    if (kind == CopiedKind::Both) {
        return false;
    }

    const bool isEvents = kind == CopiedKind::Events;
    if (command == GenericCopyCommand) {
        return isEvents ? events_->CanCopy() : segments_.CanCopy();
    }

    if (command == GenericCutCommand) {
        return isEvents ? events_->CanCut() : segments_.CanCut();
    }

    if (command == GenericPasteCommand) {
        return segments_.CanPaste() || events_->CanPaste();
    }

    if (command == GenericDuplicateCommand) {
        return isEvents ? events_->CanDuplicate() : segments_.CanDuplicate();
    }

    if (command == GenericDeleteCommand) {
        // 섹션 하나뿐이면 남겨야 하므로 지울 것이 없다.
        return segments_.CanRemove() || sections_.CanRemove() || events_->CanRemove();
    }

    if (command == GenericRenameCommand) {
        // 줄의 이름은 화면이 칸을 연다. 고칠 수 있는지는 소스가 정한다.
        return workspace_.timeline->CanRenamePressedRow() ||
               (workspace_.edits->CanEdit() && sections_.OnlySelected().HasValue());
    }

    return command == AnimationCompositionZoomToFitCommand;
}

void AnimationCompositionCommands::Run(Guid command, bool fromMenu) noexcept {
    if (!CanRun(command)) {
        return;
    }

    // 알림이 이 객체를 놓을 수 있다.
    const SharedPtr<AnimationEventCommands> events = events_;
    const bool isEvents = FindCopiedKind() == CopiedKind::Events;
    if (command == GenericCopyCommand) {
        (void)(isEvents ? events->Copy() : segments_.Copy());
    } else if (command == GenericCutCommand) {
        isEvents ? events->Cut() : segments_.Cut();
    } else if (command == GenericPasteCommand) {
        Paste(fromMenu);
    } else if (command == GenericDuplicateCommand) {
        isEvents ? events->Duplicate() : segments_.Duplicate();
    } else if (command == GenericDeleteCommand) {
        RemoveSelected();
    } else if (command == GenericRenameCommand) {
        if (!fromMenu && workspace_.timeline->CanRenamePressedRow()) {
            workspace_.timeline->RenameRow(workspace_.timeline->PressedRow());
        } else {
            AskSectionName(fromMenu);
        }
    } else {
        ZoomToSelection();
    }
}

void AnimationCompositionCommands::Paste(bool fromMenu) noexcept {
    // 무엇을 붙일지는 클립보드의 글이 정한다.
    if (segments_.CanPaste()) {
        segments_.Paste(fromMenu ? Optional<AnimationCompositionPasteSpot>(
                                       AnimationCompositionPasteSpot{spot_.track, spot_.time})
                                 : Optional<AnimationCompositionPasteSpot>());
        return;
    }

    AnimationEventPasteSpot spot{.track = spot_.eventTrack, .time = spot_.time};
    if (!fromMenu) {
        // 마지막에 누른 줄이 지워졌거나 이벤트의 줄이 아니면 첫 트랙이다.
        const ui::TrackItemId row = workspace_.timeline->LastPressedRow();
        const bool isTrack = KindOfTrackItem(row) == AnimationTimelineItemKind::EventTrack &&
                             workspace_.eventEditing->FindTrack(NumberOfTrackItem(row));
        spot.track = isTrack ? Optional<uint32>(NumberOfTrackItem(row)) : Optional<uint32>();
        spot.time = workspace_.timeline->CurrentTime();
    }

    const SharedPtr<AnimationEventCommands> events = events_;
    events->Paste(spot);
}

// ---- 화면의 처리기 ----

bool AnimationCompositionCommands::OnKey(const ui::KeyEvent& key) noexcept {
    if (!workspace_.IsReady() || workspace_.timeline->TrackArea().Menu()->IsOpen()) {
        return false;
    }

    if (workspace_.timeline->Lanes().IsDragging()) {
        // 끄는 동안에는 취소만 트랙이 받는다.
        return key.input.key != input::Key::Escape;
    }

    for (const SharedPtr<ui::CommandList>& list : {keys_, editorKeys_}) {
        if (!list) {
            continue;
        }

        if (list->Process(key.chord, key.input.repeat)) {
            return true;
        }

        // 꺼진 명령의 키가 트랙으로 흘러가면 트랙의 다른 동작(Ctrl+D의 선택 해제)이 된다.
        const auto bound = list->Bindings().FindByChord(key.chord, list->Definitions());
        if (bound && list->IsMapped(bound->command)) {
            return true;
        }
    }

    return false;
}

void AnimationCompositionCommands::OnRightClick(const ui::PointerEvent& event, double time,
                                                const ui::TrackHit& hit) noexcept {
    if (!workspace_.IsReady()) {
        return;
    }

    const Optional<usize> lane = workspace_.timeline->Lanes().FindLane(event.position);
    spot_ = {.position = event.position,
             .user = event.userId,
             .time = math::Max(time, 0.0),
             .item = hit.id,
             .track =
                 lane ? FindAnimationCompositionTrack(*workspace_.rows, *lane) : Optional<uint32>(),
             .eventTrack = lane ? FindAnimationCompositionEventTrack(*workspace_.rows, *lane)
                                : Optional<uint32>(),
             .curve = lane ? FindAnimationCompositionCurve(*workspace_.rows, *lane)
                           : Optional<uint32>()};
    OpenPopup(Popup::Menu, spot_.position, spot_.user);
}

void AnimationCompositionCommands::OnDoubleClick(const ui::PointerEvent& event,
                                                 const ui::TrackHit& hit) noexcept {
    if (!workspace_.IsReady()) {
        return;
    }

    // 커브 줄에는 항목이 없다.
    const Optional<usize> lane = workspace_.timeline->Lanes().FindLane(event.position);
    const Optional<uint32> curve =
        lane ? FindAnimationCompositionCurve(*workspace_.rows, *lane) : Optional<uint32>();
    if (curve) {
        const SharedPtr<AnimationCurveCommands> curves = curves_;
        curves->Edit(*curve);
        return;
    }

    if (KindOfTrackItem(hit.id) != AnimationTimelineItemKind::Segment) {
        return;
    }

    const auto at = workspace_.edits->FindSegment(NumberOfTrackItem(hit.id));
    const AssetId clip = at ? workspace_.edits->SegmentClip(at->track, at->segment) : AssetId{};
    if (!clip.IsNull()) {
        openAsset_.ExecuteIfBound(clip);
    }
}

void AnimationCompositionCommands::OpenPopup(Popup popup, Vec2 position, uint32 user) noexcept {
    popup_ = popup;
    if (auto opened = workspace_.timeline->TrackArea().OpenMenu(position, user); !opened) {
        Log::Warning(LogEditorAnimation, "The menu of the timeline could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

// ---- 명령 ----

void AnimationCompositionCommands::RemoveSelected() noexcept {
    if (auto removed = workspace_.timeline->Lanes().DeleteSelected(); !removed) {
        // 고치지 못한 까닭은 edits가 알린다.
        Log::Warning(LogEditorAnimation,
                     "The selected timeline items could not be deleted: "
                     "{Error}",
                     ErrorCodeName(removed.Error()));
    }
}

void AnimationCompositionCommands::ZoomToSelection() noexcept {
    Optional<Interval<double>> range;
    ui::TrackItem item;
    workspace_.timeline->Lanes().ForEachSelected([&](ui::TrackItemId id) noexcept {
        if (!workspace_.rows->FindItem(id, item)) {
            return;
        }

        const double end = math::Max(item.start, item.end);
        range =
            range ? Interval<double>(math::Min(range->min, item.start), math::Max(range->max, end))
                  : Interval<double>(item.start, end);
    });
    if (!range) {
        workspace_.timeline->ZoomToFit();
    } else if (range->max > range->min) {
        workspace_.timeline->ZoomTo(*range);
    } else {
        // 섹션 하나는 길이가 없다. 확대하지 않고 보이게만 한다.
        workspace_.timeline->RevealTime(range->min);
    }
}

Vec2 AnimationCompositionCommands::SectionPosition(uint32 number) const noexcept {
    const ui::TrackLaneView& lanes = workspace_.timeline->Lanes();
    const auto box = lanes.NameBox(ToTrackItemId(AnimationTimelineItemKind::Section, number));
    // 이름이 화면 밖이면 트랙의 왼쪽 위다.
    return lanes.GetGeometry().render.Apply(box ? Vec2(box->min.x, box->max.y) : Vec2());
}

void AnimationCompositionCommands::AskSectionName(bool fromMenu) noexcept {
    named_ = sections_.OnlySelected();
    if (named_) {
        OpenPopup(Popup::RenameSection, fromMenu ? spot_.position : SectionPosition(*named_),
                  fromMenu ? spot_.user : 0);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
