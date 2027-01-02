#include <Base/InitializerList.h>
#include <ConsoleUi/OutputLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogEvent.h>
#include <Core/Time/DateTime.h>
#include <Localization/CodeTextId.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Tests/BasicsBench.h>
#include <UiFramework/Tests/TextContextTestSupport.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>

// Output Log 시험이다(Docs/Design/UiToolkit 37.5절): 줄 나눔(빈 줄·CR·CRLF·탭)·글자, 수준별 색,
// 수준 거르기(All·Filtered·None × 분류), 분류 이름순·Show All 토글, 검색, 끝 따라가기(멈춤·다시
// 따라감· 크기 변경), 명령 확정, 복사(Ctrl+C)·Select All·행 메뉴, 이 보기만 비우기, 잃은 항목,
// 스타일 키·행 높이 다시 재기.

namespace rocks::ui {

namespace {

constexpr usize OutputLogTestCapacity = 64;
constexpr LogCategory LogOutputLogTest{"ToolElements.OutputLogTest"};
// 끝 따라가기 시험에서 목록을 넘치게 하는 줄 수다.
constexpr int OutputLogOverflowLines = 40;

// Ctrl+C가 쓴 클립보드 글자다(시험 전역 — 실제 클립보드를 건드리지 않는다).
String* gOutputLogClipboard = nullptr;

Result<void> WriteOutputLogClipboard(StringView text) noexcept {
    return gOutputLogClipboard ? gOutputLogClipboard->TryAssign(text)
                               : Result<void>::Failure(ErrorCode::NotReady);
}

struct OutputLogBench {
    BasicsBench bench;
    SharedPtr<RingLogSink> sink;
    SharedPtr<OutputLog> log;
    Array<String> commands{bench.allocator};
    // Make 전에 준다.
    Delegate<Result<void>(MenuBuilder&, OutputLog&)> fillRowMenu;
    Delegate<Result<void>(MenuBuilder&, OutputLog&)> fillSettingsMenu;

    bool Make(bool withInput = true, SharedPtr<RingLogSink> shared = {},
              SharedPtr<Element> barEnd = {}) noexcept {
        bench.shaper = MakeShaper(bench.allocator);
        auto view =
            SharedPtr<OutputLog>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                          Platform{.writeClipboardText = &WriteOutputLogClipboard});
        if (!bench.shaper || !view) {
            return false;
        }

        if (shared) {
            sink = shared;
        } else {
            auto made = RingLogSink::Create(bench.allocator, OutputLogTestCapacity);
            if (!made) {
                return false;
            }

            sink = made.Value();
        }

        log = view.Value();
        OutputLog::Args args{.sink = sink};
        args.barEnd = barEnd;
        args.fillRowMenu = Move(fillRowMenu);
        args.fillSettingsMenu = Move(fillSettingsMenu);
        if (withInput) {
            args.onCommand =
                Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                    String copy(bench.allocator);
                    if (!copy.TryAssign(text) || !commands.TryPushBack(Move(copy))) {
                        Log::Error(LogOutputLogTest, "A test command could not be recorded");
                    }
                });
        }

        // 실패 원인을 남긴다(시험 실패를 바로 읽을 수 있게).
        if (auto ready = log->Initialize(Move(args)); !ready) {
            Log::Error(LogOutputLogTest, "Output log initialization failed: {Error}",
                       ErrorCodeName(ready.Error()));
            return false;
        }

        return bench.Make(log);
    }

    bool Write(LogLevel level, StringView category, StringView message) noexcept {
        LogEvent event;
        event.level = level;
        event.category = category;
        event.message = message;
        if (!sink->Write(event)) {
            return false;
        }

        log->Refresh();
        return bench.Frame();
    }

    // 행 글자가 text인 목록 행이다(없으면 nullptr).
    const TextLabel* RowWithText(StringView text) const noexcept {
        ListView& list = *log->List();
        for (usize i = 0; i < list.ChildCount(); ++i) {
            const auto* label = ElementCast<TextLabel>(list.ChildAt(i));
            if (label && label->GetText() == text) {
                return label;
            }
        }

        return nullptr;
    }
};

} // namespace

// 줄 글자는 "분류: 수준: 메시지"(Info는 수준 없음 — UE)이고, 여러 줄은 줄마다 행이다(이어지는 줄은
// 분류 없음). 빈 줄은 건너뛰고(끝 줄바꿈·앞 줄바꿈), CR·CRLF도 줄바꿈이며 탭은 공백 넷이다(UE와
// 같다). 수준은 첫 줄의 것이다.
TEST(ConsoleUi_OutputLogSplitsLinesLikeUnreal) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "Started\n"));
    REQUIRE(bench.Write(LogLevel::Warning, "Asset", "\nMissing\r\nsecond\rthird"));
    REQUIRE(bench.Write(LogLevel::Error, "Render", "a\tb"));
    REQUIRE(bench.Write(LogLevel::Info, "Empty", ""));
    REQUIRE(bench.log->VisibleLineCount() == 5);
    CHECK(bench.log->VisibleLineText(0) == "Engine: Started");
    CHECK(bench.log->VisibleLineText(1) == "Asset: Warning: Missing");
    CHECK(bench.log->VisibleLineText(2) == "second");
    CHECK(bench.log->VisibleLineText(3) == "third");
    CHECK(bench.log->VisibleLineLevel(3) == LogLevel::Warning);
    CHECK(bench.log->VisibleLineText(4) == "Render: Error: a    b");
}

