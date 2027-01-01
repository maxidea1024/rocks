#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Code/CodeColoring.h>
#include <ToolElements/Code/CodeLanguage.h>
#include <ToolElements/Code/CodeTokenizer.h>
#include <UiCore/Styles/CoreStyles.h>

// JSON·YAML 토큰기와 언어 고르기, 구간 칠하기 시험이다(Docs/Design/UiToolkit 53.13.3a절).

namespace rocks::ui {

namespace data_tokenizer_tests_file {

// 조각을 "종류 글자:글|"로 잇는다. 공백 조각(Text)은 빼 읽기 쉽게 한다.
char KindLetter(CodeTokenKind kind) noexcept {
    switch (kind) {
    case CodeTokenKind::Text:
        return 'T';
    case CodeTokenKind::Operator:
        return 'O';
    case CodeTokenKind::Keyword:
        return 'K';
    case CodeTokenKind::Type:
        return 'Y';
    case CodeTokenKind::Property:
        return 'P';
    case CodeTokenKind::String:
        return 'S';
    case CodeTokenKind::Number:
        return 'N';
    case CodeTokenKind::Comment:
        return 'C';
    case CodeTokenKind::Preprocessor:
        return 'D';
    case CodeTokenKind::Error:
        return 'E';
    }

    return '?';
}

struct Bench {
    explicit Bench(StringView language) noexcept : tokens(allocator), text(allocator) {
        auto made = MakeCodeTokenizer(allocator, language);
        REQUIRE(made);
        REQUIRE(made.Value());
        tokenizer = Move(made.Value());
    }

    // 한 줄을 앞 줄의 state에 이어 나눈다. 조각은 줄을 빈틈없이 채워야 한다.
    StringView Line(StringView line) noexcept {
        tokens.Clear();
        text.Clear();
        const Result<uint32> left = tokenizer->TokenizeLine(line, state, tokens);
        CHECK(left);
        state = left ? left.Value() : 0;
        usize begin = 0;
        for (const CodeToken& token : tokens) {
            CHECK(token.end > begin && token.end <= line.ByteCount());
            if (token.kind != CodeTokenKind::Text) {
                const char head[] = {KindLetter(token.kind), ':'};
                CHECK(text.TryAppend(StringView(head, 2)));
                CHECK(text.TryAppend(line.SliceBytes(begin, token.end - begin)));
                CHECK(text.TryAppend("|"));
            }

            begin = token.end;
        }

        CHECK(begin == line.ByteCount());
        return text.View();
    }

