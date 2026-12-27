#include "CodeViewTestBench.h"

#include <Base/InitializerList.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>

// 코드 편집기 화면의 배치·편집·키·포인터 시험이다(Docs/Design/UiToolkit 53.13.4·53.13.8절).

namespace rocks::ui {

namespace code_view_tests_file {

using namespace code_tests;
using input::Key;

TEST(ToolElements_CodeViewRejectsBadArguments) {
    SystemAllocator allocator;
    CodeView bare(allocator, {}, {});
    CHECK(bare.Initialize({}).Error() == ErrorCode::InvalidArgument);
    CHECK(bare.SetText("a").Error() == ErrorCode::NotReady);
    CHECK(!bare.Undo());

    CodeViewBench bench;
    REQUIRE(bench.Make("a"));
    CodeView& view = *bench.view;
    CHECK(view.Initialize({}).Error() == ErrorCode::AlreadyExists);
    CHECK(view.SetFontSize(0).Error() == ErrorCode::InvalidArgument);
    CodeEditorStyle style = DefaultCodeEditorStyle();
    style.gutterGap = -1;
    CHECK(view.SetStyle(style).Error() == ErrorCode::InvalidArgument);
    CHECK(view.Style() == DefaultCodeEditorStyle());

    CodeView other(allocator, bench.shaper, {});
    CHECK(other.Initialize({.fontSize = -1}).Error() == ErrorCode::InvalidArgument);
    CHECK(other.Initialize({.indent = {.width = 0}}).Error() == ErrorCode::InvalidArgument);
    CHECK(other.Initialize({.indent = {.width = CodeMaxTabWidth + 1}}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(other.Initialize({}));
}

TEST(ToolElements_CodeViewLaysOutLinesAndNumbers) {
    CodeViewBench bench;
    REQUIRE(bench.Make("ab\n\tc\n\nlast"));
    CodeView& view = *bench.view;
    CHECK(view.LineHeight() == CodeTestLine);
    CHECK(view.GutterWidth() == CodeTestGutter);
    CHECK(view.ViewSize() == Vec2(CodeTestViewport.x - CodeTestTextLeft, CodeTestViewport.y));
    CHECK(view.ContentHeight() == 40.0);
    // 가장 긴 줄은 탭을 편 다섯 칸이고 caret 폭이 더해진다.
    CHECK(view.ContentWidth() == 5 * CodeTestCell + 1);

    const auto number = view.LineNumberBox(1);
    REQUIRE(number);
    CHECK(number->min == Vec2(16, 10) && number->max == Vec2(20, 20));
    CHECK(!view.LineNumberBox(4));

    bench.SetCaret(1, 1);
    const auto caret = view.CaretBox();
    REQUIRE(caret);
    CHECK(caret->min == Vec2(CodeTestTextLeft + 4 * CodeTestCell, 10));

    view.SetShowLineNumbers(false);
    REQUIRE(bench.Paint());
    CHECK(view.GutterWidth() == 0 && !view.LineNumberBox(1));
    CHECK(view.CaretBox()->min.x == 4 + 4 * CodeTestCell);
}

// 줄이 1,000개를 넘으면 줄 번호 칸이 넓어진다.
TEST(ToolElements_CodeViewGutterFollowsDigitCount) {
    CodeViewBench bench;
    String text(bench.allocator);
    REQUIRE(MakeRows(1000, text));
    REQUIRE(bench.Make(text.View()));
    CHECK(bench.view->GutterWidth() == CodeTestGutter + CodeTestCell);
}

// 셰이핑 비용은 문서 크기와 무관하다.
TEST(ToolElements_CodeViewShapesOnlyVisibleLines) {
    uint32 counts[2][4] = {};
    const usize sizes[] = {1000, 100000};
    for (usize i = 0; i < 2; ++i) {
        CodeViewBench bench;
        String text(bench.allocator);
        REQUIRE(MakeRows(sizes[i], text));
        REQUIRE(bench.Make(text.View()));
        const auto take = [&](uint32& out) noexcept {
            out = bench.shaper->shapeCalls;
            bench.shaper->shapeCalls = 0;
        };
        take(counts[i][0]);
        bench.view->SetScrollTop(CodeTestLine);
        REQUIRE(bench.Paint());
        take(counts[i][1]);
        bench.view->SetScrollTop(CodeTestLine + CodeTestViewport.y);
        REQUIRE(bench.Paint());
        take(counts[i][2]);
        REQUIRE(bench.Focus());
        REQUIRE(bench.TypeText("x"));
        take(counts[i][3]);
    }

    for (usize i = 0; i < 4; ++i) {
        CHECK(counts[0][i] == counts[1][i]);
    }

    // 숫자 하나와 보이는 열 줄이다. 한 줄 스크롤은 새 줄 하나, 한 쪽 스크롤은 열 줄이다.
    CHECK(counts[0][0] == 11);
    CHECK(counts[0][1] == 1);
    CHECK(counts[0][2] == 10);
}

TEST(ToolElements_CodeViewRecolorsWithoutShaping) {
    CodeViewBench bench;
    REQUIRE(bench.Make("int a;\nint b;"));
    bench.shaper->shapeCalls = 0;
    REQUIRE(bench.view->SetTokenizer(MakeTokenizer(bench.allocator)));
    CodeEditorStyle style = DefaultCodeEditorStyle();
    style.syntax.type = ColorRef::Specified({1, 0, 0, 1});
    REQUIRE(bench.view->SetStyle(style));
    REQUIRE(bench.Paint());
    CHECK(bench.shaper->shapeCalls == 0);

    // 글꼴이 바뀌면 다시 셰이핑한다(숫자와 두 줄).
    REQUIRE(bench.view->SetFontSize(16));
    REQUIRE(bench.Paint());
    CHECK(bench.shaper->shapeCalls == 3);
    CHECK(bench.view->LineHeight() == 20);
    bench.shaper->shapeCalls = 0;
    SwitchTestFontLanguage(bench.app, *bench.shaper);
    REQUIRE(bench.Paint());
    CHECK(bench.shaper->shapeCalls == 3);
    CHECK(bench.view->LineHeight() == 24);
}

TEST(ToolElements_CodeViewTypesAndUndoes) {
    CodeViewBench bench;
    REQUIRE(bench.Make("ab\ncd"));
    REQUIRE(bench.Focus());
    bench.SetCaret(0, 1);
    REQUIRE(bench.TypeText("xyz"));
    CHECK(bench.Is("axyzb\ncd") && bench.CaretIs(0, 4));
    CHECK(bench.changes == 3);
    // 글자 키는 뒤따라 오는 Text를 위해 삼킨다.
    CHECK(bench.Tap(Key::W));
    CHECK(bench.Is("axyzb\ncd"));

    CHECK(bench.Tap(Key::Enter));
    CHECK(bench.Is("axyz\nb\ncd") && bench.CaretIs(1, 0));
    CHECK(bench.Control(Key::Z));
    CHECK(bench.Is("axyzb\ncd") && bench.CaretIs(0, 4));
    CHECK(bench.Control(Key::Z));
    CHECK(bench.Is("ab\ncd") && bench.CaretIs(0, 1));
    CHECK(bench.Control(Key::Y));
    CHECK(bench.Is("axyzb\ncd") && bench.CaretIs(0, 4));

    // caret을 옮기고 친 글자는 새 되돌리기 칸이다.
    CHECK(bench.Tap(Key::Left) && bench.Tap(Key::Right));
    REQUIRE(bench.TypeText("w"));
    CHECK(bench.view->Undo());
    CHECK(bench.Is("axyzb\ncd"));
}

TEST(ToolElements_CodeViewErases) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one two\nthree"));
    REQUIRE(bench.Focus());
    bench.SetCaret(1, 0);
    CHECK(bench.Tap(Key::Backspace));
    CHECK(bench.Is("one twothree") && bench.CaretIs(0, 7));
    CHECK(bench.Control(Key::Backspace));
    CHECK(bench.Is("one three") && bench.CaretIs(0, 4));
    CHECK(bench.Tap(Key::Delete));
    CHECK(bench.Is("one hree"));
    CHECK(bench.Control(Key::Delete));
    CHECK(bench.Is("one ") && bench.CaretIs(0, 4));
    bench.view->Select({{0, 1}, {0, 3}});
    CHECK(bench.Tap(Key::Backspace));
    CHECK(bench.Is("o ") && bench.CaretIs(0, 1));
}

TEST(ToolElements_CodeViewMovesCaret) {
    CodeViewBench bench;
    REQUIRE(bench.Make("  first line\nab\nthird line"));
    REQUIRE(bench.Focus());
    bench.SetCaret(0, 9);
    // 짧은 줄을 지나도 가로 위치로 돌아온다.
    CHECK(bench.Tap(Key::Down) && bench.CaretIs(1, 2));
    CHECK(bench.Tap(Key::Down) && bench.CaretIs(2, 9));
    CHECK(bench.Tap(Key::Up) && bench.Tap(Key::Up) && bench.CaretIs(0, 9));

    CHECK(bench.Tap(Key::Home) && bench.CaretIs(0, 2));
    CHECK(bench.Tap(Key::Home) && bench.CaretIs(0, 0));
    CHECK(bench.Tap(Key::Home) && bench.CaretIs(0, 2));
    CHECK(bench.Tap(Key::End) && bench.CaretIs(0, 12));
    CHECK(bench.Tap(Key::Right) && bench.CaretIs(1, 0));
    CHECK(bench.Tap(Key::Left) && bench.CaretIs(0, 12));
    CHECK(bench.Control(Key::Left) && bench.CaretIs(0, 8));
    CHECK(bench.Control(Key::Left) && bench.CaretIs(0, 2));
    CHECK(bench.Control(Key::Right) && bench.CaretIs(0, 8));
    CHECK(bench.Control(Key::End) && bench.CaretIs(2, 10));
    CHECK(bench.Control(Key::Home) && bench.CaretIs(0, 0));

    // Shift는 넓히고, 화살표는 선택의 끝으로 접는다.
    CHECK(bench.Shift(Key::Down) && bench.SelectionIs({0, 0}, {1, 0}));
    CHECK(bench.Tap(Key::Right) && bench.CaretIs(1, 0));
    CHECK(bench.Control(Key::A) && bench.SelectionIs({0, 0}, {2, 10}));
    CHECK(bench.Tap(Key::Left) && bench.CaretIs(0, 0));
}

// 한글·이모지·결합 문자·탭이 섞인 줄이다.
TEST(ToolElements_CodeViewMovesByCharacter) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a\t한😀b"));
    REQUIRE(bench.Focus());
    const usize stops[] = {1, 2, 5, 9, 10};
    for (const usize stop : stops) {
        CHECK(bench.Tap(Key::Right) && bench.CaretIs(0, stop));
    }

    // 탭 안을 누르면 가까운 쪽 끝이다. 탭은 1–4칸을 차지한다.
    REQUIRE(bench.Click(bench.At(0, 1)));
    CHECK(bench.CaretIs(0, 1));
    REQUIRE(bench.Click(bench.At(0, 3)));
    CHECK(bench.CaretIs(0, 2));
    CHECK(bench.Tap(Key::Backspace));
    CHECK(bench.Is("a한😀b"));
    CHECK(bench.Tap(Key::Delete));
    CHECK(bench.Is("a😀b"));
}

TEST(ToolElements_CodeViewScrolls) {
    CodeViewBench bench;
    String text(bench.allocator);
    REQUIRE(MakeRows(50, text));
    REQUIRE(bench.Make(text.View()));
    CodeView& view = *bench.view;
    REQUIRE(bench.Focus());

    CHECK(bench.Control(Key::Down));
    CHECK(view.ScrollTop() == 10 && bench.CaretIs(0, 0));
    CHECK(bench.Control(Key::Up) && view.ScrollTop() == 0);
    CHECK(bench.Tap(Key::PageDown));
    CHECK(view.ScrollTop() == 100 && bench.CaretIs(10, 0));
    CHECK(bench.Tap(Key::PageUp));
    CHECK(view.ScrollTop() == 0 && bench.CaretIs(0, 0));
    bench.SetCaret(20, 0);
    // 화면 밖으로 옮기면 그 줄이 가운데에 온다.
    CHECK(view.ScrollTop() == 155);

    REQUIRE(bench.Wheel(1));
    CHECK(view.ScrollTop() == 107);
    view.SetScrollTop(1.0e9);
    CHECK(view.ScrollTop() == 400);
    // 읽기 전용이어도 스크롤한다. SetText는 처음으로 돌아간다.
    REQUIRE(view.SetText("a"));
    CHECK(view.ScrollTop() == 0 && bench.CaretIs(0, 0));
}

TEST(ToolElements_CodeViewScrollsSideways) {
    CodeViewBench bench;
    // 60칸이라 50칸짜리 화면을 넘는다.
    REQUIRE(bench.Make("0123456789012345678901234567890123456789"
                       "01234567890123456789"));
    REQUIRE(bench.Focus());
    CHECK(bench.Tap(Key::End));
    CHECK(bench.view->ScrollLeft() == 60 * CodeTestCell + 1 - 200);
    // 줄 번호 칸은 제자리에 있다.
    CHECK(bench.view->LineNumberBox(0)->min.x == 16);
    (void)bench.Key(Key::LeftShift);
    REQUIRE(bench.Wheel(1));
    (void)bench.Key(Key::LeftShift, false);
    CHECK(bench.view->ScrollLeft() == 0 && bench.view->ScrollTop() == 0);
}

TEST(ToolElements_CodeViewZoomsWithControlWheel) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a"));
    float told = 0;
    bench.view->SetOnFontSizeChanged(
        Delegate<void(float)>::CreateLambda([&](float size) noexcept { told = size; }));
    (void)bench.Key(Key::LeftControl);
    REQUIRE(bench.Wheel(1));
    CHECK(told == 9 && bench.view->FontSize() == 9);
    for (int32 i = 0; i < 10; ++i) {
        REQUIRE(bench.Wheel(-1));
    }