// 여러 byte 글자가 든 줄도 그대로 보인다(탭 앞뒤·줄 처음과 끝·분류 이름).
TEST(ConsoleUi_OutputLogShowsNonAsciiText) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Asset", "C:/\uC791\uC5C5/\uB9F5.umap"));
    REQUIRE(bench.Write(LogLevel::Info, "\uAC8C\uC784", "\uD55C\t\uAE00\t"));
    REQUIRE(bench.log->VisibleLineCount() == 2);
    CHECK(bench.log->VisibleLineText(0) == "Asset: C:/\uC791\uC5C5/\uB9F5.umap");
    CHECK(bench.log->VisibleLineText(1) == "\uAC8C\uC784: \uD55C    \uAE00    ");
}

// 행 색은 수준별이다(경고 Warning·오류 Error·그 밖 글자색 — UE "Log.Warning"·"Log.Error").
TEST(ConsoleUi_OutputLogColorsRowsByLevel) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "info"));
    REQUIRE(bench.Write(LogLevel::Warning, "Engine", "warn"));
    REQUIRE(bench.Write(LogLevel::Fatal, "Engine", "fatal"));
    const OutputLogStyle& style = bench.log->GetStyle();
    const TextLabel* info = bench.RowWithText("Engine: info");
    const TextLabel* warn = bench.RowWithText("Engine: Warning: warn");
    const TextLabel* fatal = bench.RowWithText("Engine: Fatal: fatal");
    REQUIRE(info && warn && fatal);
    CHECK(info->GetColor() == style.text.color);
    CHECK(warn->GetColor() == ColorRef::FromTheme(style.warning));
    CHECK(fatal->GetColor() == ColorRef::FromTheme(style.error));
    CHECK(info->GetAccessibleRole() == AccessibleRole::ListItem);
}

// 수준 묶음 거르기: None은 숨기고, Filtered는 켠 분류만, All은 분류와 무관하다.
TEST(ConsoleUi_OutputLogFiltersByVerbosityAndCategory) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "info"));
    REQUIRE(bench.Write(LogLevel::Warning, "Asset", "warn"));
    REQUIRE(bench.Write(LogLevel::Error, "Asset", "error"));
    bench.log->SetLevelFilter(OutputLogVerbosity::Warnings, OutputLogLevelFilter::None);
    bench.log->SetLevelFilter(OutputLogVerbosity::Errors, OutputLogLevelFilter::None);
    CHECK(bench.log->VisibleLineCount() == 1);
    bench.log->SetLevelFilter(OutputLogVerbosity::Warnings, OutputLogLevelFilter::Filtered);
    bench.log->SetLevelFilter(OutputLogVerbosity::Errors, OutputLogLevelFilter::Filtered);
    bench.log->SetCategoryEnabled("Asset", false);
    bench.log->SetCategoryEnabled("Engine", false);
    CHECK(bench.log->VisibleLineCount() == 0);
    // All은 꺼진 분류도 보인다(묶음마다).
    bench.log->SetLevelFilter(OutputLogVerbosity::Messages, OutputLogLevelFilter::All);
    REQUIRE(bench.log->VisibleLineCount() == 1);
    CHECK(bench.log->VisibleLineText(0) == "Engine: info");
    bench.log->SetLevelFilter(OutputLogVerbosity::Warnings, OutputLogLevelFilter::All);
    CHECK(bench.log->VisibleLineCount() == 2);
    CHECK(bench.log->LevelFilter(OutputLogVerbosity::Errors) == OutputLogLevelFilter::Filtered);
}

// 분류는 이름순이고(대소문자 무시), Show All은 토글이다(모두 켜져 있으면 모두 끈다 — UE와 같다).
TEST(ConsoleUi_OutputLogSortsCategoriesAndTogglesShowAll) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Zeta", "z"));
    REQUIRE(bench.Write(LogLevel::Info, "alpha", "a"));
    REQUIRE(bench.Write(LogLevel::Info, "Beta", "b"));
    REQUIRE(bench.log->CategoryCount() == 3);
    CHECK(bench.log->CategoryName(0) == "alpha" && bench.log->CategoryName(1) == "Beta" &&
          bench.log->CategoryName(2) == "Zeta");
    CHECK(bench.log->AreAllCategoriesShown());
    bench.log->ToggleShowAllCategories();
    CHECK(!bench.log->AreAllCategoriesShown() && bench.log->VisibleLineCount() == 0);
    bench.log->SetCategoryEnabled("Beta", true);
    bench.log->ToggleShowAllCategories();
    CHECK(bench.log->AreAllCategoriesShown() && bench.log->VisibleLineCount() == 3);
}

