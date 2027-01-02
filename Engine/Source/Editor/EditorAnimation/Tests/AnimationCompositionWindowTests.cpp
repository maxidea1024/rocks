#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionCommands.h"
#include "../Private/Composition/AnimationCompositionIssueTexts.h"
#include "../Private/Composition/AnimationCompositionWindow.h"
#include "../Private/Slots/AnimationSlotManagerPanel.h"
#include "../Private/Slots/AnimationSlotTree.h"
#include "../Private/Slots/AnimationSlotTreeItem.h"
#include "../Private/Timeline/AnimationTimelineReveal.h"
#include "../Private/Timeline/AnimationTimelineRowList.h"
#include "../Private/Timeline/AnimationTimelineTrackArea.h"
#include "../Private/Timeline/AnimationTimelineView.h"
#include "AnimationCompositionChildTestBench.h"
#include "AnimationCompositionEditorTestBench.h"

#include <Base/InitializerList.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>

// 컴포지션 편집기 창 시험이다(Docs/Design/AnimationComposition 13.3, 13.14.9절).
namespace animation_composition_window_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_editor_test_support;
using Kind = AnimationTimelineItemKind;
using State = AnimationCompositionState;

namespace {

struct WindowBench : CompositionEditorBench {
    WindowBench() noexcept {
        ready = ready && Open();
    }

    ~WindowBench() noexcept {
        if (editor) {
            editor->Release();
        }
    }

    bool Open() noexcept {
        auto made =
            SharedPtr<AnimationCompositionWindow>::TryMake(screen.allocator, screen.allocator);
        auto set = SharedPtr<ui::CommandSet>::TryMake(screen.allocator, screen.allocator);
        const AssetEditorArgs args = EditorArgs();
        if (!made || !set || !DefineAnimationCompositionCommands(*set.Value(), screen.allocator) ||
            !made.Value()->Build({.editor = &args,
                                  .extensions = &extensions,
                                  .platform = BlendWindowBench::Clipboard(),
                                  .preferences = &preferences,
                                  .commandSet = set.Value()})) {
            return false;
        }

        editor = made.Value();
        return root->TryAddChild(editor->Docks()) && screen.Paint() && FillBar();
    }

    // 셸이 하듯 툴바를 새로 짓는다.
    bool FillBar() noexcept {
        ui::ToolBarBuilder builder(screen.allocator, screen.MakeShaper(), {},
                                   ui::ToolBarKind::Slim);
        if (!editor->FillToolBar(builder)) {
            return false;
        }

        auto made = builder.MakeToolBar();
        if (!made || (bar && !root->RemoveChild(*bar)) || !root->TryAddChild(made.Value())) {
            return false;
        }

        bar = made.Value();
        return screen.Paint();
    }

    const ui::ToolBarBlock& Status() const noexcept {
        CHECK(bar->BlockCount() == 1);
        return *bar->BlockAt(0);
    }

    // 상태의 메뉴를 열고 text 줄을 찾는다.
    ui::MenuRow* StatusRow(StringView text) noexcept {
        auto* const button = ui::ElementCast<ui::ToolBarComboButton>(bar->BlockElement(0));
        if (button == nullptr || !button->Open() || !screen.Paint()) {
            return nullptr;
        }

        return BlendWindowBench::FindRow(button->MenuContent(), text);
    }

    template <class Fn>
    bool Modify(Fn&& fn) noexcept {
        return assets.Modify(fn) && screen.Paint();
    }

    bool RemoveSegments() noexcept {
        return Modify([](AnimationComposition& composition) noexcept {
            for (AnimationCompositionSlotTrack& track : composition.slotTracks) {
                track.segments.Clear();
            }

            return true;
        });
    }

    bool SavesAtOnce() noexcept {
        int32 answers = 0;
        const bool asked = editor
                               ->AskBeforeSave(AssetEditorCloseReply::CreateLambda(
                                   [&answers](bool save) noexcept { answers += save ? 1 : 100; }))
                               .IsOk();
        return asked && answers == 1;
    }

    ui::TrackLaneView& Lanes() const noexcept {
        return editor->Timeline().Lanes();
    }

    usize SelectedCount() const noexcept {
        return Lanes().SelectedCount();
    }