    CHECK(told == CodeMinFontSize && bench.view->FontSize() == CodeMinFontSize);
    (void)bench.Key(Key::LeftControl, false);
}

// 줄 높이가 글꼴 크기에 비례하지 않아도 맨 위 줄이 그대로다.
TEST(ToolElements_CodeViewZoomKeepsTheTopLine) {
    CodeViewBench bench;
    String text(bench.allocator);
    REQUIRE(MakeRows(2000, text) && bench.Make(text.View()));
    bench.view->SetScrollTop(1500 * CodeTestLine);
    REQUIRE(bench.Paint());
    // 크기 9의 줄 높이가 10에서 14로 뛴다.
    bench.shaper->lineHeightScale = 14.0f / 9.0f;
    REQUIRE(bench.view->SetFontSize(9) && bench.Paint());
    CHECK(bench.view->LineHeight() > 13.9f && bench.view->LineHeight() < 14.1f);
    CHECK(bench.view->PositionAt({40, 1}).line == 1500);
}

// 여러 곳을 한 번에 바꿔 줄이 늘어도 폭이 새로 만든 편집기와 같다.
TEST(ToolElements_CodeViewReplacesManyLines) {
    CodeViewBench bench;
    String text(bench.allocator);
    constexpr usize Rows = 3000;
    REQUIRE(MakeRows(Rows, text) && bench.Make(text.View()));
    const float before = bench.view->ContentWidth();
    Array<CodeReplacement> replacements(bench.allocator);
    REQUIRE(replacements.TryReserve(Rows));
    for (usize i = 0; i < Rows; ++i) {
        const StringView piece = i == 7 ? "a much longer line\nrow" : "r\nw";
        REQUIRE(replacements.TryPushBack({{{i, 0}, {i, 3}}, piece}));
    }

    REQUIRE(bench.view->ReplaceMany(replacements.View(), CodeSelection::At({0, 0})));
    REQUIRE(bench.Paint());
    CHECK(bench.view->Document().LineCount() == 2 * Rows);
    String changed(bench.allocator);
    REQUIRE(bench.view->Document().CopyText(changed));
    CodeViewBench fresh;
    REQUIRE(fresh.Make(changed.View()));
    CHECK(bench.view->ContentWidth() == fresh.view->ContentWidth());
    CHECK(bench.view->ContentWidth() > before);
    CHECK(bench.view->Undo() && bench.Paint());
    CHECK(bench.view->ContentWidth() == before && bench.Is(text.View()));
}

TEST(ToolElements_CodeViewSelectsWithPointer) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one two\nthree\nfour"));
    REQUIRE(bench.Click(bench.At(0, 5)));
    CHECK(bench.view->IsFocused() && bench.CaretIs(0, 5));

