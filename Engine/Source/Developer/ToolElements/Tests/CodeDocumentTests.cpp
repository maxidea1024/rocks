#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

#include "CodeTestSupport.h"

// 줄 단위 문서 시험이다(Docs/Design/UiToolkit 53.13.3·53.13.8절).

namespace rocks::ui {

namespace code_document_tests_file {

using namespace code_tests;

TEST(ToolElements_CodeDocumentReadsEveryLineEnding) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    CHECK(document.LineCount() == 1);
    CHECK(document.End() == (CodePosition{0, 0}));
    CHECK(TextIs(document, ""));

    REQUIRE(document.SetText("a\r\nb\r\n"));
    CHECK(document.LineCount() == 3);
    CHECK(document.Line(1) == "b");
    CHECK(document.GetLineEnding() == LineEnding::CrLf);
    CHECK(TextIs(document, "a\r\nb\r\n"));

    // 섞인 줄 끝은 처음 만난 형식이 된다.
    REQUIRE(document.SetText("a\rb\nc\r\nd"));
    CHECK(document.LineCount() == 4);
    CHECK(TextIs(document, "a\rb\rc\rd"));
    document.SetLineEnding(LineEnding::Lf);
    CHECK(TextIs(document, "a\nb\nc\nd"));
    CHECK(document.IsModified());

    // 잘못된 UTF-8은 받지 않고 글을 그대로 둔다.
    CHECK(document.SetText("\xC3").Error() == ErrorCode::InvalidArgument);
    CHECK(document.LineCount() == 4);
}

TEST(ToolElements_CodeDocumentReplacesAndRestores) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("one\ntwo\nthree"));
    CHECK(!document.IsModified());

    auto end = Edit(document, {{0, 1}, {2, 2}}, "X\r\nY");
    REQUIRE(end);
    CHECK(end.Value() == (CodePosition{1, 1}));
    CHECK(TextIs(document, "oX\nYree"));
    CHECK(document.IsModified());

    auto undone = document.Undo();
    REQUIRE(undone);
    CHECK(undone.Value() == CodeSelection::At({0, 1}));
    CHECK(TextIs(document, "one\ntwo\nthree"));
    CHECK(!document.IsModified());
    CHECK(!document.CanUndo());
    CHECK(document.Undo().Error() == ErrorCode::NotFound);

    auto redone = document.Redo();
    REQUIRE(redone);
    CHECK(redone.Value() == CodeSelection::At({1, 1}));
    CHECK(TextIs(document, "oX\nYree"));

    String copied(allocator);
    REQUIRE(document.CopyRange({{0, 1}, {1, 2}}, copied));
    CHECK(copied.View() == "X\nYr");
}

TEST(ToolElements_CodeDocumentRejectsBadRanges) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("가나\nb"));
    // 글자 가운데, 줄 밖, 문서 밖, 뒤집힌 구간이다.
    CHECK(Edit(document, {{0, 1}, {0, 3}}, "").Error() == ErrorCode::InvalidArgument);
    CHECK(Edit(document, {{1, 0}, {1, 2}}, "").Error() == ErrorCode::InvalidArgument);
    CHECK(Edit(document, {{1, 0}, {2, 0}}, "").Error() == ErrorCode::InvalidArgument);
    CHECK(Edit(document, {{1, 1}, {1, 0}}, "").Error() == ErrorCode::InvalidArgument);
    CHECK(Edit(document, {{0, 0}, {0, 3}}, "\xFF").Error() == ErrorCode::InvalidArgument);
    CHECK(TextIs(document, "가나\nb"));
    CHECK(!document.CanUndo());

    CHECK(document.Clamp({0, 4}) == (CodePosition{0, 3}));
    CHECK(document.Clamp({0, 99}) == (CodePosition{0, 6}));
    CHECK(document.Clamp({9, 0}) == document.End());
}