    SystemAllocator allocator;
    SharedPtr<const CodeTokenizer> tokenizer;
    Array<CodeToken> tokens;
    String text;
    uint32 state = 0;
};

TEST(ToolElements_JsonTokenizerTellsKeysFromValues) {
    Bench json("json");
    CHECK(
        json.Line(R"({"name": "Cube", "size" : [1, -2.5e-3, true, null]})") ==
        R"(O:{|P:"name"|O::|S:"Cube"|O:,|P:"size"|O::|O:[|N:1|O:,|N:-2.5e-3|O:,|K:true|O:,|K:null|O:]}|)");
    CHECK(json.Line(R"("a\"b:": "c\\")") == R"(P:"a\"b:"|O::|S:"c\\"|)");
    // 콜론이 다음 줄이면 키인지 알 수 없다. 닫지 않은 글은 다음 줄로 번지지 않는다.
    CHECK(json.Line(R"("a")") == R"(S:"a"|)");
    CHECK(json.Line(R"("열린: 글)") == R"(S:"열린: 글|)");
    CHECK(json.Line("false") == "K:false|");
    CHECK(json.Line("oops + ...") == "E:oops|E:+|E:...|");
    CHECK(json.Line("").IsEmpty());
}

TEST(ToolElements_JsonTokenizerReadsJson5) {
    Bench json("JSON5");
    CHECK(json.Line("{key: 'it\"s', $이름: 0xFF, // 끝") ==
          "O:{|P:key|O::|S:'it\"s'|O:,|P:$이름|O::|N:0xFF|O:,|C:// 끝|");
    CHECK(json.Line("a: +.5, b: 5., c: -Infinity, d: NaN,") ==
          "P:a|O::|N:+.5|O:,|P:b|O::|N:5.|O:,|P:c|O::|N:-Infinity|O:,|P:d|O::|N:NaN|O:,|");
    // true도 키가 될 수 있다.
    CHECK(json.Line("true: true") == "P:true|O::|K:true|");
    CHECK(json.Line("1 /* 여러") == "N:1|C:/* 여러|");
    CHECK(json.Line("").IsEmpty());
    CHECK(json.Line("줄 */ 2") == "C:줄 */|N:2|");
    // 줄 이음은 같은 따옴표가 닫을 때까지다.
    CHECK(json.Line("'one \\") == "S:'one \\|");
    CHECK(json.Line("two \" ', 3") == "S:two \" '|O:,|N:3|");
    CHECK(json.state == 0);
    CHECK(json.Line("\"one \\") == "S:\"one \\|");
    CHECK(json.Line("").IsEmpty());
    CHECK(json.state == 0);
}

TEST(ToolElements_YamlTokenizerTellsKeysFromValues) {
    Bench yaml("yml");
    CHECK(yaml.Line("%YAML 1.2") == "D:%YAML 1.2|");
    CHECK(yaml.Line("--- # 처음") == "D:---|C:# 처음|");
    CHECK(yaml.Line("first name: 큰 상자 # 설명") == "P:first name|O::|S:큰 상자|C:# 설명|");
    CHECK(yaml.Line("url: http://a.b/c#d") == "P:url|O::|S:http://a.b/c#d|");
    CHECK(yaml.Line("  - 12") == "O:-|N:12|");
    CHECK(yaml.Line("  - -1.5e+3") == "O:-|N:-1.5e+3|");
    CHECK(yaml.Line("  - 2026-12-31") == "O:-|S:2026-12-31|");
    CHECK(yaml.Line("  - 1.2.3") == "O:-|S:1.2.3|");
    CHECK(yaml.Line("  - 3rd") == "O:-|S:3rd|");
    CHECK(yaml.Line("  - 0x1F") == "O:-|N:0x1F|");
    CHECK(yaml.Line("  - .inf") == "O:-|N:.inf|");
    CHECK(yaml.Line("ok: True") == "P:ok|O::|K:True|");
    CHECK(yaml.Line("none: ~") == "P:none|O::|K:~|");
    CHECK(yaml.Line("trueish: nullable") == "P:trueish|O::|S:nullable|");
    CHECK(yaml.Line("base: &기본 !!map") == "P:base|O::|Y:&기본|Y:!!map|");
    CHECK(yaml.Line("<<: *기본") == "P:<<|O::|Y:*기본|");
    CHECK(yaml.Line("\"a b\" : 'c'") == "P:\"a b\"|O::|S:'c'|");
    CHECK(yaml.Line("...") == "D:...|");
    CHECK(yaml.state == 0);
}

TEST(ToolElements_YamlTokenizerKeepsStateAcrossLines) {
    Bench yaml("yaml");
    // 여러 줄 글은 부모보다 더 들여 쓴 동안이다. 안의 콜론과 #은 글이다.
    CHECK(yaml.Line("run: |-  # 머리") == "P:run|O::|O:|-|C:# 머리|");
    CHECK(yaml.Line("  a: b # c") == "S:a: b # c|");
    CHECK(yaml.Line("").IsEmpty());
    CHECK(yaml.Line("    더 깊이") == "S:더 깊이|");
    CHECK(yaml.Line("next: 1") == "P:next|O::|N:1|");
    // 목록 안의 키가 부모면 그 키의 칸이 기준이다.
    CHECK(yaml.Line("- text: >2") == "O:-|P:text|O::|O:>2|");
    CHECK(yaml.Line("    x: 1") == "S:x: 1|");
    CHECK(yaml.Line("  size: 1") == "P:size|O::|N:1|");
    // 머리가 아닌 |는 글이다.
    CHECK(yaml.Line("pipe: |x") == "P:pipe|O::|S:|x|");
    CHECK(yaml.state == 0);

    CHECK(yaml.Line("map: {a: 1, 'b':2, c: [x y,") ==
          "P:map|O::|O:{|P:a|O::|N:1|O:,|P:'b'|O::|N:2|O:,|P:c|O::|O:[|S:x y|O:,|");
    CHECK(yaml.Line("  z]}") == "S:z|O:]}|");
    CHECK(yaml.state == 0);

    CHECK(yaml.Line("q: \"one\\\"") == "P:q|O::|S:\"one\\\"|");
    CHECK(yaml.Line("  two\" # 끝") == "S:  two\"|C:# 끝|");
    // 작은따옴표에서 \는 글자이고 ''가 따옴표다.
    CHECK(yaml.Line("p: 'C:\\' # 끝") == "P:p|O::|S:'C:\\'|C:# 끝|");
    CHECK(yaml.Line("p: 'it''s'") == "P:p|O::|S:'it''s'|");
    CHECK(yaml.state == 0);
}

// 아무 글이나 넣어도 앞으로 나아가고 줄을 빈틈없이 나눈다.
TEST(ToolElements_DataTokenizersSurviveRandomText) {
    RandomStream random(20261231);
    constexpr StringView Letters = "{}[]:,'\"\\/*#|>-+.&!%~ \te1x0a";
    for (const StringView language : {StringView("json"), StringView("yaml")}) {
        Bench bench(language);
        for (usize round = 0; round < 3000; ++round) {
            char line[24];
            const usize size = static_cast<usize>(random.NextInt32InRange(0, 23));
            for (usize i = 0; i < size; ++i) {
                line[i] = Letters.Data()[random.NextInt32InRange(
                    0, static_cast<int32>(Letters.ByteCount()) - 1)];
            }

            (void)bench.Line(StringView(line, size));
        }
    }
}

TEST(ToolElements_MakeCodeTokenizerKnowsLanguages) {
    SystemAllocator allocator;
    for (const StringView known :
         {StringView("json"), StringView("jsonc"), StringView("YAML"), StringView("hlsl"),
          StringView("c"), StringView("h"), StringView("cpp"), StringView("C++"), StringView("hpp"),
          StringView("cs"), StringView("CSharp"), StringView("c#")}) {
        auto made = MakeCodeTokenizer(allocator, known);
        CHECK(made && made.Value());
    }

    for (const StringView unknown : {StringView(""), StringView("text"), StringView("js")}) {
        auto made = MakeCodeTokenizer(allocator, unknown);
        CHECK(made && !made.Value());
    }

    Bench cpp("cpp");
    CHECK(cpp.Line("constexpr uint32 A = 1;") == "K:constexpr|Y:uint32|O:=|N:1|O:;|");
    Bench cs("cs");
    CHECK(cs.Line("public string A;") == "K:public|Y:string|O:;|");
}

TEST(ToolElements_ColorizeCodeMakesRanges) {
    Bench json("json");
    const CodeSyntaxColors& colors = LightCodeSyntaxColors();
    Array<RichTextColorRange> ranges(json.allocator);
    // CRLF의 CR은 칠하지 않고, 줄 사이로 state가 이어진다.
    REQUIRE(ColorizeCode(*json.tokenizer, "{\"a\":\r\n/*x\r\ny*/1}", colors, ranges));
    struct Expected {
        usize begin;
        usize end;
        const ColorRef* color;
    };
    const Expected expected[] = {{0, 1, &colors.operators},  {1, 4, &colors.property},
                                 {4, 5, &colors.operators},  {7, 10, &colors.comment},
                                 {12, 15, &colors.comment},  {15, 16, &colors.number},
                                 {16, 17, &colors.operators}};
    REQUIRE(ranges.Size() == 7);
    for (usize i = 0; i < 7; ++i) {
        CHECK(ranges[i].begin == expected[i].begin);
        CHECK(ranges[i].end == expected[i].end);
        CHECK(ranges[i].color == *expected[i].color);
    }

    // 큰 글은 앞부분만 칠한다.
    String large(json.allocator);
    while (large.ByteCount() < CodeColoringByteLimit + 1000) {
        REQUIRE(large.TryAppend("1,2\n"));
    }

    ranges.Clear();
    REQUIRE(ColorizeCode(*json.tokenizer, large.View(), colors, ranges));
    CHECK(ranges.Last().end <= CodeColoringByteLimit);
    CHECK(ranges.Last().end + 4 >= CodeColoringByteLimit);

    // 줄바꿈이 없는 글도 같다.
    String single(json.allocator);
    while (single.ByteCount() < CodeColoringByteLimit + 1000) {
        REQUIRE(single.TryAppend("1,2,"));
    }

    ranges.Clear();
    REQUIRE(ColorizeCode(*json.tokenizer, single.View(), colors, ranges));
    CHECK(ranges.Last().end == CodeColoringByteLimit);

    ranges.Clear();
    REQUIRE(ColorizeCode(*json.tokenizer, "", colors, ranges));
    CHECK(ranges.IsEmpty());
}

} // namespace data_tokenizer_tests_file

} // namespace rocks::ui