    (void)bench.Key(Key::LeftShift);
    REQUIRE(bench.Click(bench.At(1, 2)));
    (void)bench.Key(Key::LeftShift, false);
    CHECK(bench.SelectionIs({0, 5}, {1, 2}));

    // 두 번 누르면 단어, 끌면 단어 단위로 넓힌다.
    REQUIRE(bench.Press(bench.At(0, 5), 2));
    CHECK(bench.SelectionIs({0, 4}, {0, 7}));
    REQUIRE(bench.MoveTo(bench.At(0, 1)));
    CHECK(bench.SelectionIs({0, 7}, {0, 0}));
    REQUIRE(bench.MoveTo(bench.At(1, 1)));
    CHECK(bench.SelectionIs({0, 4}, {1, 5}));
    REQUIRE(bench.Release(bench.At(1, 1)));

    REQUIRE(bench.Click(bench.At(1, 1), 3));
    CHECK(bench.SelectionIs({1, 0}, {1, 5}));
}

TEST(ToolElements_CodeViewSelectsLinesFromGutter) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one\ntwo\nthree\nfour"));
    REQUIRE(bench.Press({5, 15}));
    CHECK(bench.SelectionIs({1, 0}, {2, 0}));
    REQUIRE(bench.MoveTo({5, 25}));
    CHECK(bench.SelectionIs({1, 0}, {3, 0}));
    REQUIRE(bench.MoveTo({5, 5}));
    CHECK(bench.SelectionIs({2, 0}, {0, 0}));
    REQUIRE(bench.Release({5, 5}));
    // 마지막 줄은 줄바꿈이 없어 글의 끝까지다.
    REQUIRE(bench.Click({5, 35}));
    CHECK(bench.SelectionIs({3, 0}, {3, 4}));
}