TEST(ToolElements_CodeDocumentReplacesManyInOneStep) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("aXbX\nc\nX"));
    Array<CodeChange> changes(allocator);
    document.SetOnChanged(Delegate<void(const CodeChange&)>::CreateLambda(
        [&changes](const CodeChange& change) noexcept { (void)changes.TryPushBack(change); }));

    // 같은 줄의 두 구간은 한 묶음이고, 줄이 늘어난 만큼 뒤 변경의 자리가 밀린다.
    const CodeReplacement edits[] = {
        {{{0, 1}, {0, 2}}, "1\n2"}, {{{0, 3}, {0, 4}}, "3"}, {{{2, 0}, {2, 1}}, "4"}};
    const CodeSelection before = CodeSelection::At({0, 1});
    const CodeSelection after = CodeSelection::At({3, 1});
    REQUIRE(document.ReplaceMany(edits, before, after));
    CHECK(TextIs(document, "a1\n2b3\nc\n4"));
    REQUIRE(changes.Size() == 2);
    CHECK(changes[0] == (CodeChange{0, 1, 2}));
    CHECK(changes[1] == (CodeChange{3, 1, 1}));

    auto undone = document.Undo();
    REQUIRE(undone);
    CHECK(undone.Value() == before);
    CHECK(TextIs(document, "aXbX\nc\nX"));
    auto redone = document.Redo();
    REQUIRE(redone);
    CHECK(redone.Value() == after);
    CHECK(TextIs(document, "a1\n2b3\nc\n4"));

    // 겹치거나 순서가 뒤집힌 구간은 받지 않는다.
    const CodeReplacement overlapped[] = {{{{0, 0}, {0, 2}}, ""}, {{{0, 1}, {0, 2}}, ""}};
    CHECK(document.ReplaceMany(overlapped, before, after).Error() == ErrorCode::InvalidArgument);
    CHECK(TextIs(document, "a1\n2b3\nc\n4"));
}

TEST(ToolElements_CodeDocumentMergesTypingByWord) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText(""));
    usize column = 0;
    for (const char letter : StringView("ab  cd")) {
        REQUIRE(Type(document, {0, column}, StringView(&letter, 1)));
        ++column;
    }

    // "ab  "와 "cd"가 한 칸씩이다.
    REQUIRE(document.Undo());
    CHECK(TextIs(document, "ab  "));
    REQUIRE(document.Undo());
    CHECK(TextIs(document, ""));
    CHECK(!document.CanUndo());
    REQUIRE(document.Redo());
    REQUIRE(document.Redo());
    CHECK(TextIs(document, "ab  cd"));

    // caret을 옮겼거나 저장한 뒤에는 새 칸이다.
    REQUIRE(Type(document, {0, 6}, "e"));
    document.BreakMerge();
    REQUIRE(Type(document, {0, 7}, "f"));
    document.MarkSaved();
    REQUIRE(Type(document, {0, 8}, "g"));
    CHECK(document.IsModified());
    REQUIRE(document.Undo());
    CHECK(TextIs(document, "ab  cdef"));
    CHECK(!document.IsModified());
    REQUIRE(document.Undo());
    CHECK(TextIs(document, "ab  cde"));
    CHECK(document.IsModified());

    // 저장한 뒤의 기록을 버리는 편집을 하면 저장한 상태로 돌아갈 수 없다.
    REQUIRE(Type(document, {0, 7}, "x"));
    CHECK(document.IsModified());
    REQUIRE(document.Undo());
    CHECK(document.IsModified());
}

