#include "TranslationEditorTestSupport.h"

#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "TranslationTestShaper.h"
#include "../Private/TranslationDetailsView.h"
#include "../Private/TranslationListRow.h"
#include "../Private/TranslationListView.h"
#include "../Private/TranslationPanel.h"
#include "../Private/TranslationScreens.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Shell/TextPick.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>

// 번역 패널의 화면이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙", 10장 "번역 패널(LZ18b)"):
// 행의 글과 그림, 고르기, 초안, 저장과 다음 행, 쓸 수 없는 행, 거르기와 정렬, 언어, 안내 글.
using namespace rocks;

namespace translation_panel_tests_file {

using namespace rocks::translation_editor_test;
using editor::TranslationColumn;
using editor::TranslationDetailsCommand;
using editor::TranslationTab;

namespace {

constexpr Vec2 PanelTestViewport{1000, 800};

String* gPanelClipboard = nullptr;

Result<void> WritePanelClipboard(StringView text) noexcept {
    return gPanelClipboard != nullptr ? gPanelClipboard->TryAssign(text)
                                      : Result<void>::Failure(ErrorCode::NotReady);
}

// 패널 하나를 창 없는 Application에 둔 것이다.
struct PanelScene {
    PanelScene() noexcept
        : app(files.allocator), dialogApp(files.allocator), clipboard(files.allocator) {
        gPanelClipboard = &clipboard;
    }

    ~PanelScene() noexcept {
        dialogApp.SetRoot({});
        app.SetRoot({});
        gPanelClipboard = nullptr;
    }

    bool Make(StringView culture = "ko", StringView engineFolder = "Engine",
              ui::UiRenderer* renderer = nullptr) {
        Allocator& allocator = files.allocator;
        auto shaper = SharedPtr<translation_editor_test::TranslationTestShaper>::TryMake(allocator,
                                                                                         allocator);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !root) {
            return false;
        }

        auto made = SharedPtr<editor::TranslationPanel>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()),
            ui::Platform{.writeClipboardText = &WritePanelClipboard}, files.editing);
        const String engine = files.scratch.Path(engineFolder);
        if (!made ||
            !made.Value()->Initialize({.engineDirectory = engine.View(),
                                       .preferredCulture = culture,
                                       .renderer = renderer}) ||
            !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        auto service =
            SharedPtr<ui::FakeModalService>::TryMake(allocator, allocator, app, dialogApp);
        if (!service || !app.SetModalWindowService(service.Value()) ||
            !dialogApp.SetModalWindowService(service.Value())) {
            return false;
        }

        modal = service.Value();
        panel = made.Value();
        host = root.Value();
        app.SetTextContextProvider(&texts);
        app.SetClock(clock.Function());
        app.SetRoot(host);
        return Frame();
    }

    bool Frame(double seconds = 0) {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root(PanelTestViewport, {}), 1));
    }

    // 목록에서 행을 고른다(사용자가 누른 것과 같은 알림이 온다).
    bool Select(StringView key) {
        const usize row = files.Row(key);
        return row != IndexNone &&
               panel->List()->List()->SetItemSelection(static_cast<uint64>(row) + 1, true) &&
               Frame();
    }

    editor::TranslationListRow* ShownRow(StringView key) const {
        return panel->List()->FindRow(files.Row(key));
    }

    ui::EditableText& Translation() const noexcept {
        return panel->Details()->TranslationBox()->Editor();
    }

    // 번역 상자에 친 것처럼 글을 넣는다.
    bool Type(StringView text) {
        return TypeInto(Translation(), text);
    }

    // 상자의 글을 모두 바꿔 친다.
    bool TypeInto(ui::EditableText& editor, StringView text) {
        if (!app.SetFocus(0, editor)) {
            return false;
        }

        // 고른 글을 첫 글자가 바꾼다.
        editor.SelectAllText();
        auto points = text.TryCodePoints();
        if (!points) {
            return false;
        }

        for (const char32_t point : points.Value()) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(point)))) {
                return false;
            }
        }

        return Frame();
    }

    bool PressControlEnter() {
        return PressControl(input::Key::Enter);
    }

    // 초점이 있는 곳에서 Ctrl과 함께 누른다.
    bool PressControl(input::Key key) {
        return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)) &&
               app.RouteKey(0, input::InputEvent::KeyDown(key)) &&
               app.RouteKey(0, input::InputEvent::KeyUp(key)) &&
               app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)) && Frame();
    }

    // Clear Translation을 눌러 묻는 창을 연다.
    bool AskToClear() {
        const int32 opened = modal->opens;
        panel->Execute(TranslationDetailsCommand::Clear);
        return modal->opens == opened + 1 && panel->Question() != nullptr && Frame();
    }

    // 묻는 창에서 answer 단추를 누른다.
    bool Answer(ui::AppReturnType answer) {
        ui::MessageDialog* question = panel->Question();
        for (usize index = 0; question != nullptr && index < question->ButtonCount(); ++index) {
            if (question->ButtonValue(index) == answer) {
                const bool pressed = static_cast<bool>(question->PressButton(index));
                modal->Flush();
                return pressed && Frame();
            }
        }

        return false;
    }

    // 요소의 가운데를 누른다.
    bool Click(const ui::Element& target) {
        const ui::Geometry& place = target.GetGeometry();
        const Vec2 at = place.render.Apply(place.size * 0.5f);
        return app.RoutePointer({.type = ui::PointerEventType::Down, .position = at}) &&
               app.RoutePointer({.type = ui::PointerEventType::Up, .position = at}) && Frame();
    }

    // 원문 언어로 보인다. 창보다 오래 산다.
    SourceTextContextProvider texts;
    EditingScene files;
    ui::ManualClock clock;
    ui::Application app;
    // 묻는 창이다.
    ui::Application dialogApp;
    SharedPtr<ui::FakeModalService> modal;
    String clipboard;
    SharedPtr<ui::Overlay> host;
    SharedPtr<editor::TranslationPanel> panel;
};

} // namespace

