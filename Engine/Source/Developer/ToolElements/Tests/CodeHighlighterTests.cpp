#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <ToolElements/Code/CodeHighlighter.h>
#include <ToolElements/Code/HlslTokenizer.h>

#include "CodeTestSupport.h"

// 구문 조각과 증분 갱신 시험이다(Docs/Design/UiToolkit 53.13.3·53.13.8절).

namespace rocks::ui {

namespace code_highlighter_tests_file {

using namespace code_tests;

struct Bench {
    Bench() noexcept : document(allocator), highlighter(allocator, document), tokens(allocator) {
        document.SetOnChanged(Delegate<void(const CodeChange&)>::CreateLambda(
            [this](const CodeChange& change) noexcept { highlighter.OnChanged(change); }));
        REQUIRE(highlighter.SetTokenizer(MakeTokenizer(allocator)));
    }

    // 끝까지 나누고 그동안 나눈 줄 수를 돌려준다.
    uint64 Finish() noexcept {
        const uint64 before = highlighter.UpdatedLineCount();
        while (highlighter.IsPending() && highlighter.Update()) {
        }

        CHECK(!highlighter.IsPending());
        return highlighter.UpdatedLineCount() - before;
    }

    // 처음부터 다시 한 state와 같은지다.
    bool MatchesFresh() noexcept {
        CodeHighlighter fresh(allocator, document);
        if (!fresh.SetTokenizer(MakeTokenizer(allocator))) {
            return false;
        }

        while (fresh.IsPending() && fresh.Update()) {
        }

        for (usize i = 0; i < document.LineCount(); ++i) {
            if (fresh.StateAt(i) != highlighter.StateAt(i)) {
                return false;
            }
        }

        return true;
    }

    CodeTokenKind KindAt(usize line, usize column) noexcept {
        if (!highlighter.Tokenize(line, tokens)) {
            return CodeTokenKind::Error;
        }

        for (const CodeToken& token : tokens) {
            if (column < token.end) {
                return token.kind;
            }
        }

        return CodeTokenKind::Error;
    }