TEST(ToolElements_CodeDocumentMergesErasing) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("abc\ndef"));
    // Backspace를 이어 누르면 줄을 넘어도 한 칸이다.
    REQUIRE(Edit(document, {{1, 0}, {1, 1}}, "", CodeEditKind::Erasing));
    REQUIRE(Edit(document, {{0, 3}, {1, 0}}, "", CodeEditKind::Erasing));
    REQUIRE(Edit(document, {{0, 2}, {0, 3}}, "", CodeEditKind::Erasing));
    CHECK(TextIs(document, "abef"));
    REQUIRE(document.Undo());
    CHECK(TextIs(document, "abc\ndef"));
    REQUIRE(document.Redo());
    CHECK(TextIs(document, "abef"));
    REQUIRE(document.Undo());

    // Delete도 같다.
    REQUIRE(Edit(document, {{0, 2}, {0, 3}}, "", CodeEditKind::Erasing));
    REQUIRE(Edit(document, {{0, 2}, {1, 0}}, "", CodeEditKind::Erasing));
    REQUIRE(Edit(document, {{0, 2}, {0, 3}}, "", CodeEditKind::Erasing));
    CHECK(TextIs(document, "abef"));
    REQUIRE(document.Undo());
    CHECK(TextIs(document, "abc\ndef"));
    REQUIRE(document.Redo());
    CHECK(TextIs(document, "abef"));
}

TEST(ToolElements_CodeDocumentLimitsHistory) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("x"));
    String block(allocator);
    constexpr usize BlockBytes = CodeHistoryByteLimit / 4;
    REQUIRE(block.TryReserve(BlockBytes));
    for (usize i = 0; i < BlockBytes / 16; ++i) {
        REQUIRE(block.TryAppend("0123456789abcdef"));
    }

    for (usize i = 0; i < 6; ++i) {
        REQUIRE(Edit(document, {{0, 0}, {0, 0}}, block.View()));
    }

    usize steps = 0;
    while (document.CanUndo()) {
        REQUIRE(document.Undo());
        ++steps;
    }

    // 칸마다 글자보다 조금 크므로 넷째 칸은 한도를 넘는다.
    CHECK(steps == 3);
    // 처음 상태로 돌아갈 칸을 버렸으므로 저장한 상태가 아니다.
    CHECK(document.IsModified());
}

TEST(ToolElements_CodeDocumentHoldsAndRestoresDeletedLines) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("one\ntwo\nthree\nfour"));
    REQUIRE(Edit(document, {{0, 0}, {0, 0}}, "_"));
    REQUIRE(document.Undo());

    REQUIRE(document.HoldDelete({{0, 1}, {2, 2}}));
    CHECK(document.IsHolding());
    CHECK(TextIs(document, "oree\nfour"));
    CHECK(!document.IsModified());
    CHECK(Edit(document, {{0, 0}, {0, 0}}, "x").Error() == ErrorCode::NotReady);
    CHECK(document.HoldDelete({{0, 0}, {0, 1}}).Error() == ErrorCode::NotReady);
    CHECK(!document.CanUndo() && !document.CanRedo());

    document.RestoreHeld();
    CHECK(TextIs(document, "one\ntwo\nthree\nfour"));
    CHECK(!document.IsModified());
    // 다시 할 기록도 그대로다.
    CHECK(document.CanRedo());
}

