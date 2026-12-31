#include "../Private/CharacterRangeTile.h"
#include "../Private/CompositeFontPanel.h"
#include "../Private/EditedFontFiles.h"
#include "../Private/FontFamilySection.h"
#include "../Private/FontIssueMarker.h"
#include "../Private/TypefaceEntryTile.h"
#include "FontTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Input/InputEvent.h>
#include <Inspector/InspectorValueEditors.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>

// 조합 글꼴 패널이다(Docs/Design/Font 17.5·17.10절): 구역과 칸이 문서를 따르고, 더하면 바로 이름을
// 고친다. 칸의 수가 그대로인 편집은 적는 중인 글과 초점을 남긴다. 잘못은 그 칸이 알린다.
#if ROCKS_WITH_EDITOR_DATA

namespace composite_font_panel_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::CompositeFontPanel;
using editor::FontFamilySection;
using editor::TypefaceEntryRef;
using font_face_test::ShowsText;
using font_test::FontBench;

namespace {

constexpr Vec2 PanelView{700, 1600};

struct PanelBench {
    PanelBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : font(env, projectTag, engineTag), files(env.allocator), app(env.allocator) {
        app.SetClock(clock.Function());
        auto made = SharedPtr<CompositeFontPanel>::TryMake(env.allocator, env.allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        if (!font.ready || !made || !root) {
            return;
        }

        panel = Move(made.Value());
        PanelBench* self = this;
        ready =
            panel->Initialize({.document = font.document,
                               .commands = &font.faces.commands,
                               .packages = &font.Packages(),
                               .files = &files,
                               .font = font.font,
                               .ui = {.shaper = font.faces.shaper,
                                      .fontSize = editor::InspectorValueFontSize,
                                      .assets = {.assets = &font.faces.Session()}},
                               .chooseFile = Delegate<void(const TypefaceEntryRef&)>::CreateLambda(
                                   [self](const TypefaceEntryRef& entry) noexcept {
                                       self->chosen = entry;
                                       ++self->chosenCount;
                                   })}) &&
            root.Value()->TryAddChild(SharedPtr<ui::Element>(panel));
        if (ready) {
            app.SetRoot(SharedPtr<ui::Element>(root.Value()));
            Frames();
        }
    }

    ~PanelBench() noexcept {
        if (panel) {
            panel->Release();
        }

        app.SetRoot({});
        app.Shutdown();
    }

    void Frames() noexcept {
        for (int frame = 0; frame < 4; ++frame) {
            clock.Advance(0.016);
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(size, {}), 1));
        }
    }

    // 문서가 바뀌었다고 창처럼 알리고 맞춘다.
    void Changed() noexcept {
        panel->Invalidate();
        Frames();
    }

    bool Press(ui::Element* button) noexcept {
        const bool pressed =
            button != nullptr && button->PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
        Changed();
        return pressed;
    }

    void Type(StringView value) noexcept {
        for (const char letter : value) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(letter)));
        }
    }

    void Key(input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
        Changed();
    }

    // box의 글을 value로 바꾸고 Enter를 누른다.
    void Enter(ui::EditableTextBox& box, StringView value) noexcept {
        CHECK(app.SetFocus(0, box.Editor()));
        box.Editor().SelectAllText();
        if (value.IsEmpty()) {
            (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Backspace));
        } else {
            Type(value);
        }

        Key(input::Key::Enter);
    }

    FontBench font;
    editor::EditedFontFiles files;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<CompositeFontPanel> panel;
    Vec2 size = PanelView;
    TypefaceEntryRef chosen{};
    int chosenCount = 0;
    bool ready = false;
};

} // namespace