// 도구 줄과 탭, 행의 글이 편집 상태와 같다. 처음에는 고른 행이 없다.
TEST(TranslationPanel_ShowsTheTexts) {
    PanelScene scene;
    REQUIRE(scene.Make());
    editor::TranslationPanel& panel = *scene.panel;
    CHECK(panel.NoticeText().IsEmpty());
    CHECK(panel.CultureCombo()->OptionCount() == 2);
    CHECK(panel.CultureCombo()->SelectedText() == "ko");
    CHECK(panel.AreaCombo()->OptionCount() == 3 && panel.AreaCombo()->SelectedIndex() == 0);
    CHECK(panel.ProgressText() == "33% complete");
    CHECK(!panel.SaveAllButton()->IsEnabled());
    CHECK(panel.List()->List()->RowCount() == 6);

    editor::TranslationListRow* hello = scene.ShownRow("Alpha.Hello");
    REQUIRE(hello != nullptr);
    CHECK(hello->CellText(TranslationColumn::Key) == "Alpha.Hello");
    CHECK(hello->CellText(TranslationColumn::Source) == "Hello {Name}");
    CHECK(hello->CellText(TranslationColumn::Translation).IsEmpty());
    editor::TranslationListRow* close = scene.ShownRow("Alpha.Close");
    REQUIRE(close != nullptr);
    CHECK(close->CellText(TranslationColumn::Translation) == "닫기" && !close->ShowsDraft());
}

// 칸보다 긴 원문과 파일의 자리는 잘리지 않고 줄을 바꾼다.
TEST(TranslationPanel_WrapsLongTexts) {
    PanelScene scene;
    WriteTexts(
        scene.files.scratch, "en", "Gamma",
        "    \"Gamma.Long\": { source: \"The quick brown fox jumps over the lazy dog, and the "
        "quick brown fox jumps over the lazy dog again, and then the fox sleeps.\" },\n");
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Close"));
    editor::TranslationDetailsView& details = *scene.panel->Details();
    const float oneLine = details.SourceBox()->Editor().Label().GetDesiredSize().y;
    REQUIRE(oneLine > 0);
    REQUIRE(scene.Select("Gamma.Long"));
    REQUIRE(scene.Frame());
    CHECK(details.SourceBox()->Editor().Label().GetDesiredSize().y > oneLine);
    const usize last = details.FactCount() - 1;
    REQUIRE(details.FactText(last).EndsWith("en/Gamma.json5:6"));
    CHECK(details.FactHeight(last) > details.FactHeight(0));
}