TEST(ToolElements_CodeViewScrollsWhileDraggingOutside) {
    CodeViewBench bench;
    String text(bench.allocator);
    REQUIRE(MakeRows(100, text));
    REQUIRE(bench.Make(text.View()));
    REQUIRE(bench.Frame(0));
    REQUIRE(bench.Press(bench.At(2, 0)));
    // 아래로 50 px 벗어나면 한 줄 넘게 스크롤하며 선택을 넓힌다.
    REQUIRE(bench.MoveTo({40, 150}));
    REQUIRE(bench.Frame(0.1));
    const double first = bench.view->ScrollTop();
    CHECK(first > 0);
    REQUIRE(bench.Frame(0.1));
    CHECK(bench.view->ScrollTop() > first);
    CHECK((bench.view->Selection().anchor == CodePosition{2, 0}));
    CHECK(bench.Caret().line > 10);

    // 돌아오면 멈춘다.
    REQUIRE(bench.MoveTo({40, 50}));
    const double stopped = bench.view->ScrollTop();
    REQUIRE(bench.Frame(0.1));
    CHECK(bench.view->ScrollTop() == stopped);
    REQUIRE(bench.Release({40, 50}));
}

TEST(ToolElements_CodeViewUsesClipboard) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one\ntwo"));
    REQUIRE(bench.Focus());
    bench.view->Select({{0, 1}, {1, 1}});
    CHECK(bench.Control(Key::C));
    CHECK(StringView(codeTestClipboard.data, codeTestClipboard.size) == "ne\nt");
    CHECK(bench.Control(Key::X));
    CHECK(bench.Is("owo") && bench.CaretIs(0, 1));
    REQUIRE(WriteCodeTestClipboard("a\r\nb"));
    CHECK(bench.Control(Key::V));
    CHECK(bench.Is("oa\nbwo") && bench.CaretIs(1, 1));
    CHECK(bench.changes == 2);
    CHECK(bench.view->Undo() && bench.Is("owo"));
}

