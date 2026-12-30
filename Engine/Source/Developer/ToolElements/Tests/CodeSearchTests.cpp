#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>
#include <ToolElements/Code/CodeSearch.h>

#include "CodeTestSupport.h"

// 문서에서 찾기의 시험이다(Docs/Design/UiToolkit 53.13.6·53.13.8절).

namespace rocks::ui {

namespace code_search_tests_file {

using namespace code_tests;

struct SearchBench {
    SystemAllocator allocator;
    CodeDocument document{allocator};
    CodeSearch search{allocator, document};

    bool Start(StringView text) noexcept {
        document.SetOnChanged(
            Delegate<void(const CodeChange&)>::CreateRaw(&search, &CodeSearch::OnChanged));
        return static_cast<bool>(document.SetText(text));
    }

    // 찾은 자리의 시작이 expected와 같은지다.
    bool Finds(StringView query, CodeSearchOptions options,
               Span<const CodePosition> expected) noexcept {
        if (!search.Set(query, options) || search.Count() != expected.Size()) {
            return false;
        }

        for (usize i = 0; i < expected.Size(); ++i) {
            const CodePosition begin = expected[i];
            const CodeRange match{begin, {begin.line, begin.column + query.ByteCount()}};
            if (search.Match(i) != match || search.IndexOf(match) != Optional<usize>(i)) {
                return false;
            }
        }

        return true;
    }

