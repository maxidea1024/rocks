#include "CodeViewTestBench.h"
#include "ScriptedTextInput.h"

#include <TestSupport/NFailAllocator.h>
#include <ToolElements/Private/Code/CodeDiagnostics.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>

// 코드 편집기 진단의 시험이다(Docs/Design/UiToolkit 53.13.7·53.13.8절).

namespace rocks::ui {

namespace code_diagnostic_tests_file {

using namespace code_tests;

// 표지 칸(12)과 그 옆 여백(4)이 더해진다.
constexpr float MarkedGutter = CodeTestGutter + 16;
constexpr float MarkedTextLeft = CodeTestTextLeft + 16;
constexpr LinearColor ErrorColor{1, 0, 0, 1};
constexpr LinearColor WarningColor{0, 1, 0, 1};

CodeDiagnostic Found(CodeRange range, StringView message,
                     CodeDiagnosticSeverity severity = CodeDiagnosticSeverity::Error) noexcept {
    return {.range = range, .severity = severity, .message = Text::FromValue(message)};
}

TextLabel* TipLabel(Element* at) noexcept {
    while (at != nullptr && ElementCast<TextLabel>(at) == nullptr) {
        at = at->ChildCount() > 0 ? at->ChildAt(0) : nullptr;
    }

    return ElementCast<TextLabel>(at);
}

struct CodeDiagnosticBench : CodeViewBench {
    // 진단을 달고 색을 알아보기 쉽게 바꾼다.
    bool Mark(Span<const CodeDiagnostic> found) noexcept {
        CodeEditorStyle style = DefaultCodeEditorStyle();
        style.diagnosticError = ColorRef::Specified(ErrorColor);
        style.diagnosticWarning = ColorRef::Specified(WarningColor);
        return view->SetStyle(style) && view->SetDiagnostics(found) && Paint();
    }

    // 자리를 가리켰을 때의 툴팁이 expected인지다. 비어 있으면 툴팁이 없어야 한다.
    bool TipIs(Vec2 at, StringView expected) noexcept {
        return MoveTo(at) && ShownTipIs(expected);
    }

    // 포인터를 움직이지 않고 지금의 툴팁을 본다.
    bool ShownTipIs(StringView expected) noexcept {
        auto tip = view->MakeToolTip();
        if (!tip || !tip.Value()) {
            return expected.IsEmpty();
        }

        const TextLabel* label = TipLabel(tip.Value().Get());
        return label && label->GetText() == expected;
    }

    static Vec2 Cell(usize row, usize column) noexcept {
        return At(row, column) + Vec2{MarkedTextLeft - CodeTestTextLeft, 0};
    }
};

// color로 그은 물결이 [left, right]와 row번째 줄 안에 있는지다.
bool WaveIs(const PaintList& list, LinearColor color, usize row, float left, float right) noexcept {
    for (const PaintBox& box : list.Boxes()) {
        if (box.color != color || box.pointCount == 0) {
            continue;
        }

        const auto points =
            Span<const PaintPoint>(list.Points().Data() + box.pointOffset, box.pointCount);
        bool inside = true;
        for (const PaintPoint& point : points) {
            const Vec2 at = box.geometry.render.Apply(point.position);
            inside = inside && at.y > static_cast<float>(row) * CodeTestLine &&
                     at.y <= static_cast<float>(row + 1) * CodeTestLine;
        }

        const float begin = box.geometry.render.Apply(points[0].position).x;
        const float end = box.geometry.render.Apply(points[points.Size() - 1].position).x;
        if (inside && begin == left && end == right) {
            return true;
        }
    }

    return false;
}

TEST(ToolElements_CodeDiagnosticsFollowEdits) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("a\nb\nc\nd\ne"));
    CodeDiagnostics found(allocator, document);
    document.SetOnChanged(
        Delegate<void(const CodeChange&)>::CreateRaw(&found, &CodeDiagnostics::OnChanged));
    // 순서 없이 줘도 문서 순서이고, 문서 밖은 맞춘다.
    const CodeDiagnostic given[] = {Found({{9, 0}, {9, 4}}, "last"), Found({{0, 0}, {0, 1}}, "a"),
                                    Found({{3, 0}, {3, 1}}, "d"), Found({{1, 0}, {2, 1}}, "bc"),
                                    Found({{3, 0}, {3, 0}}, "d2")};
    REQUIRE(found.Set(given));
    REQUIRE(found.Items().Size() == 5);
    CHECK(found.Items()[2].range == CodeRange({3, 0}, {3, 1}) && found.Items()[3].range.IsEmpty());
    CHECK(found.Items()[4].range == CodeRange({4, 1}, {4, 1}));