// 행을 고르면 원문과 번역, 정보가 보인다. 낡은 번역은 번역했을 때의 원문도 보인다.
TEST(TranslationPanel_ShowsTheDetails) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Open"));
    editor::TranslationDetailsView& details = *scene.panel->Details();
    CHECK(details.SourceBox()->Editor().GetText() == "Open File");
    CHECK(details.SourceBox()->Editor().IsReadOnly());
    CHECK(scene.Translation().GetText() == "열기" && !scene.Translation().IsReadOnly());
    // 이름과 값이 번갈아 나온다: 키, 상태, 번역했을 때의 원문, 파일.
    REQUIRE(details.FactCount() == 8);
    CHECK(details.FactText(1) == "Alpha.Open");
    CHECK(details.FactText(3) == "The source text changed");
    CHECK(details.FactText(5) == "Open");
    CHECK(details.FactText(7) == "Engine/Content/Localization/en/Alpha.json5:8");
    CHECK(!details.Button(TranslationDetailsCommand::Revert)->IsEnabled());
    CHECK(details.Button(TranslationDetailsCommand::Clear)->IsEnabled());

    REQUIRE(scene.Select("Alpha.Hello"));
    CHECK(scene.Translation().GetText().IsEmpty() && details.MessageCount() == 0);
    CHECK(details.FactText(5) == "Shown at startup");
    CHECK(!details.Button(TranslationDetailsCommand::Save)->IsEnabled());
    CHECK(!details.Button(TranslationDetailsCommand::Clear)->IsEnabled());
}

// 치는 동안 초안이 목록에 보이고 틀린 글은 바로 까닭이 보인다. 틀린 글은 저장되지 않고 초안으로
// 남는다. 되돌리면 저장된 번역이다.
TEST(TranslationPanel_ChecksWhileTyping) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Hello"));
    editor::TranslationDetailsView& details = *scene.panel->Details();
    REQUIRE(scene.Type("안녕 {Other}"));
    CHECK(details.MessageCount() != 0);
    CHECK(details.MessageText(0).StartsWith("The translation "));
    CHECK(scene.panel->SaveAllButton()->IsEnabled());
    editor::TranslationListRow* row = scene.ShownRow("Alpha.Hello");
    REQUIRE(row != nullptr);
    CHECK(row->ShowsDraft() && row->CellText(TranslationColumn::Translation) == "안녕 {Other}");

    scene.panel->Execute(TranslationDetailsCommand::Save);
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.HasDraft(scene.files.Row("Alpha.Hello")));
    CHECK(details.MessageText(0) == "Not saved. Fix the errors below and save again.");
    CHECK(details.MessageCount() >= 2);

    REQUIRE(scene.Type("안녕 {Name}"));
    CHECK(details.MessageCount() == 0);
    scene.panel->Execute(TranslationDetailsCommand::Revert);
    REQUIRE(scene.Frame());
    CHECK(scene.Translation().GetText().IsEmpty() && !scene.panel->SaveAllButton()->IsEnabled());
    row = scene.ShownRow("Alpha.Hello");
    REQUIRE(row != nullptr);
    CHECK(!row->ShowsDraft() && row->CellText(TranslationColumn::Translation).IsEmpty());
}

// Ctrl+Enter는 저장하고 다음 행으로 간다. 저장한 행은 탭에 맞지 않으므로 고름이 옮겨지면 빠진다.
// 줄바꿈은 들어가지 않는다.
TEST(TranslationPanel_SavesAndGoesToTheNextText) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.files.editing.SetTab(TranslationTab::Untranslated));
    scene.panel->Refresh();
    REQUIRE(scene.Frame());
    CHECK(scene.panel->List()->List()->RowCount() == 3);
    REQUIRE(scene.Select("Alpha.Hello"));
    REQUIRE(scene.Type("안녕 {Name}"));
    REQUIRE(scene.PressControlEnter());
    CHECK(scene.files.scratch.Read(AlphaKoreanFile)
              .View()
              .Contains("\"text\": \"안녕 {Name}\"", StringComparison::CaseSensitive));
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Beta.Apple"));
    CHECK(scene.panel->List()->List()->SelectedKey() ==
          Optional<uint64>(static_cast<uint64>(scene.files.Row("Beta.Apple")) + 1));
    CHECK(scene.panel->Details()->SourceBox()->Editor().GetText() == "apple");
    CHECK(scene.panel->StatusText() == "Saved.");
    CHECK(scene.panel->List()->List()->RowCount() == 2);
    CHECK(scene.panel->ProgressText() == "50% complete");

    // 단추로 저장하면 그 행에 머물고 목록에도 남는다.
    REQUIRE(scene.Type("사과"));
    scene.panel->Execute(TranslationDetailsCommand::SaveAsReviewed);
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Beta.Apple"));
    CHECK(scene.panel->List()->List()->RowCount() == 2);
    CHECK(scene.files.editing.Workspace().Rows()[scene.files.Row("Beta.Apple")].state ==
          TextSourceState::Reviewed);
    REQUIRE(scene.Select("Beta.Zebra"));
    CHECK(scene.panel->List()->List()->RowCount() == 1);

    // 마지막 행이면 머문다.
    REQUIRE(scene.Type("얼룩말"));
    REQUIRE(scene.PressControlEnter());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Beta.Zebra"));
    CHECK(scene.panel->StatusText() == "Saved. This is the last text in the list.");
}