    // 증분 결과가 처음부터 다시 찾은 것과 같은지다.
    bool IsCurrent() noexcept {
        CodeSearch fresh(allocator, document);
        if (!search.Update() || !fresh.Set(search.Query(), search.Options()) ||
            fresh.Count() != search.Count()) {
            return false;
        }

        for (usize i = 0; i < fresh.Count(); ++i) {
            if (fresh.Match(i) != search.Match(i)) {
                return false;
            }
        }

        return true;
    }
};

TEST(ToolElements_CodeSearchOptions) {
    SearchBench bench;
    REQUIRE(bench.Start("Rock rock_a\nrocks 한rock\n->rock;"));
    const CodePosition all[] = {{0, 0}, {0, 5}, {1, 0}, {1, 9}, {2, 2}};
    CHECK(bench.Finds("rock", {}, all));
    const CodePosition cased[] = {{0, 5}, {1, 0}, {1, 9}, {2, 2}};
    CHECK(bench.Finds("rock", {.matchCase = true}, cased));
    // 이름의 일부는 빼고, 기호 옆은 단어의 끝이다.
    const CodePosition whole[] = {{0, 0}, {2, 2}};
    CHECK(bench.Finds("rock", {.wholeWord = true}, whole));
    const CodePosition symbol[] = {{2, 0}};
    CHECK(bench.Finds("->rock", {.wholeWord = true}, symbol));
    CHECK(bench.Finds("->ro", {.wholeWord = true}, {}));

    // ASCII 밖의 글자는 대소문자를 접지 않는다.
    REQUIRE(bench.Start("É é 한글한글"));
    const CodePosition accent[] = {{0, 3}};
    CHECK(bench.Finds("é", {}, accent));
    const CodePosition korean[] = {{0, 6}, {0, 12}};
    CHECK(bench.Finds("한글", {}, korean));
}

TEST(ToolElements_CodeSearchEdges) {
    SearchBench bench;
    REQUIRE(bench.Start("aaaa\n\na"));
    // 겹치는 자리는 앞의 것만 센다. 줄 끝의 한 글자도 한 번이다.
    const CodePosition pairs[] = {{0, 0}, {0, 2}};
    CHECK(bench.Finds("aa", {}, pairs));
    const CodePosition single[] = {{0, 0}, {0, 1}, {0, 2}, {0, 3}, {2, 0}};
    CHECK(bench.Finds("a", {}, single));
    CHECK(bench.search.FirstFrom({0, 4}) == 4 && bench.search.FirstFrom({2, 1}) == 5);
    CHECK(!bench.search.IndexOf({{0, 0}, {0, 2}}));

    // 줄바꿈이 든 글은 받지 않고 전과 같다. 빈 글은 아무것도 찾지 않는다.
    CHECK(bench.search.Set("a\nb", {}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.search.Query() == "a" && bench.search.Count() == 5);
    CHECK(bench.Finds("", {}, {}));
    CHECK(bench.Finds("aaaaa", {}, {}));
}

TEST(ToolElements_CodeSearchFollowsEdits) {
    SearchBench bench;
    REQUIRE(bench.Start("ab\nx\nab ab\nab"));
    REQUIRE(bench.search.Set("ab", {}));
    REQUIRE(Edit(bench.document, {{0, 1}, {2, 1}}, "\n\n"));
    CHECK(bench.search.Count() == 2 && bench.IsCurrent());
    REQUIRE(bench.document.Undo());
    CHECK(bench.search.Count() == 4 && bench.IsCurrent());

    RandomStream random(20261224);
    const StringView pieces[] = {"", "a", "b", "ab", "\n", "Ab\nab", "xabx"};
    const auto pick = [&]() noexcept {
        const auto line = static_cast<usize>(
            random.NextInt32InRange(0, static_cast<int32>(bench.document.LineCount()) - 1));
        const usize bytes = bench.document.Line(line).ByteCount();
        return CodePosition{
            line, static_cast<usize>(random.NextInt32InRange(0, static_cast<int32>(bytes)))};
    };
    for (int32 i = 0; i < 500; ++i) {
        CodePosition begin = pick();
        CodePosition end = pick();
        if (end < begin) {
            const CodePosition held = begin;
            begin = end;
            end = held;
        }

        // 문서가 비지 않게 지우는 줄을 줄인다.
        if (end.line > begin.line + 1) {
            end = begin;
        }

        REQUIRE(Edit(bench.document, {begin, end}, pieces[random.NextInt32InRange(0, 6)]));
        REQUIRE(bench.IsCurrent());
    }

    while (bench.document.CanUndo()) {
        REQUIRE(bench.document.Undo());
    }

    CHECK(bench.search.Count() == 4 && bench.IsCurrent());
}

TEST(ToolElements_CodeSearchFollowsManyReplacements) {
    SearchBench bench;
    constexpr usize Rows = 3000;
    String text(bench.allocator);
    Array<CodeReplacement> replacements(bench.allocator);
    REQUIRE(replacements.TryReserve(Rows));
    for (usize i = 0; i < Rows; ++i) {
        REQUIRE(text.TryAppend(i == 0 ? StringView("ab") : StringView("\nab")));
        REQUIRE(replacements.TryPushBack({{{i, 0}, {i, 1}}, i % 2 == 0 ? "ab\na" : "x"}));
    }

    REQUIRE(bench.Start(text.View()) && bench.search.Set("ab", {}));
    const CodeSelection start = CodeSelection::At({0, 0});
    REQUIRE(bench.document.ReplaceMany(replacements.View(), start, start));
    CHECK(bench.IsCurrent() && bench.search.Count() == Rows);
    REQUIRE(bench.document.Undo());
    CHECK(bench.IsCurrent() && bench.search.Count() == Rows);
}

TEST(ToolElements_CodeSearchRecoversFromAllocationFailure) {
    SystemAllocator system;
    rocks::test::NFailAllocator allocator(system);
    CodeDocument document(system);
    REQUIRE(document.SetText("ab\nab"));
    CodeSearch search(allocator, document);
    REQUIRE(search.Set("ab", {}));

    String more(system);
    for (int32 i = 0; i < 64; ++i) {
        REQUIRE(more.TryAppend(" ab"));
    }

    allocator.FailFromAttempt(1);
    REQUIRE(Edit(document, {{0, 2}, {0, 2}}, more.View()));
    search.OnChanged({0, 1, 1});
    CHECK(search.Count() == 0);
    CHECK(!search.Update());
    allocator.DisableFailure();
    CHECK(search.Update());
    CHECK(search.Count() == 66);
}

} // namespace code_search_tests_file

} // namespace rocks::ui