    ui::TrackItemId Segment(uint32 track, uint32 index) const noexcept {
        return ToTrackItemId(Kind::Segment, editor->Edits().SegmentNumber(track, index));
    }

    bool IsSelected(ui::TrackItemId id) const noexcept {
        return Lanes().IsSelected(id);
    }

    SharedPtr<AnimationCompositionWindow> editor;
    SharedPtr<ui::ToolBar> bar;
};

} // namespace

TEST(EditorAnimation_CompositionWindowOpensTheTimelineAndDetails) {
    WindowBench bench;
    REQUIRE(bench.ready);
    const ui::DockManager& docks = *bench.editor->Docks();
    CHECK(docks.IsOpen(AnimationCompositionTimelineTab) &&
          docks.IsTabWellHidden(AnimationCompositionTimelineTab));
    CHECK(docks.IsOpen(AnimationCompositionAssetDetailsTab) &&
          !docks.IsTabWellHidden(AnimationCompositionAssetDetailsTab));
    CHECK(docks.IsOpen(AnimationCompositionDetailsTab) &&
          docks.IsOpen(AnimationCompositionAssetBrowserTab));
    // Asset Details의 묶음에서 그 뒤에 있다.
    CHECK(docks.IsOpen(AnimationCompositionSkeletonTreeTab) &&
          !docks.IsActive(AnimationCompositionSkeletonTreeTab) &&
          docks.IsActive(AnimationCompositionAssetDetailsTab));
    CHECK(bench.Lanes().GetGeometry().size.x > 0.0f);
    CHECK(Near(bench.editor->Timeline().Length(), 2.5));
    CHECK(bench.detailsMade == 2 && bench.detailsReleased == 0 && bench.pickers == 1);

    bench.editor->Release();
    bench.editor->Release();
    CHECK(bench.detailsReleased == 2 && bench.editor->Status().state == State::Empty);
    CHECK(bench.screen.Paint());
}

// 고른 것이 생기거나 없어질 때만 Details의 대상을 바꾼다.
TEST(EditorAnimation_CompositionWindowShowsTheSelection) {
    WindowBench bench;
    REQUIRE(bench.ready);
    bench.editor->Update();
    CHECK(bench.retargets == 0);
    REQUIRE(bench.Lanes().Select(bench.Segment(0, 0), ui::SelectMode::Replace));
    bench.editor->Update();
    CHECK(bench.retargets == 1 && bench.shownObjects == 1);
    REQUIRE(bench.Lanes().Select(bench.Segment(0, 1), ui::SelectMode::Replace));
    bench.editor->Update();
    CHECK(bench.retargets == 1);
    bench.Lanes().ClearSelection();
    bench.editor->Update();
    CHECK(bench.retargets == 2 && bench.shownObjects == 0);
}

// 짧은 줄은 노란 알림이고, 문제가 생기면 수가 붉게 보인다.
TEST(EditorAnimation_CompositionWindowToolBarShowsTheState) {
    WindowBench bench;
    REQUIRE(bench.ready);
    CHECK(ShowsAs(bench.Status().label, "Notice"));
    CHECK(bench.Status().icon == ui::icons::Warning &&
          bench.Status().overlayIcon == ui::icons::Warning);
    REQUIRE(bench.screen.Paint());
    CHECK(bench.window.rebuilds == 0);

    // 줄이 하나면 알릴 것이 없다.
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        return composition.slotTracks.TryRemoveAt(1).IsOk();
    }));
    CHECK(bench.window.rebuilds == 1);
    REQUIRE(bench.FillBar());
    CHECK(ShowsAs(bench.Status().label, "Ready") && bench.Status().icon == ui::icons::Success);

    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].slot = bench.assets.N("Nowhere");
        return true;
    }));
    REQUIRE(bench.FillBar());
    CHECK(ShowsAs(bench.Status().label, "1 Issue") && bench.Status().icon == ui::icons::Error);
}