// UE가 함께 받는 옛 Windows 단축키다.
TEST(ToolElements_CodeViewAlternativeShortcuts) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one two") && bench.Focus());
    bench.view->Select({{0, 0}, {0, 3}});
    CHECK(bench.Control(Key::Insert));
    CHECK(StringView(codeTestClipboard.data, codeTestClipboard.size) == "one");
    bench.SetCaret(0, 7);
    CHECK(bench.Shift(Key::Insert) && bench.Is("one twoone"));
    bench.view->Select({{0, 4}, {0, 7}});
    CHECK(bench.Shift(Key::Delete) && bench.Is("one one"));
    CHECK(StringView(codeTestClipboard.data, codeTestClipboard.size) == "two");
    // 고른 글이 없으면 뒤 글자를 지우기만 한다.
    CHECK(bench.Shift(Key::Delete) && bench.Is("one ne"));
    CHECK(StringView(codeTestClipboard.data, codeTestClipboard.size) == "two");

    const Key alt[] = {Key::LeftAlt};
    const Key altShift[] = {Key::LeftAlt, Key::LeftShift};
    CHECK(bench.Tap(Key::Backspace, alt) && bench.Is("one one"));
    CHECK(bench.Tap(Key::Backspace, alt) && bench.Is("one twoone"));
    CHECK(bench.Tap(Key::Backspace, altShift) && bench.Is("one one"));
}