// 검색은 ASCII 대소문자를 무시하는 부분 문자열(분류 포함)이다.
TEST(ConsoleUi_OutputLogSearchesCaseInsensitively) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "Loaded Map"));
    REQUIRE(bench.Write(LogLevel::Info, "Audio", "Device ready"));
    REQUIRE(bench.log->SetSearchText("map"));
    REQUIRE(bench.log->VisibleLineCount() == 1);
    CHECK(bench.log->VisibleLineText(0) == "Engine: Loaded Map");
    // 찾은 글자의 바탕을 칠한다.
    REQUIRE(bench.bench.Frame());
    const ListView& list = *bench.log->List();
    REQUIRE(list.RowCount() == 1);
    const auto* row = ElementCast<TextLabel>(list.ChildAt(0));
    REQUIRE(row != nullptr);
    usize marked = 0;
    for (const LabelDecoration& decoration : row->Decorations()) {
        marked += decoration.highlight.HasValue() ? 1 : 0;
    }

    CHECK(marked == 3);
    REQUIRE(bench.log->SetSearchText("AUDIO"));
    CHECK(bench.log->VisibleLineCount() == 1);
    REQUIRE(bench.log->SetSearchText(""));
    CHECK(bench.log->VisibleLineCount() == 2);
}

// 끝에 있으면 새 줄을 따라가고, 위로 스크롤하면 멈추며, 끝으로 오면 다시 따라간다. 거르기를 바꾸면
// 끝으로 간다(UE bIsUserScrolled·RequestForceScroll).
TEST(ConsoleUi_OutputLogFollowsTailLikeUnreal) {
    OutputLogBench bench;
    REQUIRE(bench.Make(false));
    for (int i = 0; i < OutputLogOverflowLines; ++i) {
        REQUIRE(bench.Write(LogLevel::Info, "Engine", "line"));
    }

    ListView& list = *bench.log->List();
    REQUIRE(list.MaxScrollOffset() > 0);
    CHECK(list.ScrollOffset() == list.MaxScrollOffset() && bench.log->IsFollowingTail());
    REQUIRE(list.SetScrollOffset(0));
    REQUIRE(bench.bench.Frame());
    CHECK(!bench.log->IsFollowingTail());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "more"));
    CHECK(list.ScrollOffset() == 0);
    REQUIRE(list.SetScrollOffset(list.MaxScrollOffset()));
    REQUIRE(bench.bench.Frame());
    CHECK(bench.log->IsFollowingTail());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "tail"));
    CHECK(list.ScrollOffset() == list.MaxScrollOffset());
    // 위로 올린 뒤 거르기를 바꾸면 끝으로 간다.
    REQUIRE(list.SetScrollOffset(0));
    REQUIRE(bench.bench.Frame());
    bench.log->SetLevelFilter(OutputLogVerbosity::Warnings, OutputLogLevelFilter::None);
    REQUIRE(bench.bench.Frame());
    CHECK(bench.log->IsFollowingTail() && list.ScrollOffset() == list.MaxScrollOffset());
}

// 입력 확정은 onCommand로 가고 상자를 비운다. 빈 입력은 보내지 않는다. 입력이 없으면 입력 줄이
// 없다.
// barEnd는 검색·Filters 줄의 오른쪽 끝에 놓인다(서랍의 Dock in Layout 단추 — RocksStrata 44.4.5절).
TEST(ConsoleUi_OutputLogPutsTheBarEndInItsTopBar) {
    OutputLogBench bench;
    auto end = SharedPtr<Frame>::TryMake(bench.bench.allocator, bench.bench.allocator);
    REQUIRE(end);
    end.Value()->SetDesiredSize({20, 20});
    REQUIRE(bench.Make(true, {}, end.Value()));
    REQUIRE(end.Value()->Parent() != nullptr);
    const Element& bar = *end.Value()->Parent();
    CHECK(bar.ChildAt(bar.ChildCount() - 1) == end.Value().Get() && bar.ChildCount() == 3);
}

TEST(ConsoleUi_OutputLogCommitsCommands) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    SuggestionTextBox* input = bench.log->Input();
    REQUIRE(input && input->Box());
    EditableText& editor = input->Box()->Editor();
    REQUIRE(input->SetText("stat fps"));
    editor.OnFocusReceived(0);
    REQUIRE(editor.SendKey(0, input::InputEvent::KeyDown(input::Key::Enter)).IsHandled());
    REQUIRE(bench.commands.Size() == 1);
    CHECK(bench.commands[0].View() == "stat fps" && input->GetText().IsEmpty());
    // 빈 입력의 Enter는 보내지 않는다. 처리 여부는 편집기 몫이라 보지 않고 명령 수만 본다.
    (void)editor.SendKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    CHECK(bench.commands.Size() == 1);
    editor.OnFocusLost(0);

    OutputLogBench plain;
    REQUIRE(plain.Make(false));
    CHECK(plain.log->Input() == nullptr);
}