// 세그먼트가 없는 것은 문제가 아니다. 섹션도 붉게 보이지 않는다.
TEST(EditorAnimation_CompositionWindowEmptyIsNotAnIssue) {
    WindowBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.RemoveSegments());
    // 쓰지 않는 클립도 문제이므로 함께 지운다.
    EditorPackageSet& packages = bench.assets.Packages();
    const ObjectHandle self = bench.assets.Asset(CompositionId);
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        if (!packages.Registry().ClearReferences(packages.Access(), self, composition.clips)) {
            return false;
        }

        composition.events.Clear();
        composition.sections[0].nextSection = Name{};
        return composition.sections.TryRemoveAt(1).IsOk();
    }));
    REQUIRE(bench.FillBar());
    CHECK(ShowsAs(bench.Status().label, "Empty"));
    CHECK(bench.editor->Edits().FindSectionIssue(0) == nullptr);
    CHECK(bench.StatusRow("Add an animation to a slot to play the composition.") != nullptr);
    CHECK(bench.SavesAtOnce() && bench.window.notices == 0);
    CHECK(bench.editor->Timeline().Length() == 0.0);
}

// 저장은 막지 않고, 재생할 수 없으면 까닭을 알린다.
TEST(EditorAnimation_CompositionWindowTellsWhatCannotPlay) {
    WindowBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.SavesAtOnce() && bench.window.notices == 0);
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[0].clipEndTime = 9.0f;
        return true;
    }));
    CHECK(bench.SavesAtOnce() && bench.window.notices == 1);
    CHECK(ShowsAs(bench.window.notice, "The composition cannot play until its problems are fixed"));
    CHECK(!bench.window.detail.IsEmpty() &&
          bench.window.state == ui::NotificationCompletionState::None);

    bench.editor->Release();
    CHECK(bench.editor->AskBeforeSave({}).Error() == ErrorCode::NotReady);
}

// 상태의 줄을 누르면 문제가 있는 자리로 간다. 접히거나 걸러진 줄은 다시 보인다.
TEST(EditorAnimation_CompositionWindowIssuesLeadToTheirPlace) {
    WindowBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[1].clipEndTime = 9.0f;
        return true;
    }));
    REQUIRE(bench.FillBar());
    REQUIRE(bench.editor->Edits().Problems().Size() == 1);
    const AnimationCompositionProblem problem = bench.editor->Edits().Problems()[0];
    const Text shown = AnimationCompositionIssueText(problem.diagnostic);
    auto source = ResolveText(shown, TextContextSnapshot::Source());
    REQUIRE(source);

    ui::SearchBox& search = *bench.editor->Timeline().Search();
    const auto isHidden = [&]() noexcept {
        return bench.screen.Paint() && !bench.editor->Tracks().LaneOfTrack(0).HasValue();
    };
    const auto leads = [&]() noexcept {
        bench.Lanes().ClearSelection();
        ui::MenuRow* const row = bench.StatusRow(source.Value().value.View());
        if (row == nullptr) {
            return false;
        }

        row->Invoke();
        return bench.screen.Paint() && bench.editor->Tracks().LaneOfTrack(0).HasValue() &&
               search.GetText().IsEmpty() && bench.SelectedCount() == 1 &&
               bench.IsSelected(bench.Segment(0, 1));
    };
    const auto typeUpper = [&]() noexcept {
        bool typed = static_cast<bool>(bench.screen.app.SetFocus(0, *search.Box()));
        for (const char letter : {'U', 'p', 'p', 'e', 'r'}) {
            typed = typed && bench.screen.app.RouteKey(
                                 0, input::InputEvent::Text(static_cast<uint8>(letter)));
        }

        // Enter가 늦춘 알림을 바로 보낸다.
        return typed && bench.screen.Key(input::Key::Enter) &&
               bench.screen.Key(input::Key::Enter, false);
    };
    REQUIRE(typeUpper() && isHidden());
    CHECK(leads());
    bench.editor->Tracks().SetCollapsed(0, true);
    REQUIRE(isHidden());
    CHECK(leads());
    // 거르는 동안 접힌 것은 찾기를 지워야 보이므로 먼저 접는다.
    bench.editor->Tracks().SetCollapsed(0, true);
    REQUIRE(bench.screen.Paint() && typeUpper() && isHidden());
    CHECK(leads());
}

