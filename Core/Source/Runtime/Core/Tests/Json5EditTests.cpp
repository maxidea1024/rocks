#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json5Edit.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

using namespace rocks;
namespace json5_edit_tests_file {

// JSON5 부분 고치기 시험이다(Docs/Design/RocksStrata/31-SettingsEditor.ko.md STD133): 값 바꾸기·
// 넣기·빼기가 주석·공백·순서·표기를 그대로 두는지, 중첩 경로·빈 객체·쉼표 모양·CRLF, 같은 값,
// 없는 멤버, 잘못된 입력.
namespace {

bool Same(StringView actual, StringView expected) noexcept {
    if (actual == expected) {
        return true;
    }

    printf("actual:\n[%.*s]\nexpected:\n[%.*s]\n", static_cast<int>(actual.ByteCount()),
           actual.Data(), static_cast<int>(expected.ByteCount()), expected.Data());
    return false;
}

bool SetIs(StringView text, Span<const StringView> path, StringView value, StringView expected,
           Json5EditOptions options = {}) noexcept {
    SystemAllocator allocator;
    String out(allocator);
    auto changed = Json5SetMember(text, path, value, out, options);
    return changed && changed.Value() && Same(out.View(), expected);
}

bool RemoveIs(StringView text, Span<const StringView> path, StringView expected,
              Json5EditOptions options = {}) noexcept {
    SystemAllocator allocator;
    String out(allocator);
    auto changed = Json5RemoveMember(text, path, out, options);
    return changed && changed.Value() && Same(out.View(), expected);
}

constexpr StringView SettingsText = "// Render settings\n"
                                    "{\n"
                                    "  RenderGraph: {\n"
                                    "    maxPasses: 0x08, // passes\n"
                                    "    'workers': 4,\n"
                                    "  },\n"
                                    "  /* keep */ Other: { a: [1, 2,], },\n"
                                    "}\n";

} // namespace

// 있는 값은 그 값 글자만 바뀐다(주석·따옴표·후행 쉼표·다른 수 표기는 그대로).
TEST(Json5Edit_SetReplacesValueOnly) {
    const StringView path[] = {"RenderGraph", "maxPasses"};
    CHECK(SetIs(SettingsText, path, "32",
                "// Render settings\n"
                "{\n"
                "  RenderGraph: {\n"
                "    maxPasses: 32, // passes\n"
                "    'workers': 4,\n"
                "  },\n"
                "  /* keep */ Other: { a: [1, 2,], },\n"
                "}\n"));
    // 따옴표 키, 대소문자 무시 선택.
    const StringView quoted[] = {"renderGRAPH", "WORKERS"};
    Json5EditOptions ignoreCase;
    ignoreCase.keys = StringComparison::IgnoreAsciiCase;
    CHECK(SetIs(SettingsText, quoted, "[\"a\"]",
                "// Render settings\n"
                "{\n"
                "  RenderGraph: {\n"
                "    maxPasses: 0x08, // passes\n"
                "    'workers': [\n"
                "      \"a\"\n"
                "    ],\n"
                "  },\n"
                "  /* keep */ Other: { a: [1, 2,], },\n"
                "}\n",
                ignoreCase));
}

// 없는 멤버는 객체 끝에 넣는다: 후행 쉼표가 있으면 새 멤버도 쉼표를 갖고, 없으면 앞 멤버에
// 쉼표를 단다. 줄 끝 주석 뒤에 넣는다. 중간 객체가 없으면 만든다.
TEST(Json5Edit_SetInsertsMembers) {
    const StringView newField[] = {"RenderGraph", "lodBias"};
    CHECK(SetIs(SettingsText, newField, "1.5",
                "// Render settings\n"
                "{\n"
                "  RenderGraph: {\n"
                "    maxPasses: 0x08, // passes\n"
                "    'workers': 4,\n"
                "    \"lodBias\": 1.5,\n"
                "  },\n"
                "  /* keep */ Other: { a: [1, 2,], },\n"
                "}\n"));

    const StringView newSection[] = {"Physics", "gravity", "z"};
    CHECK(SetIs("{\n  a: 1 // one\n}\n", newSection, "-980",
                "{\n"
                "  a: 1, // one\n"
                "  \"Physics\": {\n"
                "    \"gravity\": {\n"
                "      \"z\": -980\n"
                "    }\n"
                "  }\n"
                "}\n"));

    // 한 줄 객체와 빈 객체.
    const StringView inlineField[] = {"Other", "b"};
    CHECK(SetIs("{ Other: { a: 1 } }", inlineField, "true", "{ Other: { a: 1, \"b\": true } }"));
    const StringView first[] = {"Render", "x"};
    CHECK(SetIs("{\n}\n", first, "1", "{\n  \"Render\": {\n    \"x\": 1\n  }\n}\n"));
    // 공백뿐인 원문은 새 파일이다.
    CHECK(SetIs("  \n", first, "1", "{\n  \"Render\": {\n    \"x\": 1\n  }\n}\n"));
    // CRLF 원문은 CRLF로 넣는다.
    CHECK(SetIs("{\r\n  a: 1\r\n}\r\n", first, "1",
                "{\r\n  a: 1,\r\n  \"Render\": {\r\n    \"x\": 1\r\n  }\r\n}\r\n"));
}

// ASCII 밖의 글자는 값·키·여러 줄 값·중첩 경로 어디서나 그대로 남는다.
TEST(Json5Edit_SetKeepsNonAsciiText) {
    const StringView name[] = {"name"};
    CHECK(SetIs("{\n  name: 'a', // \uC774\uB984\n}\n", name, "\"\uBC14\uC704 \u2026\"",
                "{\n  name: \"\uBC14\uC704 \u2026\", // \uC774\uB984\n}\n"));
    const StringView added[] = {"R", "\uD0A4"};
    CHECK(SetIs("{\n  a: 1\n}\n", added, "[\"\uAC00\", \"b\\n\U0001F600\"]",
                "{\n"
                "  a: 1,\n"
                "  \"R\": {\n"
                "    \"\uD0A4\": [\n"
                "      \"\uAC00\",\n"
                "      \"b\\n\U0001F600\"\n"
                "    ]\n"
                "  }\n"
                "}\n"));
    CHECK(SetIs("{\r\n}\r\n", name, "\"\uB3CC\"", "{\r\n  \"name\": \"\uB3CC\"\r\n}\r\n"));
    CHECK(SetIs("{ a: 1 }", name, "\"\uB3CC\"", "{ a: 1, \"name\": \"\uB3CC\" }"));
}

// 메모리가 모자라면 실패로 알린다: 어느 할당이 실패해도 일부가 빠진 결과를 성공으로 돌려주지
// 않는다(값 바꾸기, 빈 객체, 한 줄 객체, 여러 줄 객체).
TEST(Json5Edit_SetReportsEveryAllocationFailure) {
    SystemAllocator system;
    // 안쪽 버퍼를 넘겨 조립 중에도 할당하게 하는 긴 값이다.
    StringBuilder<1024> value(system);
    value.Append("[\"");
    REQUIRE(value.TryAppendRepeated('v', 600));
    value.Append("\", {\"x\": 1}]");
    REQUIRE(value.Status());
    const StringView path[] = {"name"};
    const StringView sources[] = {"{\n  name: 1\n}\n", "{\n}\n", "{ a: 1 }", "{\n  a: 1\n}\n"};
    for (const StringView source : sources) {
        String expected(system);
        auto done = Json5SetMember(source, path, value.View(), expected, {});
        REQUIRE(done && done.Value());

        test::NFailAllocator failing(system);
        bool completed = false;
        for (uint64 attempt = 1; !completed; ++attempt) {
            String out(failing);
            failing.FailOnAttempt(attempt);
            auto changed = Json5SetMember(source, path, value.View(), out, {});
            completed = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (completed) {
                CHECK(attempt > 1);
            }

            // 실패를 삼켰으면 결과가 온전해야 하고, 알리면 메모리 부족이다(잘못된 입력이 아니다).
            CHECK((changed && changed.Value() && Same(out.View(), expected.View())) ||
                  (!completed && !changed && changed.Error() == ErrorCode::OutOfMemory &&
                   out.View().IsEmpty()));
        }
    }
}

// 멤버를 뺄 때의 할당 실패도 메모리 부족으로 알리고 out을 바꾸지 않는다.
TEST(Json5Edit_RemoveReportsEveryAllocationFailure) {
    SystemAllocator system;
    const StringView source = "{\n  a: { b: 1 },\n  c: 2\n}\n";
    const StringView path[] = {"a", "b"};
    String expected(system);
    auto done = Json5RemoveMember(source, path, expected, {});
    REQUIRE(done && done.Value());

    test::NFailAllocator failing(system);
    bool completed = false;
    for (uint64 attempt = 1; !completed; ++attempt) {
        String out(failing);
        failing.FailOnAttempt(attempt);
        auto changed = Json5RemoveMember(source, path, out, {});
        completed = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (completed) {
            CHECK(attempt > 1);
        }

        CHECK((changed && changed.Value() && Same(out.View(), expected.View())) ||
              (!completed && !changed && changed.Error() == ErrorCode::OutOfMemory &&
               out.View().IsEmpty()));
    }
}

// 같은 값 글자면 바뀌지 않고, 잘못된 입력은 InvalidArgument다.
TEST(Json5Edit_SetUnchangedAndErrors) {
    SystemAllocator allocator;
    String out(allocator);
    const StringView path[] = {"RenderGraph", "workers"};
    auto same = Json5SetMember(SettingsText, path, "4", out, {});
    REQUIRE(same);
    CHECK(!same.Value() && out.View() == SettingsText);

    const StringView through[] = {"RenderGraph", "workers", "x"};
    CHECK(!Json5SetMember(SettingsText, through, "1", out, {}));
    CHECK(!Json5SetMember(SettingsText, path, "{bad", out, {}));
    CHECK(!Json5SetMember("[1]", path, "1", out, {}));
    CHECK(!Json5SetMember("{ a: ", path, "1", out, {}));
    CHECK(!Json5SetMember("// only a comment\n", path, "1", out, {}));
    CHECK(!Json5SetMember(SettingsText, Span<const StringView>(), "1", out, {}));
}

// 빼기: 멤버 줄을 줄째(줄 끝 주석 포함) 빼고, 마지막 멤버면 앞 쉼표를 뺀다. 비게 된 조상
// 객체도 뺀다. 없는 멤버는 무동작이다.
TEST(Json5Edit_RemoveMembers) {
    const StringView maxPasses[] = {"RenderGraph", "maxPasses"};
    CHECK(RemoveIs(SettingsText, maxPasses,
                   "// Render settings\n"
                   "{\n"
                   "  RenderGraph: {\n"
                   "    'workers': 4,\n"
                   "  },\n"
                   "  /* keep */ Other: { a: [1, 2,], },\n"
                   "}\n"));

    const StringView only[] = {"Other", "a"};
    CHECK(RemoveIs(SettingsText, only,
                   "// Render settings\n"
                   "{\n"
                   "  RenderGraph: {\n"
                   "    maxPasses: 0x08, // passes\n"
                   "    'workers': 4,\n"
                   "  },\n"
                   "  /* keep */ \n"
                   "}\n"));

    const StringView last[] = {"b"};
    CHECK(RemoveIs("{\n  a: 1,\n  b: 2\n}\n", last, "{\n  a: 1\n}\n"));
    CHECK(RemoveIs("{ a: 1, b: 2 }", last, "{ a: 1  }"));
    const StringView nested[] = {"R", "G", "x"};
    CHECK(RemoveIs("{\n  R: { G: { x: 1 } },\n  S: 2,\n}\n", nested, "{\n  S: 2,\n}\n"));
    // 주석이 있는 객체는 접지 않는다(주석을 지키고 빈 객체를 남긴다): 객체 안 주석, 키와 값 사이
    // 주석.
    const StringView gravity[] = {"Physics", "g"};
    CHECK(RemoveIs("{\n  Physics: {\n    // tuned\n    g: -980,\n  },\n}\n", gravity,
                   "{\n  Physics: {\n    // tuned\n  },\n}\n"));
    CHECK(RemoveIs("{ Physics: /* c */ { g: 1 } }", gravity, "{ Physics: /* c */ {  } }"));
    CHECK(RemoveIs("{\n  R: {\n    // keep R\n    G: { x: 1 },\n  },\n}\n", nested,
                   "{\n  R: {\n    // keep R\n  },\n}\n"));

    SystemAllocator allocator;
    String out(allocator);
    const StringView missing[] = {"RenderGraph", "nothing"};
    auto none = Json5RemoveMember(SettingsText, missing, out, {});
    REQUIRE(none);
    CHECK(!none.Value() && out.View() == SettingsText);
    const StringView throughValue[] = {"RenderGraph", "workers", "x"};
    auto through = Json5RemoveMember(SettingsText, throughValue, out, {});
    CHECK(through && !through.Value());
    // 공백뿐인 원문(없는 파일)은 뺄 것이 없다 — 오류가 아니다.
    auto blank = Json5RemoveMember("  \n", missing, out, {});
    REQUIRE(blank);
    CHECK(!blank.Value() && out.View() == "  \n");
    auto empty = Json5RemoveMember("", missing, out, {});
    REQUIRE(empty);
    CHECK(!empty.Value() && out.View().IsEmpty());
    CHECK(!Json5RemoveMember("{ a: ", missing, out, {}));
    CHECK(!Json5RemoveMember("// only a comment\n", missing, out, {}));
}

} // namespace json5_edit_tests_file
