#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionCommands.h"
#include "../Private/Composition/AnimationCompositionIssueTexts.h"
#include "../Private/Composition/AnimationCompositionItem.h"
#include "../Private/Composition/Preview/AnimationCompositionSectionsPanel.h"
#include "AnimationBlendWindowTestBench.h"
#include "AnimationCompositionPreviewTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

#include <Base/InitializerList.h>

// Composition Sections 탭과 섹션을 눌러 미리 보기다(Docs/Design/AnimationComposition 13.15.9절).
// 장면의 섹션은 Default(0초 → Loop)와 Loop(1초 → 자기)이고 끝은 2.5초다.
namespace animation_composition_sections_panel_tests {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_preview_test_support;
using namespace rocks::editor::inspector_rows_test_support;

namespace {

using Panel = AnimationCompositionSectionsPanel;
using Item = AnimationCompositionSectionsPanel::Item;

Panel& PanelOf(CompositionPreviewBench& bench) noexcept {
    return *bench.window->Sections();
}

const Item& ItemAt(CompositionPreviewBench& bench, usize index) noexcept {
    return PanelOf(bench).Items()[index];
}

// 줄마다의 섹션이 expected인지다. 줄은 /로, 섹션은 쉼표로 나눈다(예: "Default,Loop/End").
bool Rows(CompositionPreviewBench& bench, StringView expected) noexcept {
    StringBuilder<> rows(bench.screen.allocator);
    const Span<const AnimationCompositionSection> sections = bench.Edits().Stored().Sections();
    uint32 row = 0;
    bool isFirst = true;
    for (const Item& item : PanelOf(bench).Items()) {
        rows.Append(isFirst ? StringView() : item.row != row ? StringView("/") : StringView(","));
        rows.Append(bench.Edits().NameText(sections[item.section].name).SourcePattern());
        row = item.row;
        isFirst = false;
    }

    return rows.View() == expected;
}

StringView NextOf(CompositionPreviewBench& bench, uint32 section, String& out) noexcept {
    const Text name =
        bench.Edits().NameText(bench.Edits().Stored().Sections()[section].nextSection);
    CHECK(out.TryAssign(name.SourcePattern()));
    return out.View();
}

bool Links(CompositionPreviewBench& bench, uint32 section, StringView next) noexcept {
    String name(bench.screen.allocator);
    return NextOf(bench, section, name) == next;
}

// 진행 막대가 보이는 유일한 상자의 번호다. 없거나 여럿이면 상자의 수다.
usize Played(CompositionPreviewBench& bench) noexcept {
    const Span<const Item> items = PanelOf(bench).Items();
    usize found = items.Size();
    uint32 count = 0;
    for (usize index = 0; index < items.Size(); ++index) {
        if (items[index].progress->GetVisibility() != ui::Visibility::Hidden) {
            found = index;
            ++count;
        }
    }

    return count == 1 ? found : items.Size();
}

// 재생 중인 창에서 탭을 앞으로 꺼낸다. 처음에는 Asset Browser 뒤에 있고, 뒤에 있는 탭의 목록은
// 열자마자 닫힌다.
bool OpenSections(CompositionPreviewBench& bench) noexcept {
    return bench.OpenPlaying() &&
           bench.content.docks->ActivateTab(AnimationCompositionSectionsTab).IsOk() &&
           bench.Frame();
}

// 상자의 다음 섹션 목록을 열고 text를 고른다.
bool Choose(CompositionPreviewBench& bench, usize item, StringView text) noexcept {
    ui::ComboButton& next = *ItemAt(bench, item).next;
    if (!next.IsEnabled() || !next.Open() || !bench.screen.Paint()) {
        return false;
    }

    ui::MenuRow* const row = BlendWindowBench::FindRow(next.MenuContent(), text);
    if (row == nullptr || !row->IsEnabled()) {
        return false;
    }

    row->Invoke();
    return !next.IsOpen() && bench.Settle();
}

bool IsChosen(CompositionPreviewBench& bench, usize item, StringView text) noexcept {
    const ui::MenuRow* const row =
        BlendWindowBench::FindRow(ItemAt(bench, item).next->MenuContent(), text);
    return row != nullptr && row->IsChecked();
}

bool AddEnd(CompositionPreviewBench& bench) noexcept {
    const Name name = bench.assets.N("End");
    return bench.Change("Add Section", [name](AnimationCompositionDraft& draft) noexcept {
        const auto section = draft.AddSection(name, 2.0);
        return section ? Result<void>::Success() : Result<void>::Failure(section.Error());
    });
}

ui::TrackItemId SectionItem(CompositionPreviewBench& bench, uint32 section) noexcept {
    return ToTrackItemId(AnimationCompositionItemKind::Section,
                         bench.Edits().SectionNumber(section));
}

// 타임라인에서 섹션의 이름 상자를 누르고 뗀다.
bool ClickSection(CompositionPreviewBench& bench, uint32 section) noexcept {
    const ui::TrackLaneView& lanes = bench.Timeline().Lanes();
    const auto box = lanes.NameBox(SectionItem(bench, section));
    if (!box) {
        return false;
    }

    const Vec2 at = lanes.GetGeometry().render.Apply((box->min + box->max) * 0.5f);
    return bench.screen.Click(at) && bench.Step(0.0);
}

} // namespace

// 사슬마다 한 줄이고, 두 사슬이 함께 쓰는 섹션은 두 줄에 있다.
TEST(EditorAnimation_CompositionSectionsShowOneRowForEachChain) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench));
    CHECK(Rows(bench, "Default,Loop") && PanelOf(bench).PlayButtons().Size() == 1);
    // Loop는 자기로 돌아간다. 돌아가는 이름이 줄 끝에 있다.
    CHECK(PanelOf(bench).Chains().LoopsTo(0) == 1);
    CHECK(TipShows(ItemAt(bench, 0).next.Get(),
                   "The next section is Loop. Click to choose another section."));
    CHECK(TipShows(ItemAt(bench, 1).next.Get(),
                   "This section repeats. Click to choose the next section."));

    REQUIRE(AddEnd(bench));
    CHECK(Rows(bench, "Default,Loop/End") && PanelOf(bench).PlayButtons().Size() == 2);
    CHECK(TipShows(ItemAt(bench, 2).next.Get(),
                   "The composition ends after this section. Click to choose the next section."));
    REQUIRE(Choose(bench, 2, "Loop"));
    CHECK(Rows(bench, "Default,Loop/End,Loop"));
}