    // 셋째 줄에 줄을 넣으면 걸친 것은 사라지고 뒤는 밀린다.
    REQUIRE(Edit(document, {{2, 0}, {2, 0}}, "x\ny\n"));
    REQUIRE(found.Items().Size() == 4);
    CHECK(found.Items()[0].range.begin.line == 0);
    CHECK(found.Items()[1].range == CodeRange({5, 0}, {5, 1}));
    CHECK(found.Items()[3].range.begin.line == 6);

    // 줄을 지우면 당겨진다.
    REQUIRE(Edit(document, {{1, 0}, {3, 0}}, ""));
    REQUIRE(found.Items().Size() == 4);
    CHECK(found.Items()[1].range.begin.line == 3 && found.Items()[3].range.begin.line == 4);

    REQUIRE(found.Set({}));
    CHECK(found.Items().IsEmpty());
}

TEST(ToolElements_CodeDiagnosticsKeepListOnFailure) {
    SystemAllocator allocator;
    rocks::test::NFailAllocator failing(allocator);
    CodeDocument document(allocator);
    REQUIRE(document.SetText("a\nb"));
    CodeDiagnostics found(failing, document);
    const CodeDiagnostic first[] = {Found({{1, 0}, {1, 1}}, "b")};
    REQUIRE(found.Set(first));
    const CodeDiagnostic second[] = {Found({{0, 0}, {0, 1}}, "a"), Found({{0, 0}, {0, 1}}, "a")};
    failing.FailFromAttempt(1);
    CHECK(found.Set(second).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    REQUIRE(found.Items().Size() == 1);
    CHECK(found.Items()[0].range.begin.line == 1);
}

TEST(ToolElements_CodeViewKeepsRoomForMarkers) {
    CodeDiagnosticBench bench;
    REQUIRE(bench.Make("abcd\nef"));
    CHECK(bench.view->GutterWidth() == CodeTestGutter && bench.view->Diagnostics().IsEmpty());
    const CodeDiagnostic found[] = {Found({{0, 1}, {0, 3}}, "bad")};
    REQUIRE(bench.Mark(found));
    CHECK(bench.view->GutterWidth() == MarkedGutter && bench.view->Diagnostics().Size() == 1);
    CHECK(bench.view->LineNumberBox(0)->max.x == MarkedGutter - 8);

    // 결과가 깨끗해져도 자리는 남아 글자가 움직이지 않는다.
    REQUIRE(bench.Mark({}));
    CHECK(bench.view->GutterWidth() == MarkedGutter && bench.view->Diagnostics().IsEmpty());
    bench.view->SetShowLineNumbers(false);
    REQUIRE(bench.Paint());
    CHECK(bench.view->GutterWidth() == 8 + 12 + 8);
}

TEST(ToolElements_CodeViewPaintsDiagnostics) {
    CodeDiagnosticBench bench;
    REQUIRE(bench.Make("abcdef\n  gh\n\nij"));
    const CodeDiagnostic found[] = {
        Found({{0, 1}, {0, 3}}, "bc"),
        Found({{1, 0}, {1, 0}}, "whole line", CodeDiagnosticSeverity::Warning),
        Found({{2, 0}, {2, 0}}, "empty line"), Found({{3, 2}, {3, 2}}, "line")};
    REQUIRE(bench.Mark(found));
    PaintList list(bench.allocator);
    REQUIRE(bench.view->OnPaint(list, 0));
    const float left = MarkedTextLeft;
    CHECK(WaveIs(list, ErrorColor, 0, left + CodeTestCell, left + 3 * CodeTestCell));
    // 구간이 비면 들여쓰기를 뺀 줄 전체이고, 빈 줄은 반 칸이다.
    CHECK(WaveIs(list, WarningColor, 1, left + 2 * CodeTestCell, left + 4 * CodeTestCell));
    CHECK(WaveIs(list, ErrorColor, 2, left, left + 0.5f * CodeTestCell));
    CHECK(WaveIs(list, ErrorColor, 3, left, left + 2 * CodeTestCell));
}

TEST(ToolElements_CodeViewDiagnosticToolTip) {
    CodeDiagnosticBench bench;
    REQUIRE(bench.Make("abcdef\nghi"));
    const CodeDiagnostic found[] = {
        Found({{0, 0}, {0, 4}}, "careful", CodeDiagnosticSeverity::Warning),
        Found({{0, 2}, {0, 6}}, "broken"),
        Found({{1, 0}, {1, 1}}, "note", CodeDiagnosticSeverity::Info)};
    REQUIRE(bench.Mark(found));
    CHECK(bench.TipIs(bench.Cell(0, 0), "careful"));
    // 겹치면 심한 것부터 한 줄씩이다. 표지는 그 줄의 것을 모두 보인다.
    CHECK(bench.TipIs(bench.Cell(0, 3), "broken\ncareful"));
    CHECK(bench.TipIs(bench.Cell(0, 5), "broken"));
    CHECK(bench.TipIs({12, 5}, "broken\ncareful"));
    CHECK(bench.TipIs(bench.Cell(1, 0), "note"));
    CHECK(bench.TipIs(bench.Cell(1, 2), "") && bench.TipIs({12, 95}, ""));

    // 고친 줄의 진단은 툴팁에서도 사라진다.
    REQUIRE(bench.Focus());
    CHECK(bench.TipIs(bench.Cell(1, 0), "note"));
    bench.SetCaret(1, 3);
    REQUIRE(bench.TypeText("x"));
    CHECK(bench.view->Diagnostics().Size() == 2 && bench.TipIs(bench.Cell(1, 0), ""));
}

// 포인터를 두고 스크롤하면 그 아래로 온 진단의 툴팁이 된다.
TEST(ToolElements_CodeViewDiagnosticToolTipFollowsScroll) {
    CodeDiagnosticBench bench;
    String text(bench.allocator);
    REQUIRE(MakeRows(40, text) && bench.Make(text.View()));
    const CodeDiagnostic found[] = {Found({{12, 0}, {12, 3}}, "here")};
    REQUIRE(bench.Mark(found));
    CHECK(bench.TipIs(bench.Cell(2, 1), ""));
    bench.view->SetScrollTop(10 * CodeTestLine);
    REQUIRE(bench.Paint());
    CHECK(bench.ShownTipIs("here"));
    bench.view->SetScrollTop(0);
    REQUIRE(bench.Paint());
    CHECK(bench.ShownTipIs(""));
}

// 여러 줄을 고른 채 조합하면 그 줄의 진단은 가려지고 아래 것은 당겨진다. 취소하면 모두 돌아온다.
TEST(ToolElements_CodeDiagnosticsSurviveComposition) {
    CodeDiagnosticBench bench;
    REQUIRE(bench.Make("one\ntwo\nthree\nfour") && bench.Focus());
    const CodeDiagnostic found[] = {Found({{0, 0}, {0, 1}}, "first"),
                                    Found({{1, 0}, {1, 2}}, "inside"),
                                    Found({{3, 0}, {3, 4}}, "below")};
    REQUIRE(bench.Mark(found));
    bench.view->Select({{0, 1}, {2, 2}});
    ScriptedTextInput ime(*bench.view);
    ime.Compose("ㅎ");
    REQUIRE(bench.Paint());
    CHECK(bench.view->Diagnostics().Size() == 3);
    {
        PaintList list(bench.allocator);
        REQUIRE(bench.view->OnPaint(list, 0));
        CHECK(WaveIs(list, ErrorColor, 1, MarkedTextLeft, MarkedTextLeft + 4 * CodeTestCell));
        CHECK(!WaveIs(list, ErrorColor, 0, MarkedTextLeft, MarkedTextLeft + CodeTestCell));
    }

    CHECK(bench.TipIs(bench.Cell(1, 0), "below") && bench.TipIs(bench.Cell(0, 0), ""));

    ime.Cancel();
    REQUIRE(bench.Paint());
    CHECK(bench.view->Diagnostics().Size() == 3);
    CHECK(bench.TipIs(bench.Cell(0, 0), "first") && bench.TipIs(bench.Cell(1, 0), "inside"));
    CHECK(bench.TipIs(bench.Cell(3, 0), "below"));

    // 조합하는 동안 새 목록을 받아도 자리는 치우기 전 문서의 것이다.
    ime.Compose("ㅎ");
    REQUIRE(bench.view->SetDiagnostics(found) && bench.Paint());
    CHECK(bench.TipIs(bench.Cell(1, 0), "below"));

    // 확정하면 고친 줄의 것만 사라진다.
    ime.Commit("하");
    REQUIRE(bench.Paint());
    CHECK(bench.view->Diagnostics().Size() == 1 && bench.TipIs(bench.Cell(1, 0), "below"));
}

} // namespace code_diagnostic_tests_file

} // namespace rocks::ui