// 고른 줄은 보이는 순서로 줄바꿈으로 이어지고 Ctrl+C가 클립보드에 넣는다. Select All은 모두 고른다.
// 목록 위 오른쪽 누름은 행 메뉴를 연다.
TEST(ConsoleUi_OutputLogCopiesSelectsAllAndOpensMenu) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "first"));
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "second"));
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "third"));
    ListView& list = *bench.log->List();
    // 셋째 줄 키를 얻은 뒤 첫째 줄을 고르고 셋째 줄을 더한다.
    REQUIRE(list.SelectIndex(2));
    REQUIRE(list.SelectedKeys().Size() == 1);
    const uint64 third = list.SelectedKeys()[0];
    REQUIRE(list.SelectIndex(0));
    REQUIRE(list.SetItemSelection(third, true));
    String clipboard(bench.bench.allocator);
    gOutputLogClipboard = &clipboard;
    const auto down = input::InputEvent::KeyDown(input::Key::C);
    CHECK(bench.log->OnKeyEvent(KeyEvent{.input = down, .chord = {.control = true}}).IsHandled());
    gOutputLogClipboard = nullptr;
    CHECK(clipboard.View() == "Engine: first\nEngine: third");
    bench.log->SelectAllLines();
    CHECK(list.SelectedKeys().Size() == 3);

    const Geometry& rows = list.GetGeometry();
    const Vec2 at = rows.render.Apply(rows.size * 0.5f);
    REQUIRE(bench.bench.app.RoutePointer(
        {PointerEventType::Down, at, 0, 0, PointerSource::Mouse, input::MouseButton::Right}));
    REQUIRE(bench.bench.app.RoutePointer(
        {PointerEventType::Up, at, 0, 0, PointerSource::Mouse, input::MouseButton::Right}));
    CHECK(bench.log->RowMenu()->IsOpen());
    bench.log->RowMenu()->Close();
}

// 분류 강조는 한 번에 하나이고, 모르는 분류도 받아 둔다(그 분류의 줄이 오면 칠한다).
TEST(ConsoleUi_OutputLogHighlightsOneCategory) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "first"));
    CHECK(bench.log->HighlightedCategory().IsEmpty());
    REQUIRE(bench.log->HighlightCategory("Engine"));
    CHECK(bench.log->HighlightedCategory() == "Engine");
    REQUIRE(bench.log->HighlightCategory("Audio"));
    CHECK(bench.log->HighlightedCategory() == "Audio");
    REQUIRE(bench.log->HighlightCategory({}));
    CHECK(bench.log->HighlightedCategory().IsEmpty());
}