TEST(ToolElements_CodeViewReadOnlyKeepsText) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one two", {.readOnly = true}));
    REQUIRE(bench.Focus());
    REQUIRE(bench.TypeText("x"));
    (void)bench.Tap(Key::Enter);
    (void)bench.Tap(Key::Backspace);
    REQUIRE(WriteCodeTestClipboard("zz"));
    (void)bench.Control(Key::V);
    bench.view->Select({{0, 0}, {0, 3}});
    (void)bench.Control(Key::X);
    CHECK(bench.Is("one two") && bench.changes == 0);
    CHECK(codeTestClipboard.size == 2);
    CHECK(bench.Control(Key::C));
    CHECK(StringView(codeTestClipboard.data, codeTestClipboard.size) == "one");

    // 코드로는 바꿀 수 있고 알림이 온다.
    const CodeReplacement edits[] = {{{{0, 0}, {0, 3}}, "1"}, {{{0, 4}, {0, 7}}, "2"}};
    REQUIRE(bench.view->ReplaceMany(edits, CodeSelection::At({0, 3})));
    CHECK(bench.Is("1 2") && bench.CaretIs(0, 3) && bench.changes == 1);
    CHECK(!bench.view->Undo());
    // 되돌리기 키는 부모에게 간다.
    CHECK(!bench.Control(Key::Z) && !bench.Control(Key::Y));
    bench.view->SetReadOnly(false);
    CHECK(bench.Control(Key::Z) && bench.Is("one two"));
}