TEST(CompositeFontPanel_ShowsAndAddsFamilies) {
    AssetEnv env;
    PanelBench at(env, "font-composite-panel", "font-composite-panel-engine");
    REQUIRE(at.ready);
    CompositeFontPanel& panel = *at.panel;
    REQUIRE(panel.SectionCount() == 2);
    CHECK(panel.Section(0)->EntryCount() == 1 && panel.Section(1)->EntryCount() == 0);
    CHECK(panel.Section(0)->EntryTile(0)->NameText()->GetText() == "Default");
    CHECK(panel.DefaultStyleNote()->GetVisibility() == ui::Visibility::Collapsed &&
          panel.Issues().IsEmpty());

    // 더하면 바로 이름을 고친다. 보이던 이름을 그대로 확정하면 비워 둔다.
    REQUIRE(at.Press(panel.AddFamilyButton()));
    REQUIRE(panel.SectionCount() == 3);
    ui::InlineEditableText* const name = panel.Section(2)->NameText();
    REQUIRE(name != nullptr && name->IsInEditMode());
    CHECK(name->Box()->Editor().GetText() == "Sub-Font Family #1");
    at.Key(input::Key::Enter);
    CHECK(!name->IsInEditMode() && at.font.View().families[2].displayName.IsEmpty() &&
          at.font.UndoTitle() == "Add Sub-Font Family");
    name->EnterEditingMode();
    name->Box()->Editor().SelectAllText();
    at.Type("Korean");
    at.Key(input::Key::Enter);
    CHECK(at.font.View().families[2].displayName.View() == "Korean" && name->GetText() == "Korean");

    // entry가 없는 보조 typeface의 잘못은 머리글이 알린다.
    CHECK(panel.Issues().Size() == 1 && panel.Section(2)->Marker()->Shown().hasError);

    FontFamilySection& section = *panel.Section(2);
    REQUIRE(at.Press(section.AddEntryButton()) && section.EntryCount() == 1);
    CHECK(section.EntryTile(0)->NameText()->IsInEditMode());
    at.Key(input::Key::Escape);
    CHECK(at.font.EntryIsNamed(2, 0, "Font"));
    // 비어 있는 face는 그 칸이 알린다.
    CHECK(section.EntryTile(0)->Marker()->Shown().hasError && !section.Marker()->Shown().hasError);

    REQUIRE(at.Press(section.RemoveButton()));
    CHECK(panel.SectionCount() == 2 && panel.Issues().IsEmpty());
    REQUIRE(at.font.Undo());
    at.Changed();
    CHECK(panel.SectionCount() == 3 && panel.Section(2)->EntryCount() == 1 &&
          panel.Section(2)->NameText()->GetText() == "Korean");
}

// 이름은 비거나 겹치면 확정되지 않는다. 고치는 동안 목록이 바뀌면 버린다.
TEST(CompositeFontPanel_RenamesEntries) {
    AssetEnv env;
    PanelBench at(env, "font-panel-rename", "font-panel-rename-engine");
    REQUIRE(at.ready);
    FontFamilySection& section = *at.panel->Section(0);
    REQUIRE(at.Press(section.AddEntryButton()) && section.EntryCount() == 2);
    ui::InlineEditableText& name = *section.EntryTile(1)->NameText();
    REQUIRE(name.IsInEditMode());
    for (const StringView refused : {StringView("default"), StringView("None")}) {
        name.Box()->Editor().SelectAllText();
        at.Type(refused);
        CHECK(name.Box()->HasError());
        at.Key(input::Key::Enter);
        CHECK(name.IsInEditMode() && at.font.EntryIsNamed(0, 1, "Font"));
    }

    name.Box()->Editor().SelectAllText();
    at.Type("Bold");
    at.Key(input::Key::Enter);
    CHECK(!name.IsInEditMode() && at.font.EntryIsNamed(0, 1, "Bold") &&
          at.font.UndoTitle() == "Rename Font");

    name.EnterEditingMode();
    name.Box()->Editor().SelectAllText();
    at.Type("Late");
    REQUIRE(at.font.Undo());
    at.Changed();
    CHECK(at.font.EntryIsNamed(0, 1, "Font") && name.GetText() == "Font");
}