// 읽은 뒤 다른 프로그램이 항목을 고쳤으면 다시 읽고 까닭을 보인다. 초안은 남는다.
TEST(TranslationPanel_TellsWhenTheFileChanged) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Close"));
    REQUIRE(scene.Type("닫음"));
    StringBuilder<1024> korean(TextAllocator());
    AppendEntry(korean, "Alpha.Close", "그만", "Close", "translated");
    WriteTexts(scene.files.scratch, "ko", "Alpha", korean.View());
    scene.panel->Execute(TranslationDetailsCommand::Save);
    REQUIRE(scene.Frame());
    CHECK(scene.Translation().GetText() == "닫음");
    CHECK(scene.panel->Details()->MessageText(0).Contains("Another program changed the file"));
    CHECK(scene.panel->Details()->MessageText(1).EndsWith("It is now: 그만"));
    scene.panel->Execute(TranslationDetailsCommand::Save);
    REQUIRE(scene.Frame());
    CHECK(scene.panel->Details()->MessageCount() == 0 && scene.panel->StatusText() == "Saved.");
}

// 원문이 바뀌면 고치기 시작할 때의 원문을 보인다. 보인 뒤에는 저장한다.
TEST(TranslationPanel_TellsWhenTheSourceChanged) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Beta.Apple"));
    REQUIRE(scene.Type("사과"));
    WriteTexts(scene.files.scratch, "en", "Beta",
               "    \"Beta.Apple\": { source: \"green apple\" },\n");
    scene.panel->Reload();
    REQUIRE(scene.Frame());
    CHECK(scene.Translation().GetText() == "사과");
    REQUIRE(scene.panel->Details()->MessageCount() == 1);
    CHECK(scene.panel->Details()->MessageText(0).EndsWith("It was: apple"));
    scene.panel->Execute(TranslationDetailsCommand::Save);
    REQUIRE(scene.Frame());
    CHECK(scene.panel->StatusText() == "Saved.");
    CHECK(scene.panel->Details()->MessageCount() == 0);
}

// 지우기 전에 묻는다. 물은 항목만 지운다 — 묻는 동안 다른 문구를 골랐어도 같다.
TEST(TranslationPanel_ClearsTheAskedText) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Close"));
    REQUIRE(scene.AskToClear());
    REQUIRE(scene.Answer(ui::AppReturnType::No));
    CHECK(scene.files.editing.SavedText(scene.files.Row("Alpha.Close")) == "닫기");

    REQUIRE(scene.AskToClear());
    const auto korean = CultureTag::Parse("ko");
    REQUIRE(korean);
    const auto shown = TextContextSnapshot::Create(korean.Value(), {});
    REQUIRE(shown);
    const Text save = Loc("Alpha.Save", "Save");
    scene.panel->Reveal({.text = save, .context = shown.Value()});
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Alpha.Save"));
    REQUIRE(scene.Answer(ui::AppReturnType::Yes));
    CHECK(scene.files.editing.SavedText(scene.files.Row("Alpha.Close")).IsEmpty());
    CHECK(scene.files.editing.SavedText(scene.files.Row("Alpha.Save")) == "저장");
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Alpha.Close"));
    CHECK(scene.panel->StatusText() == "The translation was removed.");

    // 묻는 동안 언어가 바뀌었으면 지우지 않는다.
    REQUIRE(scene.Select("Alpha.Save"));
    REQUIRE(scene.AskToClear());
    REQUIRE(scene.panel->CultureCombo()->Select(0, ui::SelectionCause::Pointer));
    REQUIRE(scene.Frame());
    REQUIRE(scene.Answer(ui::AppReturnType::Yes));
    CHECK(scene.panel->StatusText().StartsWith("Nothing was removed"));
    REQUIRE(scene.panel->CultureCombo()->Select(1, ui::SelectionCause::Pointer));
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.SavedText(scene.files.Row("Alpha.Save")) == "저장");
}