// 거르기 옮기기는 수준·분류·검색 글자를 그대로 옮긴다(서랍 → 독 탭). 받는 쪽만 본 분류는 그대로다.
// 앱이 행 메뉴 끝에 묶음을 더한다. 채우지 못해도 기본 항목은 나온다.
TEST(ConsoleUi_OutputLogRowMenuTakesMoreEntries) {
    OutputLogBench bench;
    uint32 fills = 0;
    bool fails = false;
    String picked(bench.bench.allocator);
    bench.fillRowMenu = Delegate<Result<void>(MenuBuilder&, OutputLog&)>::CreateLambda(
        [&fills, &fails, &picked](MenuBuilder& menu, OutputLog& log) noexcept {
            ++fills;
            if (fails) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            menu.AddEntry(Text::FromValue("More"),
                          {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
            return log.HasSelection() ? log.SelectedText(picked) : Result<void>::Success();
        });
    REQUIRE(bench.Make(false));
    REQUIRE(bench.Write(LogLevel::Error, "Engine", "broken"));
    CHECK(!bench.log->HasSelection());
    bench.log->SelectAllLines();
    CHECK(bench.log->HasSelection());
    REQUIRE(bench.log->RowMenu()->OpenAt({4, 4}));
    CHECK(fills == 1 && picked.View() == "Engine: broken");
    bench.log->RowMenu()->Close();

    fails = true;
    REQUIRE(bench.log->RowMenu()->OpenAt({4, 4}));
    CHECK(fills == 2 && bench.log->RowMenu()->IsOpen());
    bench.log->RowMenu()->Close();
}

TEST(ConsoleUi_OutputLogCopiesFiltersFromAnotherView) {
    OutputLogBench drawer;
    REQUIRE(drawer.Make(false));
    REQUIRE(drawer.Write(LogLevel::Info, "Asset", "loaded rock"));
    REQUIRE(drawer.Write(LogLevel::Info, "Engine", "rock started"));
    REQUIRE(drawer.Write(LogLevel::Warning, "Asset", "missing rock"));
    drawer.log->SetCategoryEnabled("Engine", false);
    drawer.log->SetLevelFilter(OutputLogVerbosity::Warnings, OutputLogLevelFilter::None);
    REQUIRE(drawer.log->SetSearchText("rock"));
    REQUIRE(drawer.log->VisibleLineCount() == 1);

    OutputLogBench docked;
    REQUIRE(docked.Make(false, drawer.sink));
    REQUIRE(docked.log->CopyFiltersFrom(*drawer.log));
    docked.log->Refresh();
    REQUIRE(docked.log->VisibleLineCount() == 1);
    CHECK(docked.log->VisibleLineText(0) == "Asset: loaded rock");
    CHECK(!docked.log->IsCategoryEnabled("Engine") && docked.log->IsCategoryEnabled("Asset"));
    CHECK(docked.log->LevelFilter(OutputLogVerbosity::Warnings) == OutputLogLevelFilter::None);
    CHECK(docked.log->Search()->GetText() == "rock");
    REQUIRE(docked.log->CopyFiltersFrom(*docked.log));
    CHECK(docked.log->VisibleLineCount() == 1);
}

// Clear Log는 이 보기만 비운다(UE OnClearLog — 같은 sink를 보는 다른 보기는 그대로, 뒤 기록은
// 보인다).
TEST(ConsoleUi_OutputLogClearsOnlyThisView) {
    OutputLogBench first;
    REQUIRE(first.Make(false));
    OutputLogBench second;
    REQUIRE(second.Make(false, first.sink));
    REQUIRE(first.Write(LogLevel::Info, "Engine", "before"));
    second.log->Refresh();
    first.log->ClearLog();
    CHECK(first.log->VisibleLineCount() == 0 && second.log->VisibleLineCount() == 1);
    REQUIRE(first.Write(LogLevel::Info, "Engine", "after"));
    REQUIRE(first.log->VisibleLineCount() == 1);
    CHECK(first.log->VisibleLineText(0) == "Engine: after");
}

// 새 줄은 덧붙이기다(Docs/Design/UiToolkit 50.6절 — UE SubmitPendingMessages): 목록은 붙은 행을
// 남기고(RefreshItems — Refresh 없음), sink가 덮어써 버린 앞 줄은 보이는 줄에서 빠진다. 앞 버림이
// 쌓여 당긴 뒤에도 줄이 맞다. 검색 중 새 줄은 새 줄만 거른다. 거르기 변경·sink Clear는 모두
// 다시 짓는다.
TEST(ConsoleUi_OutputLogAppendsNewLinesAndDropsOverwrittenOnes) {
    constexpr usize AppendCapacity = 8;
    constexpr usize AppendExtraLines = 30;
    SystemAllocator allocator;
    auto made = RingLogSink::Create(allocator, AppendCapacity);
    REQUIRE(made);
    OutputLogBench bench;
    REQUIRE(bench.Make(false, made.Value()));
    String text(allocator);
    const auto write = [&](usize index) noexcept {
        StringBuilder<> line(allocator);
        return line.TryAppendFormat("line {}", index) &&
               bench.Write(LogLevel::Info, "Engine", line.View());
    };

    for (usize i = 0; i < AppendCapacity; ++i) {
        REQUIRE(write(i));
    }

    ListView& list = *bench.log->List();
    list.ResetStats();
    REQUIRE(write(AppendCapacity));
    REQUIRE(bench.log->VisibleLineCount() == AppendCapacity);
    CHECK(bench.log->VisibleLineText(0) == "Engine: line 1");
    CHECK(bench.log->VisibleLineText(AppendCapacity - 1) == "Engine: line 8");
    CHECK(list.Stats().refreshes == 0 && list.Stats().itemRefreshes == 1);
    CHECK(list.Stats().rowsKept > 0 && list.Stats().rowsCreated == 0);

    // 앞 버림이 남은 수만큼 쌓이면 배열을 당긴다 — 그 뒤에도 줄·키가 맞다.
    for (usize i = AppendCapacity + 1; i <= AppendCapacity + AppendExtraLines; ++i) {
        REQUIRE(write(i));
    }

    REQUIRE(bench.log->VisibleLineCount() == AppendCapacity);
    CHECK(bench.log->VisibleLineText(0) == "Engine: line 31");
    CHECK(bench.log->VisibleLineText(AppendCapacity - 1) == "Engine: line 38");
    CHECK(list.Stats().refreshes == 0);
    REQUIRE(bench.log->List()->SelectAll());
    REQUIRE(bench.log->SelectedText(text));
    CHECK(text.View().StartsWith("Engine: line 31\n") && text.View().EndsWith("line 38"));

    // 검색 변경은 모두 다시 거른다(Refresh). 그 뒤 새 줄은 새 줄만 거른다.
    REQUIRE(bench.log->SetSearchText("line 3"));
    REQUIRE(bench.bench.Frame());
    CHECK(list.Stats().refreshes == 1);
    const usize matching = bench.log->VisibleLineCount();
    CHECK(matching == AppendCapacity);
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "other"));
    CHECK(bench.log->VisibleLineCount() == matching - 1);
    REQUIRE(write(39));
    CHECK(bench.log->VisibleLineText(bench.log->VisibleLineCount() - 1) == "Engine: line 39");
    CHECK(list.Stats().refreshes == 1);

    // sink Clear 뒤에는 모두 다시 짓는다(옛 줄이 남지 않는다).
    REQUIRE(bench.log->SetSearchText(""));
    made.Value()->Clear();
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "fresh"));
    REQUIRE(bench.log->VisibleLineCount() == 1);
    CHECK(bench.log->VisibleLineText(0) == "Engine: fresh");
}

