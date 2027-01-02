#pragma once

#include "../Private/Composition/AnimationCompositionCommands.h"
#include "../Private/Composition/AnimationCompositionDropTarget.h"
#include "../Private/Composition/AnimationCompositionCurveEditing.h"
#include "../Private/Composition/AnimationCompositionEventEditing.h"
#include "../Private/Composition/AnimationCompositionRows.h"
#include "../Private/Composition/AnimationCompositionTracks.h"
#include "../Private/Curves/AnimationCurveTracks.h"
#include "../Private/Details/AnimationNamePicker.h"
#include "../Private/Events/AnimationEventTracks.h"
#include "../Private/Timeline/AnimationTimelineRowStack.h"
#include "../Private/Timeline/AnimationTimelineTrackArea.h"
#include "../Private/Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEditorTestBench.h"

#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 실제 컴포지션 에셋에 타임라인 화면, 명령, 끌어 놓기를 이은 장면이다(Docs/Design/
// AnimationComposition 13.14.6, 13.14.7절). 창이 이 부품들을 잇는 순서와 같다.
namespace rocks::editor::animation_composition_commands_test_support {

using namespace animation_composition_editor_test_support;
using Kind = AnimationTimelineItemKind;

// 줄의 번호다: 머리, DefaultSlot, UpperBody, Events 머리, Combat, Curves 머리.
inline constexpr usize Header = 0;
inline constexpr usize Base = 1;
inline constexpr usize Upper = 2;
inline constexpr usize EventsHeader = 3;
inline constexpr usize Combat = 4;
inline constexpr usize CurvesHeader = 5;

struct CommandsBench {
    CommandsBench() noexcept
        : ownSet(screen.allocator), shell(screen.allocator), tracks(assets.edits),
          eventEditing(assets.edits), eventTracks(eventEditing), curveEditing(assets.edits),
          curveTracks(curveEditing), rows(screen.allocator) {
        TestClipboard::Get().Reset();
        ready = assets.ready && shell.ready && Make();
    }

    ~CommandsBench() noexcept {
        CloseParts();
        if (view) {
            view->Release();
        }
    }

    bool Make() noexcept {
        Allocator& allocator = screen.allocator;
        auto madeView = SharedPtr<AnimationTimelineView>::TryMake(allocator, allocator);
        auto madeModals = SharedPtr<RecordingModals>::TryMake(allocator, dialogApp);
        auto madeCommands = SharedPtr<AnimationCompositionCommands>::TryMake(allocator, allocator);
        auto madeDrops = SharedPtr<AnimationCompositionDropTarget>::TryMake(allocator, allocator);
        auto own =
            DefineAnimationCompositionCommands(ownSet, allocator)
                ? shell.commands.RegisterSet(AnimationCompositionEditorCommandSetName, ownSet)
                : Result<CommandSetToken>::Failure(ErrorCode::NotReady);
        if (!madeView || !madeModals || !madeCommands || !madeDrops || !own) {
            return false;
        }

        ownToken = Move(own.Value());
        view = madeView.Value();
        modals = madeModals.Value();
        commands = madeCommands.Value();
        drops = madeDrops.Value();
        view->SetOnOptionsChanged(AnimationTimelineView::OptionsHandler::CreateLambda(
            [this](const AnimationTimelineOptions& options) noexcept {
                tracks.SetTimeDisplay(options.display);
                eventTracks.SetTimeDisplay(options.display);
                curveTracks.SetShowsKeys(options.showsCurveKeys);
            }));
        return ConnectAnimationCompositionRows(rows, assets.edits, tracks, eventTracks,
                                               curveTracks) &&
               view->Initialize({.source = &rows,
                                 .listener = &rows,
                                 .shaper = screen.MakeShaper(),
                                 .platform = BlendWindowBench::Clipboard(),
                                 .preferences = &preferences}) &&
               commands->Start(StartArgs()) && drops->Start(Workspace()) && screen.SetRoot(view) &&
               screen.app.SetModalWindowService(modals) &&
               dialogApp.SetModalWindowService(modals) && Refresh();
    }

    AnimationCompositionWorkspace Workspace() noexcept {
        return {.edits = &assets.edits,
                .tracks = &tracks,
                .eventEditing = &eventEditing,
                .eventTracks = &eventTracks,
                .curveEditing = &curveEditing,
                .curveTracks = &curveTracks,
                .rows = &rows,
                .packages = &assets.Packages(),
                .timeline = view,
                .shaper = screen.MakeShaper(),
                .platform = BlendWindowBench::Clipboard(),
                .onNotice =
                    Delegate<void(const Text&)>::CreateLambda([this](const Text& text) noexcept {
                        ++notices;
                        lastNotice = text.Clone();
                        // 알림이 창을 닫는 것과 같다.
                        if (closesOnNotice) {
                            CloseParts();
                        }
                    })};
    }