// 원문이 사라져 지운 초안은 다음 조작까지 상태 글이 알린다. 읽지 못한 원문의 초안은 남고 저장할
// 때 고칠 곳을 알린다.
TEST(TranslationPanel_TellsAboutDroppedDrafts) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Beta.Apple"));
    REQUIRE(scene.Type("사과"));
    scene.files.scratch.Write("Engine/Content/Localization/en/Beta.json5", "<<<<<<< HEAD\n");
    scene.panel->Reload();
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.DraftCount() == 1 && scene.panel->StatusText().IsEmpty());
    scene.panel->SaveAll();
    REQUIRE(scene.Frame());
    CHECK(scene.panel->StatusText().StartsWith("1 translation could not be saved."));

    WriteTexts(scene.files.scratch, "en", "Beta", "    \"Beta.Zebra\": { source: \"Zebra\" },\n");
    scene.panel->Reload();
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.DraftCount() == 0);
    CHECK(scene.panel->StatusText().StartsWith("1 unsaved translation was removed"));
    REQUIRE(scene.Select("Beta.Zebra"));
    CHECK(scene.panel->StatusText().IsEmpty());
}

// 글이 같은 다른 항목으로 옮긴 뒤 되돌리기는 앞 항목의 고침을 가져오지 않는다.
TEST(TranslationPanel_KeepsUndoInsideOneText) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Beta.Apple"));
    REQUIRE(scene.Type("같은 글"));
    REQUIRE(scene.files.editing.SetDraft(scene.files.Row("Beta.Zebra"), "같은 글"));
    REQUIRE(scene.Select("Beta.Zebra"));
    CHECK(scene.Translation().GetText() == "같은 글");
    REQUIRE(scene.app.SetFocus(0, scene.Translation()));
    REQUIRE(scene.PressControl(input::Key::Z));
    CHECK(scene.Translation().GetText() == "같은 글");
    CHECK(scene.files.editing.EditedText(scene.files.Row("Beta.Zebra")) == "같은 글");

    // 한 항목 안에서는 되돌린다.
    REQUIRE(scene.Type("다른 글"));
    REQUIRE(scene.PressControl(input::Key::Z));
    CHECK(scene.Translation().GetText() != "다른 글");
}

// 저장하다가 멈추면 까닭을 상태 글과 세부에 보인다.
TEST(TranslationPanel_ShowsWhySavingStopped) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Close"));
    scene.panel->ShowSaveFailure(Text::FromValue(StringView("The disk is full.")));
    REQUIRE(scene.Frame());
    CHECK(scene.panel->StatusText() == "The disk is full.");
    REQUIRE(scene.panel->Details()->MessageCount() == 1);
    CHECK(scene.panel->Details()->MessageText(0) == "The disk is full.");
}

// 손으로 고쳐야 하는 항목은 읽기 전용이고 파일의 진단이 보인다.
TEST(TranslationPanel_ExplainsBlockedTexts) {
    PanelScene scene;
    WriteTexts(scene.files.scratch, "ko", "Alpha", "    \"Alpha.Close\": { text: 12 },\n");
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Close"));
    CHECK(scene.Translation().IsReadOnly());
    REQUIRE(scene.panel->Details()->MessageCount() >= 2);
    CHECK(scene.panel->Details()->MessageText(0).Contains("cannot be edited here"));
    CHECK(scene.panel->Details()->MessageText(1).Contains("ko/Alpha.json5:6"));
    for (const auto command :
         {TranslationDetailsCommand::Save, TranslationDetailsCommand::SaveAndNext,
          TranslationDetailsCommand::SaveAsReviewed, TranslationDetailsCommand::Clear}) {
        CHECK(!scene.panel->Details()->Button(command)->IsEnabled());
    }
}

// 헤더를 누르면 정렬이 바뀌고 다시 누르면 거꾸로다. 고른 행은 그대로다.
TEST(TranslationPanel_SortsByColumn) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Beta.Zebra"));
    ui::HeaderRow& header = *scene.panel->List()->Header();
    CHECK(header.GetSortMode(static_cast<usize>(TranslationColumn::Key)) ==
          ui::ColumnSortMode::Ascending);
    const usize source = static_cast<usize>(TranslationColumn::Source);
    header.RequestSort(source);
    REQUIRE(scene.Frame());
    CHECK(header.GetSortMode(source) == ui::ColumnSortMode::Ascending);
    CHECK(header.GetSortMode(static_cast<usize>(TranslationColumn::Key)) ==
          ui::ColumnSortMode::None);
    CHECK(scene.files.ShownKeys().View() ==
          "Beta.Apple,Alpha.Close,Alpha.Hello,Alpha.Open,Alpha.Save,Beta.Zebra");
    header.RequestSort(source);
    REQUIRE(scene.Frame());
    CHECK(header.GetSortMode(source) == ui::ColumnSortMode::Descending);
    CHECK(scene.files.editing.Shown()[0] == scene.files.Row("Beta.Zebra"));
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Beta.Zebra"));
}