// 칸의 수가 그대로인 편집은 적는 중인 글과 초점을 남긴다.
TEST(CompositeFontPanel_KeepsTypingAcrossEdits) {
    AssetEnv env;
    PanelBench at(env, "font-panel-typing", "font-panel-typing-engine");
    REQUIRE(at.ready && at.Press(at.panel->AddFamilyButton()));
    at.Key(input::Key::Escape);
    FontFamilySection& section = *at.panel->Section(2);
    ui::EditableTextBox* const cultures = section.CulturesBox();
    REQUIRE(cultures != nullptr && at.app.SetFocus(0, cultures->Editor()));
    at.Type("ko;");
    // 다른 칸의 편집이다.
    editor::CompositeFontEdits edits(env.allocator, {.document = at.font.document,
                                                     .commands = &at.font.faces.commands,
                                                     .packages = &at.font.Packages(),
                                                     .font = at.font.font});
    REQUIRE(edits.SetScaling(at.font.View().families[1].ref, 2.0f));
    at.Changed();
    CHECK(at.panel->Section(2) == &section && section.CulturesBox() == cultures);
    CHECK(cultures->Editor().GetText() == "ko;" && at.app.GetFocus(0).Get() == &cultures->Editor());
    at.Type(" ja");
    at.Key(input::Key::Enter);
    CHECK(at.font.View().families[2].cultures.Size() == 2 &&
          cultures->Editor().GetText() == "ko;ja");
}

TEST(CompositeFontPanel_EditsRanges) {
    AssetEnv env;
    PanelBench at(env, "font-panel-ranges", "font-panel-ranges-engine");
    REQUIRE(at.ready && at.Press(at.panel->AddFamilyButton()));
    at.Key(input::Key::Escape);
    FontFamilySection& section = *at.panel->Section(2);
    REQUIRE(at.Press(section.AddRangeButton()) && section.RangeCount() == 1);
    editor::CharacterRangeTile& tile = *section.RangeTile(0);
    using editor::CodePointNotation;
    ui::EditableTextBox& firstHex = *tile.Box(false, CodePointNotation::Hexadecimal);
    ui::EditableTextBox& lastDecimal = *tile.Box(true, CodePointNotation::Decimal);
    CHECK(firstHex.Editor().GetText() == "0x0000" &&
          tile.Box(false, CodePointNotation::Character)->Editor().GetText().IsEmpty());

    // 처음이 끝보다 커도 받는다. 칸이 알린다.
    at.Enter(firstHex, "0xAC00");
    CHECK((at.font.View().families[2].ranges[0] == FontCodePointRange{0xAC00, 0}));
    CHECK(tile.Marker()->Shown().hasError);
    at.Enter(lastDecimal, "55203");
    CHECK((at.font.View().families[2].ranges[0] == FontCodePointRange{0xAC00, 0xD7A3} &&
           !tile.Marker()->Shown().hasError));
    CHECK(tile.Box(true, CodePointNotation::Hexadecimal)->Editor().GetText() == "0xd7a3" &&
          tile.Box(false, CodePointNotation::Character)->Editor().GetText() == "\xEA\xB0\x80");

    // 읽을 수 없는 글은 앞 값으로 돌아간다.
    at.Enter(firstHex, "0x110000");
    CHECK((firstHex.Editor().GetText() == "0xac00" &&
           at.font.View().families[2].ranges[0] == FontCodePointRange{0xAC00, 0xD7A3}));
    REQUIRE(at.Press(tile.RemoveButton()));
    CHECK(section.RangeCount() == 0);
}