    AnimationCompositionCommands::StartArgs StartArgs() noexcept {
        using AssetHandler = AnimationCompositionCommands::AssetHandler;
        return {.workspace = Workspace(),
                .shell = &shell.commands,
                .openAsset = AssetHandler::CreateLambda([this](AssetId clip) noexcept {
                    opened = clip;
                    if (closesOnOpen) {
                        CloseParts();
                    }
                }),
                .browseAsset =
                    AssetHandler::CreateLambda([this](AssetId clip) noexcept { browsed = clip; }),
                .openParent = AssetHandler::CreateLambda(
                    [this](AssetId parent) noexcept { openedParent = parent; }),
                .browseParent = AssetHandler::CreateLambda(
                    [this](AssetId parent) noexcept { browsedParent = parent; }),
                .editCurve = Delegate<void(uint32)>::CreateLambda(
                    [this](uint32 curve) noexcept { editedCurve = Optional<uint32>(curve); })};
    }

    // 창이 닫힐 때처럼 부품을 떼고 놓는다.
    void CloseParts() noexcept {
        if (commands) {
            commands->Release();
            commands.Reset();
        }

        if (drops) {
            drops->Stop();
            drops.Reset();
        }
    }

    // 프레임 하나가 지난 것과 같다.
    bool Refresh() noexcept {
        (void)assets.edits.Revision();
        view->SetTimeline(assets.edits.Stored().Length(),
                          Optional<FrameRate>(assets.edits.TimelineRate()));
        view->Update();
        return screen.Paint();
    }

    ui::TrackLaneView& Lanes() const noexcept {
        return view->Lanes();
    }

    const AnimationCompositionDraft& Draft() noexcept {
        (void)assets.edits.Revision();
        return assets.edits.Draft();
    }

    usize Steps() noexcept {
        return assets.History().UndoCount();
    }

    bool Undo() noexcept {
        return assets.History().Undo() && Refresh();
    }

    // lane 줄에서 time초인 창 좌표다. height는 줄 안의 비율이다. 슬롯 줄의 막대는 짝수째가 위쪽
    // 절반, 홀수째가 아래쪽 절반에 있다.
    Vec2 At(double time, usize lane, float height) const noexcept {
        const ui::Geometry& geometry = Lanes().GetGeometry();
        const Interval<double>& range = view->Scale().Range();
        const float x =
            static_cast<float>((time - range.min) / (range.max - range.min)) * geometry.size.x;
        float y = static_cast<float>(-Lanes().ScrollOffset());
        for (usize above = 0; above < lane; ++above) {
            y += rows.LaneAt(above).height;
        }

        return geometry.render.Apply({x, y + rows.LaneAt(lane).height * height});
    }

    // 트랙의 줄 아래 빈 곳이다.
    Vec2 Empty(double time) const noexcept {
        const ui::Geometry& geometry = Lanes().GetGeometry();
        return Vec2(At(time, Base, 0.5f).x,
                    geometry.render.Apply({0.0f, geometry.size.y - 4.0f}).y);
    }

    // ---- 고르기 ----

    ui::TrackItemId Segment(uint32 track, uint32 index) const noexcept {
        return ToTrackItemId(Kind::Segment, assets.edits.SegmentNumber(track, index));
    }

    ui::TrackItemId Event(uint32 index) const noexcept {
        return ToTrackItemId(Kind::Event, assets.edits.EventNumber(index));
    }

    ui::TrackItemId Section(uint32 index) const noexcept {
        return ToTrackItemId(Kind::Section, assets.edits.SectionNumber(index));
    }

    // 고르고 키보드를 트랙에 둔다.
    bool Select(ui::TrackItemId first, ui::TrackItemId second = ui::TrackItemId::None) noexcept {
        Lanes().Refresh();
        return Lanes().Select(first, ui::SelectMode::Replace) &&
               (second == ui::TrackItemId::None || Lanes().Select(second, ui::SelectMode::Add)) &&
               Focus() && screen.Paint();
    }

    bool Focus() noexcept {
        return static_cast<bool>(screen.app.SetFocus(0, Lanes()));
    }

    bool Picks(ui::TrackItemId only) const noexcept {
        return Lanes().SelectedCount() == 1 && Lanes().IsSelected(only);
    }

    // Ctrl을 누른 채 key를 눌렀다 놓는다.
    bool Control(input::Key key) noexcept {
        return screen.Key(input::Key::LeftControl) && screen.Key(key) && screen.Key(key, false) &&
               screen.Key(input::Key::LeftControl, false) && Refresh();
    }

    bool Press(input::Key key) noexcept {
        return screen.Key(key) && screen.Key(key, false) && Refresh();
    }

    // ---- 메뉴 ----

    ui::MenuAnchor& Menu() const noexcept {
        return *view->TrackArea().Menu();
    }

    // 앞에서 연 메뉴가 at을 덮고 있을 수 있어 먼저 닫는다.
    bool OpenMenu(Vec2 at) noexcept {
        if (Menu().IsOpen()) {
            Menu().Close();
            if (!screen.Paint()) {
                return false;
            }
        }

        return screen.Click(at, input::MouseButton::Right) && Menu().IsOpen() && screen.Paint();
    }