// 탭과 영역, 찾기가 목록을 거른다. 틀린 식은 상자에 오류가 보이고 앞 결과가 그대로다.
TEST(TranslationPanel_FiltersTheList) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.panel->AreaCombo()->Select(2, ui::SelectionCause::Pointer));
    REQUIRE(scene.Frame());
    CHECK(scene.files.ShownKeys().View() == "Beta.Apple,Beta.Zebra");
    CHECK(scene.panel->AreaCombo()->SelectedText() == "Beta");
    REQUIRE(scene.panel->AreaCombo()->Select(0, ui::SelectionCause::Pointer));

    ui::EditableText& search = scene.panel->Search()->Box()->Editor();
    REQUIRE(scene.TypeInto(search, "close"));
    REQUIRE(scene.Frame(1.0));
    CHECK(scene.files.ShownKeys().View() == "Alpha.Close");
    REQUIRE(scene.TypeInto(search, "close AND ("));
    REQUIRE(scene.Frame(1.0));
    CHECK(scene.panel->Search()->Box()->HasError());
    CHECK(scene.files.ShownKeys().View() == "Alpha.Close");
    scene.panel->Search()->Clear(0);
    REQUIRE(scene.Frame(1.0));
    CHECK(!scene.panel->Search()->Box()->HasError());

    REQUIRE(
        scene.Click(*scene.panel->Tabs()->Segment(static_cast<usize>(TranslationTab::Completed))));
    CHECK(scene.files.ShownKeys().View() == "Alpha.Close,Alpha.Save");
}

// 언어를 바꾸면 그 언어의 번역이 보이고 앞 언어의 초안은 남는다.
TEST(TranslationPanel_ChangesTheLanguage) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Close"));
    REQUIRE(scene.Type("닫음"));
    REQUIRE(scene.panel->CultureCombo()->Select(0, ui::SelectionCause::Pointer));
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.Workspace().Culture().View() == "fr");
    CHECK(scene.panel->ProgressText() == "0% complete");
    CHECK(scene.Translation().GetText().IsEmpty());
    CHECK(!scene.panel->SaveAllButton()->IsEnabled());
    REQUIRE(scene.panel->CultureCombo()->Select(1, ui::SelectionCause::Pointer));
    REQUIRE(scene.Frame());
    CHECK(scene.Translation().GetText() == "닫음");
    scene.panel->SaveAll();
    REQUIRE(scene.Frame());
    CHECK(scene.panel->StatusText() == "1 translation was saved.");
}

// 언어가 없거나 파일을 읽지 못하면 목록 대신 안내가 보인다. 고친 뒤 다시 읽으면 목록이 돌아온다.
TEST(TranslationPanel_ExplainsAnEmptyList) {
    PanelScene scene;
    scene.files.scratch.MakeFolder("Other/Content/Localization/en");
    REQUIRE(scene.Make("ko", "Other"));
    CHECK(scene.panel->NoticeText().StartsWith("There is no language"));
    CHECK(!scene.panel->CultureCombo()->IsEnabled());
    CHECK(!scene.panel->Tabs()->IsEnabled());

    PanelScene broken;
    REQUIRE(broken.Make());
    // 두 파일의 같은 키가 원문이 다르다.
    WriteTexts(broken.files.scratch, "en", "Beta", "    \"Alpha.Close\": { source: \"Shut\" },\n");
    broken.panel->Reload();
    REQUIRE(broken.Frame());
    CHECK(broken.panel->NoticeText().StartsWith("The text files could not be read."));
    WriteTexts(broken.files.scratch, "en", "Beta", "    \"Beta.Apple\": { source: \"apple\" },\n");
    broken.panel->Reload();
    REQUIRE(broken.Frame());
    CHECK(broken.panel->NoticeText().IsEmpty());
    CHECK(broken.panel->List()->List()->RowCount() == 5);
}

// 목록에서 복사 키는 고른 행의 키를 복사한다.
TEST(TranslationPanel_CopiesTheKey) {
    PanelScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Select("Alpha.Save"));
    const auto down = input::InputEvent::KeyDown(input::Key::C);
    CHECK(scene.panel->List()
              ->OnKeyEvent(ui::KeyEvent{.input = down, .chord = {.control = true}})
              .IsHandled());
    CHECK(scene.clipboard.View() == "Alpha.Save");
}