// 글자 복사가 실패해 잃은 항목은 고정 문구로 보인다(37.2절).
TEST(ConsoleUi_OutputLogShowsLostEntries) {
    SystemAllocator allocator;
    ::rocks::test::NFailAllocator failing(allocator);
    auto made = RingLogSink::Create(failing, 1);
    REQUIRE(made);
    OutputLogBench bench;
    REQUIRE(bench.Make(false, made.Value()));
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "kept"));
    LogEvent event;
    event.level = LogLevel::Error;
    event.category = "Engine.With.A.Longer.Category";
    event.message = "replaced";
    failing.FailOnAttempt(1);
    CHECK(!made.Value()->Write(event));
    failing.DisableFailure();
    bench.log->Refresh();
    REQUIRE(bench.log->VisibleLineCount() == 1);
    CHECK(bench.log->VisibleLineText(0).EndsWith(OutputLogLostMessage));
}

// 바깥 여백·줄 사이·글자 안 여백·Filters 아이콘과 글자 사이는 OutputLogStyle 칸이다(Docs/Design/
// UiToolkit 42.7절 UWS3b1). 앱 스타일이 바뀌면 만든 칸에 다시 넣는다.
TEST(ConsoleUi_OutputLogSpacingFollowsStyle) {
    OutputLogBench bench;
    auto registry = CreateStandardStyleRegistry(bench.bench.allocator);
    REQUIRE(registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    bench.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(bench.Make());
    ListView& list = *bench.log->List();
    auto& body = StaticElementCast<Frame>(*list.Parent());
    auto& stack = StaticElementCast<StackPanel>(*body.Parent());
    MenuAnchor& filters = *bench.log->FiltersButton();
    auto& bar = StaticElementCast<StackPanel>(*filters.Parent());
    const auto before = [](const Element& child) noexcept {
        return StaticElementCast<StackPanel>(child.Parent())->FindSlotLayout(child)->before;
    };
    const auto origin = [&stack]() noexcept { return stack.GetGeometry().render.Apply({}); };
    const OutputLogStyle& initial = DefaultOutputLogStyle();
    CHECK(before(body) == initial.barGap);
    CHECK(body.GetPadding() == initial.listPadding);
    CHECK(before(filters) == initial.barGap);
    CHECK(origin() == Vec2(initial.outerPadding, initial.outerPadding));
    REQUIRE(stack.ChildCount() == 3);
    const Element& input = *stack.ChildAt(2);
    CHECK(before(bar) == initial.barGap);
    CHECK(before(input) == 0.0f);

    OutputLogStyle spaced = initial;
    spaced.outerPadding = 5;
    spaced.barGap = 7;
    spaced.listPadding = {6, 2, 0, 2};
    spaced.filterLabelGap = 3;
    REQUIRE(editor->Set<OutputLogStyle>("OutputLog", spaced));
    REQUIRE(bench.bench.Frame());
    CHECK(bench.log->GetStyle() == spaced);
    CHECK(before(body) == 7.0f);
    CHECK(body.GetPadding() == spaced.listPadding);
    CHECK(before(filters) == 7.0f);
    CHECK(before(bar) == 7.0f);
    CHECK(origin() == Vec2(5, 5));
    // Filters 단추 안 글자는 아이콘 뒤 둘째 칸이다.
    CHECK(bar.ChildCount() == 3);
    const Element* label = filters.ChildCount() > 0 ? filters.ChildAt(0) : nullptr;
    while (label && label->ChildCount() == 1) {
        label = label->ChildAt(0);
    }

    REQUIRE(label && label->ChildCount() == 2);
    CHECK(before(*label->ChildAt(1)) == 3.0f);
    // 잘못된 바깥 여백이면 스타일 전체가 옛 것으로 남는다(Warning — 칸 간격도 그대로).
    OutputLogStyle broken = spaced;
    broken.outerPadding = -1;
    broken.barGap = 9;
    REQUIRE(editor->Set<OutputLogStyle>("OutputLog", broken));
    REQUIRE(bench.bench.Frame());
    CHECK(bench.log->GetStyle() == spaced);
    CHECK(before(body) == 7.0f && before(bar) == 7.0f);
    bench.bench.app.Shutdown();
}

// 명시하지 않으면 앱 스타일 "OutputLog"를 받고, 글꼴이 바뀌면 행 높이를 다시 잰다.
TEST(ConsoleUi_OutputLogUsesAppStyleAndRemeasuresRows) {
    OutputLogBench bench;
    auto registry = SharedPtr<StyleRegistry>::TryMake(bench.bench.allocator, bench.bench.allocator);
    auto core = SharedPtr<StyleSet>::TryMake(bench.bench.allocator, bench.bench.allocator);
    auto editor = SharedPtr<StyleSet>::TryMake(bench.bench.allocator, bench.bench.allocator);
    REQUIRE(registry && core && editor);
    REQUIRE(AddCoreStyles(*core.Value()));
    REQUIRE(editor.Value()->SetParentName(CoreStyleName));
    OutputLogStyle app = DefaultOutputLogStyle();
    app.warning = ThemeSlot::Primary;
    REQUIRE(editor.Value()->Set<OutputLogStyle>("OutputLog", app));
    REQUIRE(registry.Value()->Register(CoreStyleName, core.Value()));
    REQUIRE(registry.Value()->Register(EditorStyleName, editor.Value()));
    bench.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(bench.Make());
    CHECK(bench.log->GetStyle() == app);
    CHECK(DefaultOutputLogStyle().text.font.typeface == Typeface::Mono);
    CHECK(DefaultOutputLogStyle().text.font.size == OutputLogFontSize);

    const float before = bench.log->RowHeight();
    OutputLogStyle big = app;
    big.text.font.size = OutputLogFontSize * 2;
    bench.log->SetStyle(big);
    CHECK(bench.log->GetStyle() == big && bench.log->RowHeight() > before);
}

// 고정 문구는 창 언어를 따른다(Docs/Design/Localization 9.2c절 LZ2c3c1): Filters 단추 글자는 같은
// 레이블이 번역 글자가 되고, 명령 입력 힌트는 Loc 상수 Text다.
TEST(ConsoleUi_OutputLogFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    OutputLogBench bench;
    bench.bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Make());
    const Element* found = bench.log->FiltersButton();
    const TextLabel* label = nullptr;
    while (found && !label) {
        label = ElementCast<TextLabel>(found);
        found = found->ChildCount() > 0 ? found->ChildAt(found->ChildCount() - 1) : nullptr;
    }

    REQUIRE(label && label->GetText() == "Filters");
    REQUIRE(bench.log->Input());
    CHECK(bench.log->Input()->Box()->Editor().HintText().IsIdentical(OutputLogCommandHint));

    const CatalogEntry entries[] = {{CodeKeyTextId("ConsoleUi.OutputLog.Filters"),
                                     CodeTextSourceRevision("Filters"), "Filtern"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(bench.bench.Frame());
    CHECK(label->GetText() == "Filtern");
}

// 행은 묶지 않은 값 레이블이지만 글꼴 언어가 바뀌면(셰이퍼 세대) 행 높이를 새 글꼴로 다시 재고
// 보이는 행을 새 글리프로 다시 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4). 세대가 그대로인
// 다음 문구 적용은 행 높이를 다시 재지 않는다.
TEST(ConsoleUi_OutputLogRowsFollowTheFontLanguage) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    OutputLogBench bench;
    bench.bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Make(false));
    REQUIRE(bench.Write(LogLevel::Info, "Test", "Hello"));
    const float size = bench.log->GetStyle().text.font.size;
    const TextLabel* row = bench.RowWithText("Test: Hello");
    REQUIRE(row && !row->ShapedClusters().IsEmpty());
    CHECK(row->ShapedClusters()[0].advance == size * DefaultTestAdvanceScale);
    CHECK(bench.log->RowHeight() == size * DefaultTestLineHeightScale);

    SwitchTestFontLanguage(bench.bench.app, *bench.bench.shaper);
    REQUIRE(bench.bench.Frame());
    row = bench.RowWithText("Test: Hello");
    REQUIRE(row && !row->ShapedClusters().IsEmpty());
    CHECK(row->ShapedClusters()[0].advance == size * SwitchedTestAdvanceScale);
    CHECK(bench.log->RowHeight() == size * SwitchedTestLineHeightScale);

    // 세대가 그대로면 행 높이를 다시 재지 않는다(재기 셰이핑이 없다 — 행 다시 묶기도 없다).
    const uint32 after = bench.bench.shaper->shapeCalls;
    bench.bench.app.InvalidateTextShaping();
    REQUIRE(bench.bench.Frame());
    CHECK(bench.bench.shaper->shapeCalls == after);
}