// 목록에서 고르면 실행 취소 한 단계다. 지금 것에 표시가 있다.
TEST(EditorAnimation_CompositionSectionsChooseTheNextSection) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench));
    TransactionHistory& history = bench.assets.History();
    const usize steps = history.UndoCount();
    REQUIRE(ItemAt(bench, 1).next->Open() && bench.screen.Paint());
    CHECK(IsChosen(bench, 1, "Loop") && !IsChosen(bench, 1, "None") &&
          !IsChosen(bench, 1, "Default"));
    ItemAt(bench, 1).next->Close();
    REQUIRE(Choose(bench, 1, "None"));
    CHECK(Links(bench, 1, "") && history.UndoCount() == steps + 1);
    CHECK(history.NextUndoTitle() == "Set Next Section");
    CHECK(PanelOf(bench).Chains().LoopsTo(0) == AnimationCompositionNoSection);
    // 같은 것을 다시 고르면 남는 것이 없다.
    REQUIRE(Choose(bench, 1, "None"));
    CHECK(history.UndoCount() == steps + 1);
    REQUIRE(history.Undo() && bench.Settle());
    CHECK(Links(bench, 1, "Loop") && PanelOf(bench).Chains().LoopsTo(0) == 1);
}

TEST(EditorAnimation_CompositionSectionsLinkAndClear) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench));
    Panel& panel = PanelOf(bench);
    TransactionHistory& history = bench.assets.History();
    REQUIRE(Press(panel.CreateDefaultButton()) && bench.Settle());
    CHECK(history.NextUndoTitle() == "Create Default Section Order");
    CHECK(Links(bench, 0, "Loop") && Links(bench, 1, ""));
    // 이미 그 상태면 꺼진다.
    CHECK(!panel.CreateDefaultButton()->IsEnabled() && panel.ClearButton()->IsEnabled());

    const usize steps = history.UndoCount();
    REQUIRE(Press(panel.ClearButton()) && bench.Settle());
    CHECK(history.NextUndoTitle() == "Clear Section Order" && history.UndoCount() == steps + 1);
    CHECK(Links(bench, 0, "") && Rows(bench, "Default/Loop"));
    CHECK(panel.CreateDefaultButton()->IsEnabled() && !panel.ClearButton()->IsEnabled());
    REQUIRE(history.Undo() && bench.Settle());
    CHECK(Rows(bench, "Default,Loop"));
}

// 없는 이름은 이어지지 않은 것으로 보고 그 까닭을 단추에 보인다.
TEST(EditorAnimation_CompositionSectionsWithAMissingName) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench));
    const Name missing = bench.assets.N("Missing");
    REQUIRE(bench.assets.Modify([missing](AnimationComposition& composition) noexcept {
        composition.sections[0].nextSection = missing;
        return true;
    }));
    REQUIRE(bench.Settle());
    CHECK(Rows(bench, "Default/Loop"));
    AnimationCompositionDiagnostic issue;
    issue.issue = AnimationCompositionIssue::NextSection;
    CHECK(TipShows(ItemAt(bench, 0).next.Get(),
                   AnimationCompositionIssueText(issue).SourcePattern()));
    REQUIRE(Choose(bench, 0, "Loop"));
    CHECK(Rows(bench, "Default,Loop"));
}