// Timing 줄은 창에 이어져 있고, 메뉴로 고른 것이 다른 줄에도 보인다.
TEST(EditorAnimation_CompositionWindowNumbersTheTracks) {
    WindowBench bench;
    REQUIRE(bench.ready && bench.screen.Paint());
    AnimationTimelineRowStack& rows = bench.editor->Rows();
    REQUIRE(bench.editor->TimingTracks().LaneCount() == 1);
    CHECK(ShowsAs(bench.editor->TimingTracks().RowAt(0).menuLabel, "Timing"));
    const ui::TrackItemId loop =
        ToTrackItemId(Kind::Section, bench.editor->Edits().SectionNumber(1));
    ui::TrackItem item;
    REQUIRE(rows.FindItem(loop, item));
    CHECK(ShowsAs(item.name, "Loop"));

    AnimationTimelineTrackArea& area = bench.editor->Timeline().TrackArea();
    auto context = ui::MenuContext::ForElement(bench.screen.allocator, area,
                                               bench.screen.MakeShaper(), *area.Menu());
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), nullptr);
    REQUIRE(bench.editor->TimingTracks().FillRowMenu(0, menu));
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    ui::MenuRow* const row =
        BlendWindowBench::FindRow(panel.Value().Get(), "Show Numbers in Tracks");
    REQUIRE(row != nullptr);
    row->Invoke();
    REQUIRE(bench.screen.Paint() && rows.FindItem(loop, item));
    CHECK(ShowsAs(item.name, "2. Loop"));
    row->Invoke();
    REQUIRE(bench.screen.Paint() && rows.FindItem(loop, item));
    CHECK(ShowsAs(item.name, "Loop"));
}

// 클립의 문제는 그 클립을 쓰는 세그먼트 모두, 줄의 문제는 그 줄, 나머지는 Asset Details다.
TEST(EditorAnimation_CompositionWindowShowsEveryKindOfProblem) {
    WindowBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionProblem problem;
    problem.diagnostic.issue = AnimationCompositionIssue::MissingClip;
    // Jog다. 두 줄에서 쓴다.
    problem.diagnostic.index = 2;
    bench.editor->ShowProblem(problem);
    CHECK(bench.SelectedCount() == 2 && bench.IsSelected(bench.Segment(0, 2)) &&
          bench.IsSelected(bench.Segment(1, 0)));

    // 같은 클립이 두 번 들었으면 문제는 앞의 번호에만 있지만 막대는 모두 골라진다.
    EditorPackageSet& packages = bench.assets.Packages();
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.slotTracks[1].segments[0].clip = 3;
        return packages.Registry()
            .AddReference(packages.Access(), bench.assets.Asset(CompositionId), composition.clips,
                          bench.assets.Asset(JogId))
            .IsOk();
    }));
    bench.Lanes().ClearSelection();
    bench.editor->ShowProblem(problem);
    CHECK(bench.SelectedCount() == 2 && bench.IsSelected(bench.Segment(0, 2)) &&
          bench.IsSelected(bench.Segment(1, 0)));

    AnimationCompositionProblem section;
    section.diagnostic.issue = AnimationCompositionIssue::SectionTime;
    section.kind = Kind::Section;
    section.number = bench.editor->Edits().SectionNumber(1);
    bench.editor->ShowProblem(section);
    CHECK(bench.SelectedCount() == 1 &&
          bench.IsSelected(ToTrackItemId(Kind::Section, section.number)));

    AnimationCompositionProblem event;
    event.diagnostic.issue = AnimationCompositionIssue::Event;
    event.kind = Kind::Event;
    event.number = bench.editor->Edits().EventNumber(0);
    bench.editor->ShowProblem(event);
    CHECK(bench.SelectedCount() == 1 && bench.IsSelected(ToTrackItemId(Kind::Event, event.number)));

    // 다음 편집이 고치는 것은 갈 자리가 없다.
    AnimationCompositionProblem unused;
    unused.diagnostic.issue = AnimationCompositionIssue::UnusedClip;
    bench.editor->ShowProblem(unused);
    CHECK(bench.SelectedCount() == 1);

    ui::DockManager& docks = *bench.editor->Docks();
    REQUIRE(docks.CloseTab(AnimationCompositionAssetDetailsTab));
    AnimationCompositionProblem asset;
    asset.diagnostic.issue = AnimationCompositionIssue::MissingSkeleton;
    bench.editor->ShowProblem(asset);
    CHECK(docks.IsOpen(AnimationCompositionAssetDetailsTab));

    REQUIRE(docks.CloseTab(AnimationCompositionTimelineTab));
    AnimationCompositionProblem track;
    track.kind = Kind::Track;
    track.number = bench.editor->Edits().TrackNumber(1);
    bench.editor->ShowProblem(track);
    CHECK(docks.IsOpen(AnimationCompositionTimelineTab));

    // 커브에는 고를 항목이 없어 줄을 보인다. 거르기로 가렸으면 푼다.
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        ClipCurve curve(composition.curves.GetAllocator());
        curve.name = bench.assets.N("Speed");
        return curve.curve.TryAddKey(0.0f, 1.0f).IsOk() &&
               composition.curves.TryPushBack(Move(curve)).IsOk();
    }));
    AnimationTimelineRowStack& rows = bench.editor->Rows();
    REQUIRE(rows.SetFilter("Upper"));
    AnimationCompositionProblem curve;
    curve.kind = Kind::Curve;
    curve.number = bench.editor->Edits().CurveNumber(0);
    const ui::TrackItemId row = ToTrackItemId(Kind::Curve, curve.number);
    bench.Lanes().Refresh();
    REQUIRE(!FindAnimationTimelineRow(rows, row));
    REQUIRE(docks.CloseTab(AnimationCompositionAssetDetailsTab));
    bench.editor->ShowProblem(curve);
    CHECK(FindAnimationTimelineRow(rows, row).HasValue());
    CHECK(!docks.IsOpen(AnimationCompositionAssetDetailsTab));
}