// 블록 목록은 펼치지 않아도 초점이 있으면 다 있다: 닫힌 콤보의 ↑↓가 앞뒤 블록을 고른다.
TEST(CompositeFontPanel_StepsRangeBlocks) {
    AssetEnv env;
    PanelBench at(env, "font-panel-blocks", "font-panel-blocks-engine");
    REQUIRE(at.ready && at.Press(at.panel->AddFamilyButton()));
    at.Key(input::Key::Escape);
    FontFamilySection& section = *at.panel->Section(2);
    REQUIRE(at.Press(section.AddRangeButton()) && section.RangeCount() == 1);
    editor::CharacterRangeTile& tile = *section.RangeTile(0);
    CHECK(tile.Blocks()->OptionCount() == 0);
    REQUIRE(at.app.SetFocus(0, *tile.Blocks()->Combo()));
    at.Frames();
    const usize count = tile.Blocks()->OptionCount();
    REQUIRE(count > 300);
    at.Key(input::Key::Down);
    const FontCodePointRange first = at.font.View().families[2].ranges[0];
    CHECK(first.last > first.first && tile.Range() == first);
    // 고른 뒤에도 목록이 남아 이어서 고른다.
    CHECK(tile.Blocks()->OptionCount() == count);
    at.Key(input::Key::Down);
    const FontCodePointRange second = at.font.View().families[2].ranges[0];
    CHECK(!(second == first));
    at.Key(input::Key::Up);
    CHECK(at.font.View().families[2].ranges[0] == first);
}

// 다시 맞춰도 칸이 쥔 글꼴 파일을 다시 읽지 않는다.
TEST(CompositeFontPanel_KeepsFontFiles) {
    AssetEnv env;
    PanelBench at(env, "font-panel-files", "font-panel-files-engine");
    REQUIRE(at.ready);
    editor::TypefaceEntryTile& tile = *at.panel->Section(0)->EntryTile(0);
    REQUIRE(tile.File());
    const WeakPtr<const editor::EditedFontFile> before(tile.File());
    at.Changed();
    CHECK(tile.File() && before.Lock() == tile.File());
}

// 더한 칸이 화면 밖이면 보이는 데까지 스크롤한다.
TEST(CompositeFontPanel_ScrollsToAddedEntries) {
    AssetEnv env;
    PanelBench at(env, "font-panel-scroll", "font-panel-scroll-engine");
    REQUIRE(at.ready);
    at.size = {700, 300};
    at.Frames();
    FontFamilySection& section = *at.panel->Section(0);
    CHECK(at.panel->Scroll()->GetScrollOffset() == 0.0f);
    for (int added = 0; added < 8; ++added) {
        REQUIRE(at.Press(section.AddEntryButton()));
        at.Key(input::Key::Escape);
    }

    CHECK(section.EntryCount() == 9 && at.panel->Scroll()->GetScrollOffset() > 0.0f);
}

// 파일 고르기는 그때의 entry를 넘긴다. 답이 올 때 entry가 다르면 넣지 않는다.
TEST(CompositeFontPanel_AssignsChosenFaces) {
    AssetEnv env;
    PanelBench at(env, "font-panel-assign", "font-panel-assign-engine");
    REQUIRE(at.ready);
    FontFamilySection& section = *at.panel->Section(0);
    REQUIRE(at.Press(section.AddEntryButton()));
    at.Key(input::Key::Escape);
    REQUIRE(at.Press(section.EntryTile(1)->ChooseFileButton()));
    REQUIRE(at.chosenCount == 1 && at.chosen.index == 1);
    REQUIRE(at.panel->AssignFace(at.chosen, at.font.faces.face));
    at.Changed();
    CHECK(at.font.View().families[0].entries[1].face == at.font.faces.face &&
          at.panel->Issues().IsEmpty());
    CHECK(at.panel->AssignFace(at.chosen, {}).Error() == ErrorCode::NotFound);
    CHECK(at.font.View().families[0].entries[1].face == at.font.faces.face);

    // 놓은 뒤에는 아무것도 고치지 않는다.
    at.chosen.seen.face = at.font.faces.face;
    at.panel->Release();
    CHECK(at.panel->AssignFace(at.chosen, {}).Error() == ErrorCode::NotReady &&
          at.panel->SectionCount() == 0);
}

} // namespace composite_font_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