// 대소문자만 바꿔도 보이는 이름이 바뀐다.
TEST(EditorAnimation_CompositionSectionsShowTheNewCase) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench));
    const SharedPtr<ui::Button> before = ItemAt(bench, 1).box;
    const Name loop = bench.assets.N("LOOP");
    REQUIRE(bench.Change("Rename", [loop](AnimationCompositionDraft& draft) noexcept {
        AnimationCompositionSection section = draft.Sections()[1];
        section.name = loop;
        return draft.SetSection(1, section);
    }));
    CHECK(Rows(bench, "Default,LOOP") && !(ItemAt(bench, 1).box == before));
}

// 진행 막대는 지금 미리 보는 줄의 지금 섹션에만 있다.
TEST(EditorAnimation_CompositionSectionsShowTheProgress) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench) && AddEnd(bench) && Choose(bench, 2, "Loop") &&
            bench.LoadComposition());
    REQUIRE(Rows(bench, "Default,Loop/End,Loop") && bench.SeekTo(0.25));
    CHECK(Played(bench) == 0 && Near(ItemAt(bench, 0).progress->GetValue(), 0.25));
    REQUIRE(bench.SeekTo(1.5));
    CHECK(Played(bench) == 1 && Near(ItemAt(bench, 1).progress->GetValue(), 0.5));

    // 둘째 줄을 보면 같은 섹션이라도 그 줄이다.
    REQUIRE(Press(PanelOf(bench).PlayButtons()[1].Get()) && bench.Step(0.0));
    CHECK(Played(bench) == 2);
    REQUIRE(Press(ItemAt(bench, 3).box.Get()) && bench.Step(0.0));
    CHECK(Played(bench) == 3 && bench.PlayedSection() == 1);
    // Preview All이면 처음 나오는 줄이다.
    REQUIRE(Press(PanelOf(bench).PreviewAllButton()) && bench.SeekTo(1.5));
    CHECK(Played(bench) == 1 && bench.Preview().State().IsPreviewingAll());
}

// 상자를 누르면 타임라인에서 고르고 그 처음으로 간다. 재생 상태는 그대로다.
TEST(EditorAnimation_CompositionSectionsPreviewTheClickedSection) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench) && bench.SeekTo(0.5));
    REQUIRE(Press(ItemAt(bench, 1).box.Get()) && bench.Step(0.0));
    CHECK(bench.IsAt(1.0) && !bench.Preview().IsPlaying());
    CHECK(bench.Timeline().Lanes().SelectedCount() == 1 &&
          bench.Timeline().Lanes().IsSelected(SectionItem(bench, 1)));
    REQUIRE(bench.Run(AnimationPreviewCommand::PlayPause) &&
            Press(PanelOf(bench).PlayButtons()[0].Get()) && bench.Step(0.0));
    CHECK(bench.Preview().IsPlaying() && bench.PlayedSection() == 0);
}

// 타임라인의 섹션도 누르면 그 처음으로 간다. 보던 길에 있으면 길은 그대로다.
TEST(EditorAnimation_CompositionSectionsPreviewFromTheTimeline) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench) && bench.SeekTo(0.5));
    bench.Preview().PreviewAll();
    REQUIRE(bench.Step(0.0) && ClickSection(bench, 1));
    CHECK(bench.IsAt(1.0) && bench.Preview().State().IsPreviewingAll());
    // 이미 고른 섹션을 다시 눌러도 간다.
    REQUIRE(bench.SeekTo(1.5) && ClickSection(bench, 1));
    CHECK(bench.IsAt(1.0));
    // 편집과 실행 취소가 선택을 바꿔도 자리는 그대로다.
    REQUIRE(bench.SeekTo(0.5));
    REQUIRE(bench.Timeline().Lanes().Select(SectionItem(bench, 1), ui::SelectMode::Replace));
    REQUIRE(bench.Step(0.0));
    CHECK(bench.IsAt(0.5));
}