// 화면에서 고른 문구의 항목을 보이면 상자·탭·콤보가 따라가고 바로 칠 수 있다.
TEST(TranslationPanel_RevealsAPickedText) {
    PanelScene scene;
    REQUIRE(scene.Make());
    ui::EditableText& search = scene.panel->Search()->Box()->Editor();
    REQUIRE(scene.TypeInto(search, "close AND ("));
    REQUIRE(scene.Frame(1.0));
    REQUIRE(
        scene.Click(*scene.panel->Tabs()->Segment(static_cast<usize>(TranslationTab::Completed))));

    const auto korean = CultureTag::Parse("ko");
    REQUIRE(korean);
    const auto shown = TextContextSnapshot::Create(korean.Value(), {});
    REQUIRE(shown);
    const Text apple = Loc("Beta.Apple", "apple");
    scene.panel->Reveal({.text = apple, .context = shown.Value()});
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Beta.Apple"));
    CHECK(scene.panel->Tabs()->HasValue(static_cast<uint64>(TranslationTab::All)));
    CHECK(scene.panel->Search()->GetText().IsEmpty());
    CHECK(!scene.panel->Search()->Box()->HasError());
    CHECK(scene.panel->StatusText().IsEmpty());
    CHECK(scene.app.RouteKey(0, input::InputEvent::Text('a')));
    CHECK(scene.Translation().GetText() == "a");

    // 서식 문구는 패턴과 인자의 항목을 함께 보인다.
    const Text greeting = Text::Format(Loc("Alpha.Hello", "Hello {Name}"),
                                       {{"Name", Text(Loc("Beta.Zebra", "Zebra"))}});
    scene.panel->Reveal({.text = greeting, .context = shown.Value()});
    REQUIRE(scene.Frame());
    CHECK(scene.files.ShownKeys().View() == "Alpha.Hello,Beta.Zebra");
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Alpha.Hello"));
    CHECK(scene.panel->Search()->GetText() == "Key=+Alpha.Hello OR Key=+Beta.Zebra");
    CHECK(scene.panel->StatusText().StartsWith("The picked text is made of 2 texts."));

    // 부분 가운데 하나만 파일에 있으면 여러 부분이라고 하지 않는다. 이미 보이는 항목이면 거르기도
    // 그대로다.
    const Text partly =
        Text::Format(Loc("Alpha.Hello", "Hello {Name}"),
                     {{"Name", Text(Loc("TranslationPanelTest.Missing", "Missing"))}});
    scene.panel->Reveal({.text = partly, .context = shown.Value()});
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Alpha.Hello"));
    CHECK(scene.panel->StatusText().IsEmpty());

    const Text unknown = Loc("TranslationPanelTest.Unknown", "Unknown");
    scene.panel->Reveal({.text = unknown, .context = shown.Value()});
    REQUIRE(scene.Frame());
    CHECK(scene.panel->StatusText().StartsWith("The picked text is not in the text files."));
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Alpha.Hello"));
}

// 언어가 없으면 안내를 남기고, 그사이 언어 폴더가 생겼으면 읽어서 보인다.
TEST(TranslationPanel_RevealsAfterALanguageIsAdded) {
    PanelScene scene;
    scene.files.scratch.MakeFolder("Other/Content/Localization/en");
    REQUIRE(scene.Make("ko", "Other"));
    const Text missing = Loc("Other.Title", "Title");
    const TextContextSnapshot source = TextContextSnapshot::Source();
    scene.panel->Reveal({.text = missing, .context = source});
    REQUIRE(scene.Frame());
    CHECK(scene.panel->NoticeText().StartsWith("There is no language"));

    scene.files.scratch.Write("Other/Content/Localization/en/Other.json5",
                              "{\n  format: 1,\n  culture: \"en\",\n  domain: \"Other\",\n"
                              "  texts: {\n    \"Other.Title\": { source: \"Title\" },\n  },\n}\n");
    scene.files.scratch.MakeFolder("Other/Content/Localization/fr");
    scene.panel->Reveal({.text = missing, .context = source});
    REQUIRE(scene.Frame());
    CHECK(scene.panel->NoticeText().IsEmpty());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Other.Title"));
}