// 클립 목록은 놓을 수 있는 것만 보이고, 색인이나 스켈레톤이 바뀌면 다시 거른다.
TEST(EditorAnimation_CompositionWindowClipsFollowTheSkeleton) {
    WindowBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.MakeClip("/Game/HorseWalk", ExtraId, OtherSkeletonId));
    REQUIRE(bench.screen.Paint());
    REQUIRE(bench.picked.filter.IsBound());
    CHECK(bench.picked.filter.Execute(FixedId(WalkId)));
    CHECK(!bench.picked.filter.Execute(FixedId(ExtraId)));
    CHECK(!bench.picked.filter.Execute(AssetId{}));

    const int32 refreshes = bench.pickerRefreshes;
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        return bench.assets.Packages()
            .Registry()
            .SetReference(bench.assets.Packages().Access(), bench.assets.Asset(CompositionId),
                          composition.skeleton, bench.assets.Asset(OtherSkeletonId))
            .IsOk();
    }));
    CHECK(bench.pickerRefreshes == refreshes + 1);
    CHECK(bench.picked.filter.Execute(FixedId(ExtraId)) &&
          !bench.picked.filter.Execute(FixedId(WalkId)));

    bench.editor->Release();
    CHECK(!bench.picked.filter.Execute(FixedId(ExtraId)));
}