// 끝에 붙어 있던 로그는 글꼴 언어가 바뀌어 줄 높이가 커져도 끝을 보이고, 범위 선택 기준도
// 남는다(행 다시 묶기가 목록 Refresh로 지운 기준·끝 요청을 되살린다 — 9.3절 LZ3f4).
TEST(ConsoleUi_OutputLogKeepsTailAndAnchorAcrossTheFontLanguage) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    OutputLogBench bench;
    bench.bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Make(false));
    for (int i = 0; i < OutputLogOverflowLines; ++i) {
        REQUIRE(bench.Write(LogLevel::Info, "Engine", "line"));
    }

    ListView& list = *bench.log->List();
    REQUIRE(list.MaxScrollOffset() > 0);
    REQUIRE(list.ScrollOffset() == list.MaxScrollOffset() && bench.log->IsFollowingTail());
    // 둘째 줄을 범위 기준으로 둔다(줄 키는 모두 고르기로 읽는다).
    REQUIRE(list.SelectAll());
    REQUIRE(list.SelectedKeys().Size() > 1);
    const uint64 anchorKey = list.SelectedKeys()[1];
    REQUIRE(list.SetRangeAnchorKey(anchorKey));
    const double before = list.MaxScrollOffset();

    SwitchTestFontLanguage(bench.bench.app, *bench.bench.shaper);
    REQUIRE(bench.bench.Frame());
    REQUIRE(bench.bench.Frame());
    CHECK(list.MaxScrollOffset() > before);
    CHECK(bench.log->IsFollowingTail() && list.ScrollOffset() == list.MaxScrollOffset());
    REQUIRE(list.RangeAnchorKey());
    CHECK(*list.RangeAnchorKey() == anchorKey);
}