// 고른 문구의 화면을 항목마다 남기고 세부에 보인다("LZ18d 구현 규칙"). 다른 행에서는 사라지고,
// 텍스처는 하나만 산다. 파일이 깨지면 그림 없이 보인다.
TEST(TranslationPanel_ShowsThePickedScreen) {
    SystemAllocator allocator;
    ui::NullUiRenderer renderer(allocator);
    PanelScene scene;
    REQUIRE(scene.Make("ko", "Engine", &renderer));
    editor::TranslationDetailsView& details = *scene.panel->Details();
    Array<uint8> pixels(allocator);
    constexpr uint32 Width = 1000;
    constexpr uint32 Height = 500;
    REQUIRE(pixels.TryResize(usize{Width} * Height * 4));
    const TextContextSnapshot source = TextContextSnapshot::Source();
    const Text greeting = Text::Format(Loc("Alpha.Hello", "Hello {Name}"),
                                       {{"Name", Text(Loc("Beta.Zebra", "Zebra"))}});
    editor::TextPick pick{.text = greeting,
                          .context = source,
                          .pixels = pixels.View(),
                          .width = Width,
                          .height = Height,
                          .area = {{100, 100}, {200, 120}}};
    scene.panel->Reveal(pick);
    // 폭을 잰 뒤 높이가 맞고, 스크롤바가 생기면 폭이 한 번 더 준다.
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(scene.Frame());
    }

    REQUIRE(details.Screen() != nullptr);
    CHECK(renderer.LiveTextures() == 1);
    CHECK(details.FactText(details.FactCount() - 2) == "Screen");
    // 칸의 폭에 맞춰 줄고 비율은 그대로다.
    const Vec2 shown = details.Screen()->GetGeometry().size;
    CHECK(shown.x > 100 && shown.x < 640);
    CHECK(math::Abs(shown.y - shown.x * 360 / 640) < 1.0f);

    // 서식 문구의 인자에도 같은 화면이 남는다. 그림은 다시 만들지 않는다.
    REQUIRE(scene.Select("Beta.Zebra"));
    CHECK(details.Screen() != nullptr && renderer.LiveTextures() == 1);
    const ui::Element* kept = details.Screen();
    REQUIRE(scene.Type("얼룩말"));
    details.Refresh(Text());
    CHECK(details.Screen() == kept);

    // 다른 부분만 보이는 목록에서 고르기를 풀고, 화면이 없는 행을 고른다.
    const Text apple = Loc("Beta.Apple", "apple");
    scene.panel->Reveal({.text = apple, .context = source});
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Beta.Apple"));
    CHECK(details.Screen() == nullptr && renderer.LiveTextures() == 0);

    // 깨진 파일은 Reload한 뒤 그림 없이 보인다.
    scene.panel->Reveal(pick);
    REQUIRE(scene.Frame() && details.Screen() != nullptr);
    editor::TranslationScreens screens(allocator, platform::PhysicalFileSystem());
    REQUIRE(screens.SetRoot(scene.files.scratch.Path("Engine").View()));
    String path(allocator);
    REQUIRE(screens.PathOf("Alpha.Hello", path));
    scene.files.scratch.Write(RelativeTo(scene.files.scratch, path.View()), "broken");
    scene.panel->Reload();
    REQUIRE(scene.Frame());
    CHECK(scene.files.editing.SelectedRow() == scene.files.Row("Alpha.Hello"));
    CHECK(details.Screen() == nullptr && renderer.LiveTextures() == 0);

    // 패널이 사라지면 텍스처를 놓는다.
    scene.panel->Reveal(pick);
    CHECK(renderer.LiveTextures() == 1);
    scene.app.SetRoot({});
    scene.host.Reset();
    scene.panel.Reset();
    CHECK(renderer.LiveTextures() == 0);
}

// 렌더러가 없으면 그림을 보이지 않는다. 남긴 파일은 다음에 렌더러가 있을 때 보인다.
TEST(TranslationPanel_KeepsTheScreenWithoutARenderer) {
    PanelScene scene;
    REQUIRE(scene.Make());
    SystemAllocator allocator;
    Array<uint8> pixels(allocator);
    REQUIRE(pixels.TryResize(usize{100} * 50 * 4));
    const TextContextSnapshot source = TextContextSnapshot::Source();
    const Text apple = Loc("Beta.Apple", "apple");
    scene.panel->Reveal({.text = apple,
                         .context = source,
                         .pixels = pixels.View(),
                         .width = 100,
                         .height = 50,
                         .area = {{10, 10}, {40, 20}}});
    REQUIRE(scene.Frame());
    CHECK(scene.panel->Details()->Screen() == nullptr);
    editor::TranslationScreens screens(allocator, platform::PhysicalFileSystem());
    REQUIRE(screens.SetRoot(scene.files.scratch.Path("Engine").View()));
    raster::RasterImage image(allocator);
    const auto found = screens.Load("Beta.Apple", image);
    CHECK(found && found.Value() && image.width == 100 && image.height == 50);
}

} // namespace translation_panel_tests_file