    ui::MenuRow* Row(StringView text) const noexcept {
        return BlendWindowBench::FindRow(Menu().MenuContent(), text);
    }

    bool HasRow(StringView text) const noexcept {
        return Row(text) != nullptr;
    }

    bool IsOn(StringView text) const noexcept {
        const ui::MenuRow* const row = Row(text);
        return row != nullptr && row->IsEnabled();
    }

    // 켜진 항목을 실행한다. 꺼졌거나 없으면 거짓이다. 이름을 묻는 항목은 팝업을 열어 둔다.
    bool Invoke(StringView text) noexcept {
        if (!IsOn(text)) {
            return false;
        }

        Row(text)->Invoke();
        return Refresh();
    }

    // 하위 메뉴 menu를 열고 그 안의 text 줄을 찾는다. 팝업은 화면의 뿌리에 붙는다.
    ui::MenuRow* SubRow(StringView menu, StringView text) noexcept {
        ui::MenuRow* const row = Row(menu);
        if (row == nullptr || !row->HasSubMenu() || !row->OpenSubMenuFocused(0) ||
            !screen.Paint()) {
            return nullptr;
        }

        return BlendWindowBench::FindRow(view->Parent(), text);
    }

    template <class T>
    static T* Find(ui::Element* root, usize skip = 0) noexcept {
        return FindIn<T>(root, skip);
    }

    // 떠 있는 물음에 답한다. Yes, No 순서다.
    bool Answer(usize button) noexcept {
        auto* const dialog = ui::ElementCast<ui::MessageDialog>(modals->content.Get());
        return modals->isOpen && dialog != nullptr && dialog->ButtonCount() == 2 &&
               dialog->PressButton(button) && !modals->isOpen && Refresh();
    }

    // 하위 메뉴 row를 열고 그 안의 이름 목록을 찾는다.
    AnimationNamePicker* OpenPicker(StringView row) noexcept {
        ui::MenuRow* const found = Row(row);
        if (found == nullptr || !found->IsEnabled() || !found->HasSubMenu() ||
            !found->OpenSubMenuFocused(0) || !screen.Paint()) {
            return nullptr;
        }

        return Find<AnimationNamePicker>(view->Parent());
    }

    // 항목의 이름 상자의 가운데(창 좌표)다. 좁아서 이름이 보이지 않으면 항목의 시작이다.
    Vec2 PlaceOf(ui::TrackItemId id) noexcept {
        if (const auto box = Lanes().NameBox(id)) {
            return Lanes().GetGeometry().render.Apply((box->min + box->max) * 0.5f);
        }

        ui::TrackItem item;
        const auto lane = rows.FindItem(id, item);
        CHECK(lane);
        return lane ? At(item.start, lane.Value(), 0.5f) : Vec2();
    }

    // 초점을 가진 칸의 글을 text로 바꾸고 Enter를 누른다.
    bool Type(StringView text) noexcept {
        if (!Control(input::Key::A)) {
            return false;
        }

        for (usize index = 0; index < text.ByteCount(); ++index) {
            if (!screen.app.RouteKey(
                    0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index])))) {
                return false;
            }
        }

        return screen.Paint() && Press(input::Key::Enter);
    }

private:
    template <class T>
    static T* FindIn(ui::Element* root, usize& skip) noexcept {
        if (root == nullptr) {
            return nullptr;
        }

        if (auto* const found = ui::ElementCast<T>(root); found != nullptr && skip-- == 0) {
            return found;
        }

        for (usize index = 0; index < root->ChildCount(); ++index) {
            if (T* const found = FindIn<T>(root->ChildAt(index), skip)) {
                return found;
            }
        }

        return nullptr;
    }

public:
    CompositionBench assets;
    GridBenchBase screen;
    ui::Application dialogApp{screen.allocator};
    ui::CommandSet ownSet;
    TestShellCommands shell;
    CommandSetToken ownToken;
    AnimationCompositionTracks tracks;
    AnimationCompositionEventEditing eventEditing;
    AnimationEventTracks eventTracks;
    AnimationCompositionCurveEditing curveEditing;
    AnimationCurveTracks curveTracks;
    AnimationTimelineRowStack rows;
    AnimationTimelinePreferences preferences;
    SharedPtr<RecordingModals> modals;
    SharedPtr<AnimationTimelineView> view;
    SharedPtr<AnimationCompositionCommands> commands;
    SharedPtr<AnimationCompositionDropTarget> drops;
    AssetId opened{};
    AssetId browsed{};
    AssetId openedParent{};
    AssetId browsedParent{};
    Optional<uint32> editedCurve{};
    Text lastNotice;
    int32 notices = 0;
    bool closesOnNotice = false;
    bool closesOnOpen = false;
    bool ready = false;
};

} // namespace rocks::editor::animation_composition_commands_test_support