// Settings 단추는 메뉴를 채우는 쪽이 있을 때만 있고, 누르면 그 메뉴가 열린다(UE SOutputLog
// 1400–1427행).
TEST(ConsoleUi_OutputLogOpensItsSettingsMenu) {
    OutputLogBench plain;
    REQUIRE(plain.Make());
    CHECK(plain.log->SettingsButton() == nullptr);

    OutputLogBench bench;
    int32 fills = 0;
    bench.fillSettingsMenu = Delegate<Result<void>(MenuBuilder&, OutputLog&)>::CreateLambda(
        [&fills](MenuBuilder& menu, OutputLog& log) noexcept {
            ++fills;
            OutputLog* shown = &log;
            menu.AddEntry(Text::FromValue("Time"),
                          {.execute = Delegate<void()>::CreateLambda([shown]() noexcept {
                               shown->SetTimestamps(OutputLogTimestamps::SinceStart);
                           })});
            return Result<void>::Success();
        });
    REQUIRE(bench.Make());
    REQUIRE(bench.log->SettingsButton());
    REQUIRE(bench.log->SettingsButton()->Open());
    REQUIRE(bench.bench.Frame());
    CHECK(fills == 1);
}

// 시각은 이미 있는 줄에도 붙는다. 모르는 시각은 붙이지 않는다.
TEST(ConsoleUi_OutputLogShowsTimestamps) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    LogEvent event;
    event.category = "Engine";
    event.message = "Started";
    event.frame = 12034;
    event.utcTicks = DateTime::TryFromDate(2027, 1, 3, 4, 5, 6, 78).Value().Ticks();
    event.monotonicNanoseconds = bench.sink->CreatedNanoseconds() + 12'340'000'000ull;
    REQUIRE(bench.sink->Write(event));
    bench.log->Refresh();
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "unknown"));
    CHECK(bench.log->VisibleLineText(0) == "Engine: Started");
    bench.log->SetTimestamps(OutputLogTimestamps::Utc);
    REQUIRE(bench.log->VisibleLineCount() == 2);
    CHECK(bench.log->VisibleLineText(0) == "[2027.01.03-04.05.06:078][ 34]Engine: Started");
    CHECK(bench.log->VisibleLineText(1) == "Engine: unknown");
    bench.log->SetTimestamps(OutputLogTimestamps::SinceStart);
    CHECK(bench.log->VisibleLineText(0) == "[0012.34][ 34]Engine: Started");
    bench.log->SetTimestamps(OutputLogTimestamps::None);
    CHECK(bench.log->VisibleLineText(0) == "Engine: Started");
}

// 꺼 둔 분류의 이름은 로그가 오기 전에도 기억하고, 온 뒤에는 꺼진 채 보인다.
TEST(ConsoleUi_OutputLogRemembersHiddenCategories) {
    OutputLogBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(LogLevel::Info, "Engine", "a"));
    Array<String> names(bench.bench.allocator);
    for (const StringView name : {StringView("Asset"), StringView("Engine"), StringView("Late")}) {
        String copy(bench.bench.allocator);
        REQUIRE(copy.TryAssign(name));
        REQUIRE(names.TryPushBack(Move(copy)));
    }

    REQUIRE(bench.log->HideCategories(names.View()));
    REQUIRE(bench.Write(LogLevel::Info, "Asset", "b"));
    CHECK(bench.log->VisibleLineCount() == 0);
    CHECK(!bench.log->IsCategoryEnabled("Asset"));
    Array<String> hidden(bench.bench.allocator);
    REQUIRE(bench.log->HiddenCategories(hidden));
    CHECK(hidden.Size() == 3);
    bench.log->SetCategoryEnabled("Asset", true);
    hidden.Clear();
    REQUIRE(bench.log->HiddenCategories(hidden));
    CHECK(hidden.Size() == 2 && hidden[0].View() == "Engine" && hidden[1].View() == "Late");
}

} // namespace rocks::ui