// 줄 배열 문서를 글자 하나로 된 모형과 비교한다.
TEST(ToolElements_CodeDocumentMatchesPlainTextModel) {
    SystemAllocator allocator;
    CodeDocument document(allocator);
    REQUIRE(document.SetText("start\nof\n\ntext"));
    Array<String> history(allocator);
    String model(allocator);
    REQUIRE(document.CopyText(model));
    REQUIRE(history.TryPushBack(Move(model)));

    RandomStream random(20261224);
    const StringView pieces[] = {"", "a", "\n", "가", "x\ny", "\n\n", "long piece", "\r\nz"};
    const StringView stored[] = {"", "a", "\n", "가", "x\ny", "\n\n", "long piece", "\nz"};
    const auto pick = [&random, &document]() noexcept {
        const usize line = static_cast<usize>(
            random.NextInt32InRange(0, static_cast<int32>(document.LineCount()) - 1));
        const usize bytes = document.Line(line).ByteCount();
        return document.Clamp(
            {line, static_cast<usize>(random.NextInt32InRange(0, static_cast<int32>(bytes)))});
    };
    const auto offsetOf = [&document](CodePosition position) noexcept {
        usize offset = position.column;
        for (usize i = 0; i < position.line; ++i) {
            offset += document.Line(i).ByteCount() + 1;
        }

        return offset;
    };

    for (usize i = 0; i < 1000; ++i) {
        CodePosition begin = pick();
        CodePosition end = pick();
        if (end < begin) {
            const CodePosition held = begin;
            begin = end;
            end = held;
        }

        // 문서가 자라도록 넓은 구간은 가끔만 지운다.
        if (end.line > begin.line + 1 && random.NextInt32InRange(0, 7) != 0) {
            end = begin;
        }

        const usize piece = static_cast<usize>(random.NextInt32InRange(0, 7));
        const StringView old = history.Last().View();
        String next(allocator);
        REQUIRE(next.TryAppend(old.SliceBytes(0, offsetOf(begin))));
        REQUIRE(next.TryAppend(stored[piece]));
        const usize tail = offsetOf(end);
        REQUIRE(next.TryAppend(old.SliceBytes(tail, old.ByteCount() - tail)));
        REQUIRE(Edit(document, {begin, end}, pieces[piece]));
        REQUIRE(TextIs(document, next.View()));
        REQUIRE(history.TryPushBack(Move(next)));
    }

    for (usize i = history.Size() - 1; i > 0; --i) {
        REQUIRE(document.Undo());
        REQUIRE(TextIs(document, history[i - 1].View()));
    }

    CHECK(!document.IsModified());
    for (usize i = 1; i < history.Size(); ++i) {
        REQUIRE(document.Redo());
        REQUIRE(TextIs(document, history[i].View()));
    }
}

// 할당이 어디서 실패해도 글자와 기록이 전과 같다.
TEST(ToolElements_CodeDocumentEditIsAllOrNothing) {
    SystemAllocator system;
    rocks::test::NFailAllocator allocator(system);
    CodeDocument document(allocator);
    REQUIRE(document.SetText("a b\nc\nd b\ne"));
    REQUIRE(Edit(document, {{3, 0}, {3, 1}}, "f"));
    const CodeReplacement edits[] = {{{{0, 2}, {0, 3}}, "one\ntwo"}, {{{2, 2}, {2, 3}}, "three"}};
    const CodeSelection caret = CodeSelection::At({0, 0});

    const auto run = [&](auto&& edit, StringView expected) noexcept {
        for (uint64 attempt = 1;; ++attempt) {
            const uint64 revision = document.Revision();
            allocator.FailOnAttempt(attempt);
            const bool done = edit();
            allocator.DisableFailure();
            if (done) {
                CHECK(attempt > 1);
                CHECK(TextIs(document, expected));
                return;
            }

            REQUIRE(document.Revision() == revision);
        }
    };
    run([&]() noexcept { return document.ReplaceMany(edits, caret, caret).IsOk(); },
        "a one\ntwo\nc\nd three\nf");
    run([&]() noexcept { return document.Undo().IsOk(); }, "a b\nc\nd b\nf");
    run([&]() noexcept { return document.Redo().IsOk(); }, "a one\ntwo\nc\nd three\nf");
    run([&]() noexcept { return Type(document, {4, 1}, "g").IsOk(); },
        "a one\ntwo\nc\nd three\nfg");
    run([&]() noexcept { return document.HoldDelete({{0, 1}, {3, 1}}).IsOk(); }, "a three\nfg");
    allocator.FailFromAttempt(1);
    document.RestoreHeld();
    allocator.DisableFailure();
    CHECK(TextIs(document, "a one\ntwo\nc\nd three\nfg"));
}

} // namespace code_document_tests_file

} // namespace rocks::ui