// 창은 타임라인의 메뉴와 끌어 놓기를 잇고, 놓을 때 열린 메뉴를 닫는다.
TEST(EditorAnimation_CompositionWindowRunsTimelineCommands) {
    WindowBench bench;
    REQUIRE(bench.ready);
    bench.screen.size = {1200, 800};
    // 이 장면에서는 툴바가 창 위에 겹쳐 있어 누름을 가로챈다.
    REQUIRE(bench.root->RemoveChild(*bench.bar));
    bench.bar.Reset();
    REQUIRE(bench.screen.Paint());
    AnimationTimelineTrackArea& area = bench.editor->Timeline().TrackArea();
    const auto openMenu = [&]() noexcept {
        const auto box = bench.Lanes().NameBox(bench.Segment(0, 0));
        return box &&
               bench.screen.Click(
                   bench.Lanes().GetGeometry().render.Apply((box->min + box->max) * 0.5f),
                   input::MouseButton::Right) &&
               area.Menu()->IsOpen() && bench.screen.Paint();
    };
    const auto invoke = [&](StringView text) noexcept {
        ui::MenuRow* const row = BlendWindowBench::FindRow(area.Menu()->MenuContent(), text);
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        row->Invoke();
        return bench.screen.Paint();
    };
    REQUIRE(openMenu() && invoke("Browse to Asset"));
    CHECK(bench.browser.shown == FixedId(WalkId) && bench.window.notices == 0);
    // 클립의 편집기가 없는 셸이다.
    REQUIRE(openMenu() && invoke("Open Asset"));
    CHECK(bench.window.notices == 1 &&
          ShowsAs(bench.window.notice, "The animation clip could not be opened"));

    const auto drag = SharedPtr<AssetDragOperation>::TryMake(
        bench.screen.allocator, bench.screen.allocator, SharedPtr<ui::TextShaper>());
    const AssetDragItem run = BlendWindowBench::Item("/Game/Run", RunId);
    REQUIRE(drag && drag.Value()->Initialize(Span<const AssetDragItem>(&run, 1),
                                             Text::FromValue("Dragged")));
    const auto box = bench.Lanes().NameBox(bench.Segment(1, 0));
    REQUIRE(box);
    const ui::DragEvent event = BlendWindowBench::EventAt(
        drag.Value(), bench.Lanes().GetGeometry().render.Apply((box->min + box->max) * 0.5f));
    REQUIRE(area.OnDragOver(event) == ui::DragOverReply::Accept && area.OnDrop(event));
    // 창은 자기 것으로 고친다. 장면의 것은 다시 읽어야 한다.
    (void)bench.assets.edits.Revision();
    CHECK(bench.assets.Order(1, "Jog,Run"));

    REQUIRE(openMenu());
    bench.editor->Release();
    CHECK(!area.Menu()->IsOpen() && bench.editor->Commands() == nullptr);
    CHECK(area.OnDragOver(event) == ui::DragOverReply::Unhandled && bench.screen.Paint());
}

// 슬롯 줄의 메뉴는 Slot Manager를 열고 그 슬롯을 고른다.
TEST(EditorAnimation_CompositionWindowOpensTheSlotManager) {
    WindowBench bench;
    REQUIRE(bench.ready);
    bench.screen.size = {1200, 800};
    // 툴바가 창 위에 겹쳐 있어 누름을 가로챈다.
    REQUIRE(bench.root->RemoveChild(*bench.bar));
    bench.bar.Reset();
    REQUIRE(bench.screen.Paint());
    CHECK(!bench.editor->Docks()->IsOpen(AnimationCompositionSlotManagerTab));
    AnimationTimelineTrackArea& area = bench.editor->Timeline().TrackArea();
    const auto box = bench.Lanes().NameBox(bench.Segment(1, 0));
    REQUIRE(box);
    // 막대 위의 메뉴에도 줄의 메뉴가 이어진다. 오른쪽 끝의 빈 곳을 누른다.
    const ui::Geometry& lanes = bench.Lanes().GetGeometry();
    REQUIRE(bench.screen.Click(
                lanes.render.Apply({lanes.size.x - 4.0f, (box->min.y + box->max.y) * 0.5f}),
                input::MouseButton::Right) &&
            area.Menu()->IsOpen() && bench.screen.Paint());
    ui::MenuRow* const row =
        BlendWindowBench::FindRow(area.Menu()->MenuContent(), "Slot Manager...");
    REQUIRE(row != nullptr && row->IsEnabled());
    row->Invoke();
    REQUIRE(bench.screen.Paint());
    CHECK(bench.editor->Docks()->IsOpen(AnimationCompositionSlotManagerTab));
    const AnimationSlotTreeItem* const item = bench.editor->SlotManager()->Tree()->Selected();
    REQUIRE(item != nullptr);
    CHECK(!item->isGroup && item->name == bench.assets.N("UpperBody"));
}

TEST(EditorAnimation_CompositionStatusSummary) {
    const AnimationCompositionProblem length{
        .diagnostic = {.issue = AnimationCompositionIssue::Length}};
    const AnimationCompositionProblem slot{
        .diagnostic = {.issue = AnimationCompositionIssue::UnknownSlot}};
    const AnimationCompositionProblem both[] = {length, slot};
    const auto summary = [](Span<const AnimationCompositionProblem> problems, usize segments,
                            bool hasNotice) noexcept {
        return SummarizeAnimationComposition(problems, segments, hasNotice);
    };
    const Span<const AnimationCompositionProblem> one(&length, 1);
    CHECK(summary({}, 2, false).state == State::Ready);
    CHECK(summary({}, 2, true).state == State::Notice);
    CHECK(summary({}, 0, false).state == State::Empty &&
          summary(one, 0, true).state == State::Empty);
    // 세그먼트가 있는데 길이가 틀리면 문제다.
    CHECK((summary(one, 1, false) ==
           editor::AnimationCompositionStatus{.state = State::HasIssues, .issues = 1}));
    CHECK((summary(both, 0, false) ==
           editor::AnimationCompositionStatus{.state = State::HasIssues, .issues = 2}));
}