// 목록이 열린 동안 섹션이 바뀌면 닫힌 뒤에 다시 짓는다.
TEST(EditorAnimation_CompositionSectionsWaitForTheOpenList) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench));
    const SharedPtr<ui::ComboButton> next = ItemAt(bench, 1).next;
    REQUIRE(next->Open() && bench.screen.Paint() && AddEnd(bench));
    CHECK(next->IsOpen() && ItemAt(bench, 1).next == next && Rows(bench, "Default,Loop"));
    next->Close();
    REQUIRE(bench.Settle());
    CHECK(Rows(bench, "Default,Loop/End"));

    // 끄는 동안에도 에셋에 있는 것을 보인다.
    REQUIRE(bench.Edits().BeginEdit());
    CHECK(bench.Edits().Preview("Drag", AnimationCompositionDraftEdit::CreateLambda(
                                            [](AnimationCompositionDraft& draft) noexcept {
                                                draft.ClearSectionLinks();
                                                return Result<void>::Success();
                                            })));
    REQUIRE(bench.Frame());
    CHECK(Rows(bench, "Default,Loop/End"));
    bench.Edits().EndEdit(false);
    REQUIRE(bench.Settle());
    CHECK(Rows(bench, "Default,Loop/End"));
}

// 고칠 수 없으면 연결만 꺼지고 미리 보기는 된다.
TEST(EditorAnimation_CompositionSectionsOfAReadOnlyComposition) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench) && bench.SeekTo(0.5));
    bench.assets.document->SetReadOnly(true);
    REQUIRE(bench.Settle());
    Panel& panel = PanelOf(bench);
    CHECK(!panel.CreateDefaultButton()->IsEnabled() && !panel.ClearButton()->IsEnabled());
    CHECK(!ItemAt(bench, 0).next->IsEnabled() && panel.PreviewAllButton()->IsEnabled());
    REQUIRE(Press(ItemAt(bench, 1).box.Get()) && bench.Step(0.0));
    CHECK(bench.PlayedSection() == 1);
}

// 줄의 메뉴에서 보일 슬롯을 고른다. 에셋은 그대로다.
TEST(EditorAnimation_CompositionRowMenuPreviewsTheSlot) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench) && bench.SeekTo(0.5));
    const usize steps = bench.assets.History().UndoCount();
    const uint32 base = bench.Edits().TrackNumber(0);
    const uint32 upper = bench.Edits().TrackNumber(1);
    const auto fill = [&](uint32 track, auto&& use) noexcept {
        auto context = ui::MenuContext::ForElement(
            bench.screen.allocator, *bench.root, bench.screen.MakeShaper(), *ItemAt(bench, 0).next);
        if (!context) {
            return false;
        }

        ui::MenuBuilder menu(context.Value(), nullptr);
        bench.window->Commands()->Slots().FillTrackMenu(menu, track);
        auto panel = menu.MakePanel();
        ui::MenuRow* const row =
            panel ? BlendWindowBench::FindRow(panel.Value().Get(), "Preview Slot") : nullptr;
        return row != nullptr && use(*row);
    };
    CHECK(fill(base, [](ui::MenuRow& row) noexcept { return row.IsChecked(); }));
    REQUIRE(fill(upper, [](ui::MenuRow& row) noexcept {
        const bool wasChecked = row.IsChecked();
        row.Invoke();
        return !wasChecked;
    }));
    REQUIRE(bench.Settle());
    CHECK(bench.Preview().ShownTrack() == upper && bench.IsPosedAt(0.5, 1));
    CHECK(fill(upper, [](ui::MenuRow& row) noexcept { return row.IsChecked(); }));
    CHECK(fill(base, [](ui::MenuRow& row) noexcept { return !row.IsChecked(); }));
    CHECK(bench.assets.History().UndoCount() == steps);
}

// 창을 닫은 뒤에 남은 단추와 목록은 아무 일도 하지 않는다.
TEST(EditorAnimation_CompositionSectionsAfterTheWindowCloses) {
    CompositionPreviewBench bench;
    REQUIRE(OpenSections(bench));
    const SharedPtr<AnimationCompositionSectionsPanel> panel = bench.window->Sections();
    const SharedPtr<ui::Button> box = ItemAt(bench, 1).box;
    const SharedPtr<ui::ComboButton> next = ItemAt(bench, 1).next;
    const usize steps = bench.assets.History().UndoCount();
    REQUIRE(next->Open() && bench.screen.Paint() && next->IsOpen());
    bench.CloseContent();
    CHECK(!next->IsOpen());
    (void)Press(box.Get());
    (void)Press(panel->ClearButton());
    (void)Press(panel->PreviewAllButton());
    panel->Update();
    panel->Release();
    CHECK(bench.assets.History().UndoCount() == steps);
}

// 처음 배치에서 Asset Browser 뒤에 있다.
TEST(EditorAnimation_CompositionSectionsTabStartsBehindTheAssetBrowser) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    const ui::DockManager& docks = *bench.window->Docks();
    CHECK(docks.IsOpen(AnimationCompositionSectionsTab) &&
          docks.IsActiveInGroup(AnimationCompositionAssetBrowserTab) &&
          !docks.IsActiveInGroup(AnimationCompositionSectionsTab));
}

} // namespace animation_composition_sections_panel_tests

#endif // ROCKS_WITH_EDITOR_DATA
