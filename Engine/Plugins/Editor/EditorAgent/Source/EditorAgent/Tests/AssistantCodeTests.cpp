#include "../Private/AssistantCode.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 도구 입력과 결과를 읽기 좋게 하는 도구의 시험이다(Docs/Design/EditorAgent/01-AssistantPanel
// 1.11절).

namespace rocks::editor {

namespace assistant_code_tests_file {

bool IsJson(StringView text) noexcept {
    SystemAllocator allocator;
    const Result<bool> found = AssistantCode::LooksLikeJson(allocator, text);
    CHECK(found);
    return found && found.Value();
}

bool Formats(StringView text, StringView expected) noexcept {
    SystemAllocator allocator;
    String made(allocator);
    return AssistantCode::FormatJson(text, made) && made.View() == expected;
}

TEST(AssistantCode_TellsJsonFromOtherText) {
    CHECK(IsJson(R"({"a": [1, true, null, "x y"]})"));
    CHECK(IsJson("\n  [\r\n  {\"a\": -1.5e3}\r\n]\n"));
    CHECK(IsJson("{}"));
    // 뒤가 잘렸다.
    CHECK(IsJson(R"({"a": [1, 2, {"b": "긴 글)"));
    CHECK(IsJson(R"({"a": tru)"));
    CHECK(!IsJson(""));
    CHECK(!IsJson("\"text\""));
    CHECK(!IsJson("{oops"));
    CHECK(!IsJson("[info"));
    CHECK(!IsJson("[info] The build finished."));
    CHECK(!IsJson("[1/3] Compiling"));
    CHECK(!IsJson("{'a': 'x  y'}"));
    CHECK(!IsJson("{a: 1}"));
    CHECK(!IsJson("{\"a\": 1} // 끝"));
    CHECK(!IsJson("{\"a\": 1}\nDone in 3s"));
}

TEST(AssistantCode_FormatsJsonForReading) {
    // 값만 든 짧은 것은 한 줄이다.
    CHECK(Formats(R"({"location":[0,0,200],"name":"a, b: {c}"})",
                  "{\n  \"location\": [0, 0, 200],\n  \"name\": \"a, b: {c}\"\n}"));
    CHECK(Formats("{\n  \"x\": 1,\n  \"y\": 2\n}", R"({"x": 1, "y": 2})"));
    CHECK(Formats(R"([{},[ ],{"a":[]}])", "[\n  {},\n  [],\n  {\n    \"a\": []\n  }\n]"));
    // 길면 나눈다.
    CHECK(Formats(R"(["0123456789012345678901234","0123456789012345678901234"])",
                  "[\n  \"0123456789012345678901234\",\n  \"0123456789012345678901234\"\n]"));
    // 글 안의 이스케이프와 공백은 그대로다.
    CHECK(Formats(R"({"a":"x\"  ,y\\"})", R"({"a": "x\"  ,y\\"})"));
    // 잘린 것은 있는 데까지다.
    CHECK(Formats(R"({"a":[1,2)", "{\n  \"a\": [\n    1,\n    2"));
    CHECK(Formats(R"({"a":"열린)", "{\n  \"a\": \"열린"));
    CHECK(Formats("", ""));
}

// 값마다 한 줄인 결과(JSON Lines)는 줄을 붙이지 않는다.
TEST(AssistantCode_KeepsJsonLinesApart) {
    CHECK(Formats("{\"a\":1}\n{\"b\":2}\n", "{\"a\": 1}\n{\"b\": 2}"));
    CHECK(Formats("[[1],[2]] []", "[\n  [1],\n  [2]\n]\n[]"));
}

TEST(AssistantCode_ColorsKnownLanguagesOnly) {
    SystemAllocator allocator;
    Array<ui::RichTextColorRange> colors(allocator);
    REQUIRE(AssistantCode::Colorize("json", R"({"a": 1})", colors));
    CHECK(colors.Size() == 5);
    colors.Clear();
    REQUIRE(AssistantCode::Colorize("mermaid", "a --> b", colors));
    CHECK(colors.IsEmpty());
}

} // namespace assistant_code_tests_file

} // namespace rocks::editor