// 파생 컴포지션이면 두 속성 화면이 부모를 고칠 수 없게 보인다. 떼면 다시 자신을 보인다.
TEST(EditorAnimation_CompositionWindowShowsTheParent) {
    WindowBench bench;
    REQUIRE(bench.ready && MakeChild(bench.assets));
    bench.editor->Update();
    CHECK(bench.retargets == 3 && bench.shownObjects == 1 && bench.showsReadOnly);
    REQUIRE(bench.Lanes().Select(bench.Segment(0, 0), ui::SelectMode::Replace));
    bench.editor->Update();
    CHECK(bench.retargets == 4 && bench.shownObjects == 1 && bench.showsReadOnly);
    bench.editor->Update();
    CHECK(bench.retargets == 4);

    REQUIRE(bench.editor->Edits().Detach("Detach"));
    bench.editor->Update();
    CHECK(bench.retargets == 8 && bench.shownObjects == 1 && !bench.showsReadOnly);
    REQUIRE(bench.assets.History().Undo());
    bench.editor->Update();
    CHECK(bench.retargets == 12 && bench.showsReadOnly && bench.screen.Paint());

    // 처음부터 자식인 것을 연다.
    bench.editor->Release();
    CHECK(bench.detailsReleased == 2);
    bench.retargets = 0;
    REQUIRE(bench.Open());
    CHECK(bench.retargets == 3 && bench.shownObjects == 1 && bench.showsReadOnly);
}

// 부모를 쓸 수 없어도 창은 열려 있고 문제를 보인다.
TEST(EditorAnimation_CompositionWindowWithoutAUsableParent) {
    WindowBench bench;
    REQUIRE(bench.ready && MakeChild(bench.assets));
    EditorPackageSet& packages = bench.assets.Packages();
    const ObjectHandle base = bench.assets.Asset(BaseId);
    REQUIRE(
        bench.assets.Change<AnimationComposition>(base, [&](AnimationComposition& parent) noexcept {
            return packages.Registry()
                .SetReference(packages.Access(), base, parent.skeleton,
                              bench.assets.Asset(OtherSkeletonId))
                .IsOk();
        }));
    bench.editor->Update();
    CHECK(bench.shownObjects == 0 && bench.editor->Timeline().Length() == 0.0);
    REQUIRE(bench.screen.Paint() && bench.FillBar());
    CHECK(ShowsAs(bench.Status().label, "1 Issue"));
    REQUIRE(
        bench.assets.Change<AnimationComposition>(base, [&](AnimationComposition& parent) noexcept {
            return packages.Registry()
                .SetReference(packages.Access(), base, parent.skeleton,
                              bench.assets.Asset(SkeletonId))
                .IsOk();
        }));
    bench.editor->Update();
    CHECK(bench.shownObjects == 1 && bench.showsReadOnly);
    CHECK(Near(bench.editor->Timeline().Length(), 2.5));
}

// 부모가 쓰지 않는 바꾸기는 상태의 알림이고, 누르면 지운다.
TEST(EditorAnimation_CompositionWindowRemovesUnusedReplacements) {
    WindowBench bench;
    REQUIRE(bench.ready && MakeChild(bench.assets) &&
            AddSubstitution(bench.assets, GallopId, SprintId) && bench.screen.Paint() &&
            bench.FillBar());
    CHECK(ShowsAs(bench.Status().label, "Notice"));
    ui::MenuRow* const row =
        bench.StatusRow("The parent no longer uses Gallop. Click to remove its replacement.");
    REQUIRE(row != nullptr && row->IsEnabled());
    row->Invoke();
    CHECK(SubstitutionCount(bench.assets) == 0 && bench.assets.History().UndoCount() == 1);
}

} // namespace animation_composition_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