// 다시 만든 글을 넣어도 보던 자리와 선택이 그대로다. 초점이 있어도 caret으로 돌아가지 않는다.
TEST(ToolElements_CodeViewSetTextInPlaceKeepsTheView) {
    for (const bool isFocused : {false, true}) {
        CodeViewBench bench;
        String text(bench.allocator);
        REQUIRE(MakeRows(50, text));
        REQUIRE(bench.Make(text.View(), {.readOnly = true}));
        CodeView& view = *bench.view;
        REQUIRE(!isFocused || bench.Focus());
        view.Select({{2, 0}, {2, 3}});
        REQUIRE(bench.Paint());
        view.SetScrollTop(200);
        REQUIRE(bench.Paint());

        String longer(bench.allocator);
        REQUIRE(MakeRows(60, longer));
        REQUIRE(view.SetTextInPlace(longer.View()) && bench.Paint());
        CHECK(view.Document().LineCount() == 60);
        CHECK(view.ScrollTop() == 200 && bench.SelectionIs({2, 0}, {2, 3}));

        // 짧아지면 가까운 자리다.
        REQUIRE(view.SetTextInPlace("a") && bench.Paint());
        CHECK(view.ScrollTop() == 0 && bench.SelectionIs({0, 1}, {0, 1}));
        CHECK(!view.Undo() && bench.changes == 0);
    }
}

TEST(ToolElements_CodeViewAppliesAndCommits) {
    CodeViewBench bench;
    REQUIRE(bench.Make("a"));
    REQUIRE(bench.Focus());
    const Key alt[] = {Key::LeftAlt};
    CHECK(bench.Tap(Key::Enter, alt));
    CHECK(bench.applies == 1 && bench.Is("a"));
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.commits == 1 && !bench.view->IsFocused());
}

// 메뉴가 열린 동안에는 초점을 잃은 것으로 보지 않는다.
TEST(ToolElements_CodeViewContextMenu) {
    CodeViewBench bench;
    REQUIRE(bench.Make("one two"));
    REQUIRE(bench.Focus());
    bench.view->Select({{0, 0}, {0, 3}});
    PointerEvent press{PointerEventType::Down, bench.At(0, 1)};
    press.button = input::MouseButton::Right;
    PointerEvent release = press;
    release.type = PointerEventType::Up;
    // 선택 안을 누르면 선택이 남는다.
    REQUIRE(bench.Send(press) && bench.Send(release));
    CHECK(bench.view->IsContextMenuOpen());
    CHECK(bench.SelectionIs({0, 0}, {0, 3}) && bench.commits == 0);
    (void)bench.Tap(Key::Escape);
    CHECK(!bench.view->IsContextMenuOpen());
    CHECK(bench.view->IsFocused() && bench.commits == 0);
}

// 줄바꿈까지 고르면 반 칸을 더 칠하고, 칠은 줄마다 한 조각이다.
TEST(ToolElements_CodeViewPaintsSelection) {
    CodeViewBench bench;
    REQUIRE(bench.Make("abcd\nef"));
    REQUIRE(bench.Focus());
    CodeEditorStyle style = DefaultCodeEditorStyle();
    style.selection = ColorRef::Specified({1, 0, 0, 1});
    REQUIRE(bench.view->SetStyle(style));
    bench.view->Select({{0, 1}, {1, 1}});
    REQUIRE(bench.Paint());
    PaintList list(bench.allocator);
    REQUIRE(bench.view->OnPaint(list, 0));
    float widths[3] = {};
    usize count = 0;
    for (const PaintBox& box : list.Boxes()) {
        if (box.color == LinearColor{1, 0, 0, 1} && count < 3) {
            widths[count++] = box.geometry.size.x;
        }
    }

    CHECK(count == 3);
    CHECK(widths[0] == 3 * CodeTestCell && widths[1] == CodeTestCell * 0.5f);
    CHECK(widths[2] == CodeTestCell);
}

} // namespace code_view_tests_file

} // namespace rocks::ui