    SystemAllocator allocator;
    CodeDocument document;
    CodeHighlighter highlighter;
    Array<CodeToken> tokens;
};

TEST(ToolElements_CFamilyTokenizerSplitsALine) {
    SystemAllocator allocator;
    auto tokenizer = MakeTokenizer(allocator);
    Array<CodeToken> tokens(allocator);
    struct Expected {
        StringView text;
        CodeTokenKind kind;
    };
    const auto matches = [&](StringView line, Span<const Expected> expected) noexcept -> bool {
        tokens.Clear();
        if (!tokenizer->TokenizeLine(line, 0, tokens) || tokens.Size() != expected.Size()) {
            return false;
        }

        usize begin = 0;
        for (usize i = 0; i < tokens.Size(); ++i) {
            if (line.SliceBytes(begin, tokens[i].end - begin) != expected[i].text ||
                tokens[i].kind != expected[i].kind) {
                return false;
            }

            begin = tokens[i].end;
        }

        return begin == line.ByteCount();
    };

    const Expected code[] = {{"return", CodeTokenKind::Keyword}, {" 값", CodeTokenKind::Text},
                             {"+", CodeTokenKind::Operator},     {"1.5e-3f", CodeTokenKind::Number},
                             {";", CodeTokenKind::Operator},     {" ", CodeTokenKind::Text},
                             {"// 끝", CodeTokenKind::Comment}};
    CHECK(matches("return 값+1.5e-3f; // 끝", code));

    const Expected hex[] = {{"0xE", CodeTokenKind::Number},
                            {"-", CodeTokenKind::Operator},
                            {"1", CodeTokenKind::Number}};
    CHECK(matches("0xE-1", hex));

    // 자릿수를 나누는 따옴표는 숫자고, 숫자 뒤에 홀로 선 것은 문자다.
    const Expected separated[] = {{"1'000'000u", CodeTokenKind::Number},
                                  {"+", CodeTokenKind::Operator},
                                  {"0xFF'FF", CodeTokenKind::Number}};
    CHECK(matches("1'000'000u+0xFF'FF", separated));
    const Expected alone[] = {{"1", CodeTokenKind::Number}, {"' '", CodeTokenKind::String}};
    CHECK(matches("1' '", alone));

    const Expected text[] = {{"int", CodeTokenKind::Type},
                             {" ", CodeTokenKind::Text},
                             {"\"a\\\"//b\"", CodeTokenKind::String},
                             {"/*c*/", CodeTokenKind::Comment},
                             {"'d", CodeTokenKind::String}};
    CHECK(matches("int \"a\\\"//b\"/*c*/'d", text));

    // 지시자는 줄 처음에만 있다.
    const Expected directive[] = {{"  ", CodeTokenKind::Text},
                                  {"# if", CodeTokenKind::Preprocessor},
                                  {" A", CodeTokenKind::Text},
                                  {"#", CodeTokenKind::Operator}};
    CHECK(matches("  # if A#", directive));
    CHECK(matches("", {}));
}

// HLSL 토큰기는 언어의 키워드와 벡터·행렬·자원 타입을 안다. 이름의 일부는 색이 없다.
TEST(ToolElements_HlslTokenizerKnowsTheLanguage) {
    SystemAllocator allocator;
    auto made = MakeHlslTokenizer(allocator);
    REQUIRE(made);
    Array<CodeToken> tokens(allocator);
    // 줄 처음 낱말의 종류다.
    const auto first = [&](StringView line) noexcept -> CodeTokenKind {
        tokens.Clear();
        return made.Value()->TokenizeLine(line, 0, tokens) && !tokens.IsEmpty()
                   ? tokens[0].kind
                   : CodeTokenKind::Error;
    };
    const StringView keywords[] = {"cbuffer", "discard", "inout", "register", "return", "static"};
    for (const StringView keyword : keywords) {
        CHECK(first(keyword) == CodeTokenKind::Keyword);
    }

    const StringView types[] = {"float",       "float4",       "half3",
                                "float4x4",    "uint2",        "Texture2D",
                                "TextureCube", "SamplerState", "RWStructuredBuffer"};
    for (const StringView type : types) {
        CHECK(first(type) == CodeTokenKind::Type);
    }

    const StringView plain[] = {"float5", "Texture2DMaterial", "MaterialConstants"};
    for (const StringView name : plain) {
        CHECK(first(name) == CodeTokenKind::Text);
    }

    CHECK(first("#pragma once") == CodeTokenKind::Preprocessor);
    CHECK(first("// 생성") == CodeTokenKind::Comment);
    CHECK(first("0.5f") == CodeTokenKind::Number);
}

TEST(ToolElements_CodeHighlighterStopsWhenTheStateMatches) {
    Bench bench;
    REQUIRE(bench.document.SetText("int a;\nint b;\nint c;\nint d;\nint e;"));
    CHECK(bench.Finish() == 5);

    // 다음 줄에 영향이 없는 편집은 그 줄만 다시 나눈다.
    REQUIRE(Edit(bench.document, {{1, 4}, {1, 5}}, "bb"));
    CHECK(bench.Finish() == 1);
    // Enter는 나뉜 두 줄만이다.
    REQUIRE(Edit(bench.document, {{1, 3}, {1, 3}}, "\n"));
    CHECK(bench.Finish() == 2);

    // 블록 주석을 열면 끝까지, 닫으면 닫은 줄부터 끝까지 번진다.
    REQUIRE(Edit(bench.document, {{1, 0}, {1, 0}}, "/*"));
    CHECK(bench.KindAt(5, 0) == CodeTokenKind::Type);
    CHECK(bench.Finish() == 5);
    CHECK(bench.KindAt(5, 0) == CodeTokenKind::Comment);
    REQUIRE(Edit(bench.document, {{3, 0}, {3, 0}}, "*/"));
    CHECK(bench.Finish() == 3);
    CHECK(bench.KindAt(3, 0) == CodeTokenKind::Comment);
    CHECK(bench.KindAt(3, 2) == CodeTokenKind::Type);
    CHECK(bench.KindAt(5, 0) == CodeTokenKind::Type);
    CHECK(bench.MatchesFresh());
}

TEST(ToolElements_CodeHighlighterSpreadsLongUpdates) {
    Bench bench;
    String text(bench.allocator);
    for (usize i = 0; i < 100; ++i) {
        REQUIRE(text.TryAppend("int value;\n"));
    }

    REQUIRE(bench.document.SetText(text.View()));
    bench.Finish();
    REQUIRE(Edit(bench.document, {{0, 0}, {0, 0}}, "/*"));
    // 한도가 작아도 한 번에 한 줄은 나아간다.
    REQUIRE(bench.highlighter.Update(1));
    CHECK(bench.highlighter.IsPending());
    CHECK(bench.highlighter.StateAt(1) == 1);
    CHECK(bench.highlighter.StateAt(2) == 0);
    // 다 번지기 전에 다시 고쳐도 끝 결과는 같다.
    REQUIRE(Edit(bench.document, {{50, 0}, {51, 0}}, "*/\n\n/*"));
    bench.Finish();
    CHECK(bench.MatchesFresh());
}

TEST(ToolElements_CodeHighlighterMatchesAFreshPassAfterRandomEdits) {
    Bench bench;
    REQUIRE(bench.document.SetText("/* a\nb */ int c;\n\nfloat d;"));
    RandomStream random(1224);
    const StringView pieces[] = {"/*", "*/", "\n", "//", "\"", "int x;\nint y;", "", "\n/*\n*/\n"};
    for (usize i = 0; i < 400; ++i) {
        const usize line = static_cast<usize>(
            random.NextInt32InRange(0, static_cast<int32>(bench.document.LineCount()) - 1));
        const usize bytes = bench.document.Line(line).ByteCount();
        const usize begin =
            static_cast<usize>(random.NextInt32InRange(0, static_cast<int32>(bytes)));
        const usize end =
            begin +
            static_cast<usize>(random.NextInt32InRange(0, static_cast<int32>(bytes - begin)));
        const auto piece = pieces[static_cast<usize>(random.NextInt32InRange(0, 7))];
        if (random.NextInt32InRange(0, 5) == 0 && bench.document.CanUndo()) {
            REQUIRE(bench.document.Undo());
        } else {
            REQUIRE(Edit(bench.document, {{line, begin}, {line, end}}, piece));
        }

        // 가끔은 갱신이 끝나기 전에 또 고친다.
        if (random.NextInt32InRange(0, 2) != 0) {
            bench.Finish();
            REQUIRE(bench.MatchesFresh());
        } else {
            REQUIRE(bench.highlighter.Update(1));
        }
    }

    bench.Finish();
    CHECK(bench.MatchesFresh());
}

// 줄마다 바꿔 옮길 것이 많으면 처음부터 다시 나눈다. 결과는 같다.
TEST(ToolElements_CodeHighlighterFollowsManyReplacements) {
    Bench bench;
    constexpr usize Rows = 3000;
    String text(bench.allocator);
    Array<CodeReplacement> replacements(bench.allocator);
    REQUIRE(replacements.TryReserve(Rows));
    for (usize i = 0; i < Rows; ++i) {
        REQUIRE(text.TryAppend(i == 0 ? StringView("ab") : StringView("\nab")));
        const StringView piece = i % 3 == 0 ? "/*\nint" : i % 3 == 1 ? "*/\n" : "int";
        REQUIRE(replacements.TryPushBack({{{i, 0}, {i, 1}}, piece}));
    }

    REQUIRE(bench.document.SetText(text.View()));
    bench.Finish();
    const CodeSelection start = CodeSelection::At({0, 0});
    REQUIRE(bench.document.ReplaceMany(replacements.View(), start, start));
    CHECK(bench.document.LineCount() == 5 * Rows / 3);
    bench.Finish();
    CHECK(bench.MatchesFresh());
    REQUIRE(bench.document.Undo());
    bench.Finish();
    CHECK(bench.MatchesFresh());
}

// 줄을 덮지 않는 답을 하는 토큰기다.
class BrokenTokenizer final : public CodeTokenizer {
public:
    Result<uint32> TokenizeLine(StringView, uint32, Array<CodeToken>& out) const noexcept override {
        auto added = out.TryPushBack({1, CodeTokenKind::Keyword});
        return added ? Result<uint32>::Success(7) : Result<uint32>::Failure(added.Error());
    }
};

TEST(ToolElements_CodeHighlighterDrawsBadTokensPlain) {
    Bench bench;
    REQUIRE(bench.document.SetText("가나다\nb"));
    auto broken = SharedPtr<BrokenTokenizer>::TryMake(bench.allocator);
    REQUIRE(broken);
    REQUIRE(bench.highlighter.SetTokenizer(Move(broken.Value())));
    bench.Finish();
    REQUIRE(bench.highlighter.Tokenize(0, bench.tokens));
    REQUIRE(bench.tokens.Size() == 1);
    CHECK(bench.tokens[0] == (CodeToken{9, CodeTokenKind::Text}));
    CHECK(bench.highlighter.StateAt(1) == 7);

    // 토큰기가 없으면 강조가 없다.
    REQUIRE(bench.highlighter.SetTokenizer({}));
    CHECK(!bench.highlighter.IsPending());
    CHECK(bench.KindAt(1, 0) == CodeTokenKind::Text);
}

} // namespace code_highlighter_tests_file

} // namespace rocks::ui
