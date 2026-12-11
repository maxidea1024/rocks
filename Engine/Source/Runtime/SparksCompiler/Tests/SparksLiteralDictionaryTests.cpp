#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/LiteralDictionary.h>
#include <SparksCompiler/Source.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리터럴 사전 reader 시험이다(Docs/Design/ScriptRuntime 24장 28.2절 h-D1·h-D2, S1121). 시험 사전은
// 1줄 '{', 2줄 "format", 3줄부터 절을 쓴다. `"key": 값`에서 값의 열은 key 길이 + 5다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_literal_dictionary_tests_file {

namespace {

constexpr StringView Fix = "Export the dictionary again; do not edit it by hand.";

// 3줄부터 lines를 둔 사전이다.
String Root(Allocator& allocator, StringView lines) noexcept {
    StringBuilder<512> out(allocator);
    out.Append("{\n\"format\": 1,\n").Append(lines).Append("\n}\n");
    String result(allocator);
    static_cast<void>(result.TryAssign(out.View()));
    return result;
}

struct Read {
    explicit Read(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), dictionary(allocator) {
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    LiteralDictionary dictionary;
    bool valid = false;
};

bool ReadText(Read& read, StringView text) noexcept {
    auto id = read.sources.TryAdd("Schema/Game.sparkdict.json", text, read.diagnostics);
    if (!id) {
        return false;
    }

    auto result =
        ReadLiteralDictionary(read.sources, id.Value(), read.diagnostics, read.dictionary);
    if (!result) {
        return false;
    }

    read.valid = result.Value();
    read.diagnostics.Sort(read.sources);
    return true;
}

void Print(Allocator& allocator, StringView text, const Read& read) noexcept {
    platform::WriteDiagnostic(text.Data(), text.ByteCount());
    platform::WriteDiagnostic("\n", 1);
    StringBuilder<512> out(allocator);
    static_cast<void>(AppendDiagnostics(out, read.sources, read.diagnostics));
    platform::WriteDiagnostic(out.View().Data(), out.ByteCount());
}

struct At {
    uint32 line;
    uint32 column;
    StringView message; // 비어 있으면 보지 않는다
};

// S1121이 정확히 이 위치들(메시지)에만 난다.
bool Rejects(StringView text, Span<const At> expected) noexcept {
    SystemAllocator allocator;
    bool same = false;
    {
        Read read(allocator);
        if (ReadText(read, text)) {
            same = !read.valid && read.diagnostics.Count() == expected.Size();
            const SourceFile& file = read.sources.Get(SourceId{0});
            for (usize index = 0; same && index < expected.Size(); ++index) {
                const Diagnostic& diagnostic = read.diagnostics[index];
                const sparks::SourceLocation location = file.Locate(diagnostic.Span().begin);
                same = diagnostic.Code() == DiagnosticCode::InvalidLiteralDictionary &&
                       location.line == expected[index].line &&
                       location.column == expected[index].column && diagnostic.Fix() == Fix &&
                       (expected[index].message.IsEmpty() ||
                        diagnostic.Message() == expected[index].message);
            }

            if (!same) {
                Print(allocator, text, read);
            }
        }
    }

    return same && allocator.Stats().liveAllocations == 0;
}

bool Rejects(StringView text, uint32 line, uint32 column, StringView message) noexcept {
    const At expected[] = {{line, column, message}};
    return Rejects(text, expected);
}

// 3줄부터 lines를 둔 사전이 한 곳에서 거부된다.
bool RejectsSection(StringView lines, uint32 line, uint32 column, StringView message) noexcept {
    SystemAllocator allocator;
    const String text = Root(allocator, lines);
    return Rejects(text.View(), line, column, message);
}

bool Accepts(StringView text) noexcept {
    SystemAllocator allocator;
    bool valid = false;
    {
        Read read(allocator);
        if (ReadText(read, text)) {
            valid = read.valid && read.diagnostics.IsEmpty();
            if (!valid) {
                Print(allocator, text, read);
            }
        }
    }

    return valid && allocator.Stats().liveAllocations == 0;
}

constexpr StringView FullDictionary = R"({
"format": 1,
"tags": { "names": ["Damage.Frost", "Damage", "Damage.Fire", "Heal"],
          "redirects": [{ "from": "Damage.Burn", "to": "Damage.Fire" },
                        { "from": "Hurt", "to": "Damage" }] },
"actions": { "names": ["Gameplay.Jump", "Gameplay.Fire"] },
"cvars": [{ "name": "game.door.speed", "type": "float" },
          { "name": "game.door.locked", "type": "bool" },
          { "name": "game.door.count", "type": "int" },
          { "name": "game.door.label", "type": "string" }]
}
)";

} // namespace

TEST(SparksLiteralDictionary_ReadsEverySection) {
    SystemAllocator allocator;
    {
        Read read(allocator);
        REQUIRE(ReadText(read, FullDictionary));
        CHECK(read.valid);
        CHECK(read.diagnostics.IsEmpty());
        const LiteralDictionary& dictionary = read.dictionary;
        CHECK(dictionary.Source() == SourceId{0});
        CHECK(dictionary.HasSection(LiteralKind::Tag));
        CHECK(dictionary.HasSection(LiteralKind::Action));
        CHECK(dictionary.HasSection(LiteralKind::CVar));
        CHECK(!dictionary.HasSection(LiteralKind::Count));
        CHECK(dictionary.Count(LiteralKind::Tag) == 4);
        CHECK(dictionary.Count(LiteralKind::Action) == 2);
        CHECK(dictionary.Count(LiteralKind::CVar) == 4);
        CHECK(dictionary.Count(LiteralKind::Count) == 0);

        // 이름은 byte 같음으로만 찾는다(종류마다 따로).
        CHECK(dictionary.Contains(LiteralKind::Tag, "Damage"));
        CHECK(dictionary.Contains(LiteralKind::Tag, "Damage.Fire"));
        CHECK(dictionary.Contains(LiteralKind::Tag, "Heal"));
        CHECK(!dictionary.Contains(LiteralKind::Tag, "damage"));
        CHECK(!dictionary.Contains(LiteralKind::Tag, "Damage.Burn")); // redirect는 이름이 아니다
        CHECK(!dictionary.Contains(LiteralKind::Tag, "Gameplay.Jump"));
        CHECK(dictionary.Contains(LiteralKind::Action, "Gameplay.Jump"));
        CHECK(!dictionary.Contains(LiteralKind::Action, "Damage"));
        CHECK(dictionary.Contains(LiteralKind::CVar, "game.door.speed"));
        CHECK(!dictionary.Contains(LiteralKind::Count, "Damage"));

        CHECK(dictionary.RedirectOf("Damage.Burn") == "Damage.Fire");
        CHECK(dictionary.RedirectOf("Hurt") == "Damage");
        CHECK(dictionary.RedirectOf("Damage.Fire").IsEmpty());
        CHECK(dictionary.RedirectOf("Nothing").IsEmpty());

        CHECK(dictionary.CVarType("game.door.speed") == LiteralValueType::Float);
        CHECK(dictionary.CVarType("game.door.locked") == LiteralValueType::Bool);
        CHECK(dictionary.CVarType("game.door.count") == LiteralValueType::Int);
        CHECK(dictionary.CVarType("game.door.label") == LiteralValueType::String);
        CHECK(dictionary.CVarType("game.door.other") == LiteralValueType::None);

        // 가까운 이름: 대소문자만 다른 이름이 먼저, 그다음 편집 거리.
        CHECK(dictionary.Nearest(LiteralKind::Tag, "damage.fire", 2) == "Damage.Fire");
        CHECK(dictionary.Nearest(LiteralKind::Tag, "Damage.Fir", 2) == "Damage.Fire");
        CHECK(dictionary.Nearest(LiteralKind::Tag, "Damage.Frst", 2) == "Damage.Frost");
        CHECK(dictionary.Nearest(LiteralKind::Tag, "Heel", 1) == "Heal");
        CHECK(dictionary.Nearest(LiteralKind::Tag, "Hxxl", 1).IsEmpty());
        CHECK(dictionary.Nearest(LiteralKind::Action, "Gameplay.Jmup", 2) == "Gameplay.Jump");
        CHECK(dictionary.Nearest(LiteralKind::CVar, "game.door.sped", 2) == "game.door.speed");
        CHECK(dictionary.Nearest(LiteralKind::Count, "Heal", 2).IsEmpty());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLiteralDictionary_NearestTiesTakeTheFirstName) {
    SystemAllocator allocator;
    {
        Read read(allocator);
        REQUIRE(ReadText(read, "{ \"format\": 1, \"tags\": { \"names\": [\"Ac\", \"Ab\"] } }"));
        CHECK(read.valid);
        CHECK(read.dictionary.Nearest(LiteralKind::Tag, "Ax", 1) == "Ab");
        CHECK(read.dictionary.Nearest(LiteralKind::Tag, "Ax", 0).IsEmpty());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLiteralDictionary_MissingSectionsAreNotChecked) {
    SystemAllocator allocator;
    {
        Read read(allocator);
        REQUIRE(ReadText(read, "{ \"format\": 1 }"));
        CHECK(read.valid);
        const LiteralKind kinds[] = {LiteralKind::Tag, LiteralKind::Action, LiteralKind::CVar};
        for (const LiteralKind kind : kinds) {
            CHECK(!read.dictionary.HasSection(kind));
            CHECK(read.dictionary.Count(kind) == 0);
            CHECK(read.dictionary.SectionSpan(kind).begin == read.dictionary.SectionSpan(kind).end);
        }
    }

    {
        // 빈 절은 절이 있는 것이다(대조할 이름이 하나도 없다).
        Read read(allocator);
        REQUIRE(ReadText(read, "{ \"format\": 1, \"actions\": { \"names\": [] }, \"cvars\": [] }"));
        CHECK(read.valid);
        CHECK(!read.dictionary.HasSection(LiteralKind::Tag));
        CHECK(read.dictionary.HasSection(LiteralKind::Action));
        CHECK(read.dictionary.HasSection(LiteralKind::CVar));
        CHECK(read.dictionary.Count(LiteralKind::Action) == 0);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
    CHECK(Accepts(FullDictionary));
    CHECK(Accepts("{ \"format\": 1, \"tags\": { \"names\": [\"A\"], \"redirects\": [] } }"));
}

TEST(SparksLiteralDictionary_RootS1121) {
    CHECK(Rejects("[1]", 1, 1, "The literal dictionary must be one JSON object."));
    CHECK(Rejects("{\n\"tags\": { \"names\": [] }\n}", 1, 1,
                  "Key 'format' is missing from a literal dictionary."));
    CHECK(Rejects("{\n\"format\": 2\n}", 2, 11, "The literal dictionary format is not 1."));
    CHECK(Rejects("{\n\"format\": \"1\"\n}", 2, 11, "The literal dictionary format is not 1."));
    CHECK(
        RejectsSection("\"extra\": 1", 3, 10, "Key 'extra' is not a key of a literal dictionary."));

    // JSON이 아니면 그 자리 하나다.
    SystemAllocator allocator;
    {
        Read read(allocator);
        REQUIRE(ReadText(read, "{ \"format\": 1, }"));
        CHECK(!read.valid);
        REQUIRE(read.diagnostics.Count() == 1);
        CHECK(read.diagnostics[0].Code() == DiagnosticCode::InvalidLiteralDictionary);
        CHECK(read.diagnostics[0].Message() == "The literal dictionary is not valid JSON.");
        CHECK(!read.diagnostics[0].Explanation().IsEmpty());
    }
    CHECK(allocator.Stats().liveAllocations == 0);

    // 오류마다 하나씩, 끝까지 읽는다.
    const At all[] = {{2, 11, "The literal dictionary format is not 1."},
                      {3, 10, "Key 'extra' is not a key of a literal dictionary."},
                      {4, 9, "A name section must be an object with 'names'."}};
    CHECK(Rejects("{\n\"format\": 3,\n\"extra\": 1,\n\"tags\": 1\n}", all));
}

TEST(SparksLiteralDictionary_NameSectionS1121) {
    CHECK(RejectsSection("\"tags\": 1", 3, 9, "A name section must be an object with 'names'."));
    CHECK(
        RejectsSection("\"actions\": []", 3, 12, "A name section must be an object with 'names'."));
    CHECK(RejectsSection("\"tags\": {}", 3, 9, "Key 'names' is missing from a name section."));
    CHECK(RejectsSection("\"tags\": {\"names\": 1}", 3, 19, "'names' must be an array of names."));
    CHECK(RejectsSection("\"tags\": {\"names\": [\"\"]}", 3, 20,
                         "A name must be a non-empty string."));
    CHECK(
        RejectsSection("\"tags\": {\"names\": [1]}", 3, 20, "A name must be a non-empty string."));
    CHECK(RejectsSection("\"tags\": {\"names\": [], \"other\": 1}", 3, 32,
                         "Key 'other' is not a key of a name section."));

    // 액션 절에는 redirect가 없다.
    CHECK(RejectsSection("\"actions\": {\"names\": [], \"redirects\": []}", 3, 39,
                         "Key 'redirects' is not a key of a name section."));
}

TEST(SparksLiteralDictionary_CVarSectionS1121) {
    CHECK(RejectsSection("\"cvars\": {}", 3, 10, "'cvars' must be an array."));
    CHECK(RejectsSection("\"cvars\": [1]", 3, 11,
                         "A CVar entry must be an object with 'name' and 'type'."));
    CHECK(RejectsSection("\"cvars\": [{\"name\": \"a\"}]", 3, 11,
                         "Key 'type' is missing from a CVar entry."));
    CHECK(RejectsSection("\"cvars\": [{\"type\": \"int\"}]", 3, 11,
                         "Key 'name' is missing from a CVar entry."));
    CHECK(RejectsSection("\"cvars\": [{\"name\": \"a\", \"type\": \"double\"}]", 3, 33,
                         "A CVar type is 'bool', 'int', 'float' or 'string'."));
    CHECK(RejectsSection("\"cvars\": [{\"name\": \"a\", \"type\": 1}]", 3, 33,
                         "A CVar type is 'bool', 'int', 'float' or 'string'."));
    CHECK(RejectsSection("\"cvars\": [{\"name\": \"\", \"type\": \"int\"}]", 3, 20,
                         "A CVar name must be a non-empty string."));
    CHECK(RejectsSection("\"cvars\": [{\"name\": \"a\", \"type\": \"int\", \"default\": 1}]", 3, 51,
                         "Key 'default' is not a key of a CVar entry."));
}

TEST(SparksLiteralDictionary_DuplicatesS1121) {
    // 정렬 뒤 뒤쪽(원문에서 나중) 자리에 낸다.
    CHECK(RejectsSection("\"tags\": {\"names\": [\"B\", \"A\", \"B\"]}", 3, 30,
                         "The name 'B' appears twice."));
    CHECK(RejectsSection("\"actions\": {\"names\": [\"J\", \"J\"]}", 3, 28,
                         "The name 'J' appears twice."));
    CHECK(RejectsSection("\"cvars\": [{\"name\": \"a\", \"type\": \"int\"},\n"
                         "{\"name\": \"a\", \"type\": \"float\"}]",
                         4, 10, "The name 'a' appears twice."));
    CHECK(RejectsSection("\"tags\": {\"names\": [\"T\"],\n"
                         "\"redirects\": [{\"from\": \"O\", \"to\": \"T\"},\n"
                         "{\"from\": \"O\", \"to\": \"T\"}]}",
                         5, 10, "The redirect 'O' appears twice."));

    // 종류가 다르면 같은 이름이어도 된다.
    SystemAllocator allocator;
    const String shared = Root(allocator, "\"tags\": {\"names\": [\"A\"]},\n"
                                          "\"actions\": {\"names\": [\"A\"]},\n"
                                          "\"cvars\": [{\"name\": \"A\", \"type\": \"int\"}]");
    CHECK(Accepts(shared.View()));

    // 메시지의 이름은 인쇄 가능한 ASCII만 64 byte까지 싣는다.
    CHECK(RejectsSection("\"tags\": {\"names\": [\"\\u00e9X\", \"\\u00e9X\"]}", 3, 31,
                         "The name 'X' appears twice."));
}

TEST(SparksLiteralDictionary_RedirectS1121) {
    CHECK(RejectsSection("\"tags\": {\"names\": [],\n\"redirects\": {}}", 4, 14,
                         "'redirects' must be an array."));
    CHECK(RejectsSection("\"tags\": {\"names\": [],\n\"redirects\": [1]}", 4, 15,
                         "A redirect must be an object with 'from' and 'to'."));
    CHECK(RejectsSection("\"tags\": {\"names\": [\"T\"],\n\"redirects\": [{\"from\": \"O\"}]}", 4,
                         15, "Key 'to' is missing from a redirect."));
    CHECK(RejectsSection(
        "\"tags\": {\"names\": [\"T\"],\n\"redirects\": [{\"from\": \"\", \"to\": \"T\"}]}", 4, 24,
        "A redirect 'from' must be a non-empty string."));
    CHECK(RejectsSection(
        "\"tags\": {\"names\": [\"T\"],\n\"redirects\": [{\"from\": \"O\", \"to\": 1}]}", 4, 35,
        "A redirect 'to' must be a non-empty string."));
    CHECK(RejectsSection("\"tags\": {\"names\": [\"T\"],\n\"redirects\": [{\"from\": \"O\", "
                         "\"to\": \"T\", \"x\": 0}]}",
                         4, 45, "Key 'x' is not a key of a redirect."));

    // 옛 이름이 아직 태그다.
    CHECK(RejectsSection(
        "\"tags\": {\"names\": [\"T\", \"U\"],\n\"redirects\": [{\"from\": \"U\", \"to\": \"T\"}]}",
        4, 24, "The redirect 'U' names a tag that still exists."));
    // 대상이 태그가 아니다(사슬도 — 내보내기가 최종 대상으로 푼다).
    CHECK(RejectsSection(
        "\"tags\": {\"names\": [\"T\"],\n\"redirects\": [{\"from\": \"O\", \"to\": \"X\"}]}", 4, 24,
        "The redirect 'O' points to a name that is not a tag."));
    CHECK(RejectsSection("\"tags\": {\"names\": [\"T\"],\n"
                         "\"redirects\": [{\"from\": \"O\", \"to\": \"P\"},\n"
                         "{\"from\": \"P\", \"to\": \"T\"}]}",
                         4, 24, "The redirect 'O' points to a name that is not a tag."));
}

TEST(SparksLiteralDictionary_RejectsUnusableSources) {
    SystemAllocator allocator;
    {
        SourceSet sources(allocator);
        DiagnosticList diagnostics(allocator);
        auto id = sources.TryAdd("Schema/X.sparkdict.json", "\xFF", diagnostics);
        REQUIRE(id);
        LiteralDictionary dictionary(allocator);
        auto read = ReadLiteralDictionary(sources, id.Value(), diagnostics, dictionary);
        CHECK(!read && read.Error() == ErrorCode::InvalidArgument);
        auto missing = ReadLiteralDictionary(sources, SourceId{5}, diagnostics, dictionary);
        CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLiteralDictionary_ReadAgainReplacesContent) {
    SystemAllocator allocator;
    {
        Read read(allocator);
        REQUIRE(ReadText(read, FullDictionary));
        auto id = read.sources.TryAdd("Schema/Other.sparkdict.json",
                                      "{ \"format\": 1, \"actions\": { \"names\": [\"Other\"] } }",
                                      read.diagnostics);
        REQUIRE(id);
        auto again =
            ReadLiteralDictionary(read.sources, id.Value(), read.diagnostics, read.dictionary);
        REQUIRE(again);
        CHECK(again.Value());
        CHECK(read.dictionary.Source() == id.Value());
        CHECK(!read.dictionary.HasSection(LiteralKind::Tag));
        CHECK(read.dictionary.RedirectOf("Hurt").IsEmpty());
        CHECK(read.dictionary.Count(LiteralKind::Action) == 1);
        CHECK(read.dictionary.Contains(LiteralKind::Action, "Other"));
        CHECK(!read.dictionary.Contains(LiteralKind::Action, "Gameplay.Jump"));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLiteralDictionary_AllocationFailureEverywhere) {
    SystemAllocator backing;
    constexpr StringView Text = R"({ "format": 1,
  "tags": { "names": ["B", "A"], "redirects": [{ "from": "C", "to": "A" }] },
  "actions": { "names": ["J"] },
  "cvars": [{ "name": "x", "type": "int" }, { "name": "x", "type": "bool" }] })";
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 failAt = 1; !succeeded && failAt < 10000; ++failAt) {
        test::NFailAllocator allocator(backing);
        {
            SourceSet sources(allocator);
            DiagnosticList diagnostics(allocator);
            allocator.DisableFailure();
            auto id = sources.TryAdd("Schema/A.sparkdict.json", Text, diagnostics);
            REQUIRE(id);
            LiteralDictionary dictionary(allocator);
            allocator.FailOnAttempt(failAt);
            auto read = ReadLiteralDictionary(sources, id.Value(), diagnostics, dictionary);
            if (read) {
                succeeded = true;
                CHECK(!read.Value());
                CHECK(diagnostics.Count() == 1); // CVar 이름 중복 하나
            } else {
                ++failures;
                CHECK(read.Error() == ErrorCode::OutOfMemory);
            }
        }
        CHECK(backing.Stats().liveAllocations == 0);
    }

    CHECK(succeeded);
    CHECK(failures >= 5);
}

// 여러 사전 파일: 종류마다 그 절이 있는 형식 오류 없는 첫 파일을 쓰고, 뒤 파일의 같은 절은
// S1121이다(그 파일의 다른 절은 쓴다).
TEST(SparksLiteralDictionary_CompilationTakesOneFilePerKind) {
    SystemAllocator allocator;
    {
        SourceSet sources(allocator);
        DiagnosticList diagnostics(allocator);
        Compilation compilation(allocator, sources);
        CHECK(compilation.DictionaryFor(LiteralKind::Tag) == nullptr);
        const StringView texts[] = {
            // 형식 오류 — 절을 차지하지 않는다.
            "{ \"format\": 2, \"cvars\": [] }",
            "{ \"format\": 1, \"tags\": { \"names\": [\"A\"] } }",
            "{\n\"format\": 1,\n\"tags\": { \"names\": [\"B\"] },\n\"actions\": { \"names\": "
            "[\"J\"] }\n}",
            "{\n\"format\": 1,\n\"cvars\": [],\n\"actions\": { \"names\": [] }\n}",
        };
        const StringView paths[] = {"Schema/Bad.sparkdict.json", "Schema/First.sparkdict.json",
                                    "Schema/Second.sparkdict.json", "Schema/Third.sparkdict.json"};
        SourceId ids[4];
        for (usize at = 0; at < 4; ++at) {
            auto id = sources.TryAdd(paths[at], texts[at], diagnostics);
            REQUIRE(id);
            ids[at] = id.Value();
            REQUIRE(compilation.AddLiteralDictionary(id.Value()));
        }

        auto checked = compilation.Check(diagnostics);
        REQUIRE(checked);
        diagnostics.Sort(sources);
        REQUIRE(diagnostics.Count() == 3);
        const usize order[] = {0, 2, 3}; // 경로 순: Bad, Second, Third
        const uint32 lines[] = {1, 3, 4};
        const uint32 columns[] = {13, 9, 12};
        for (usize at = 0; at < 3; ++at) {
            const Diagnostic& diagnostic = diagnostics[at];
            CHECK(diagnostic.Code() == DiagnosticCode::InvalidLiteralDictionary);
            CHECK(diagnostic.Source() == ids[order[at]]);
            const sparks::SourceLocation location =
                sources.Get(diagnostic.Source()).Locate(diagnostic.Span().begin);
            CHECK(location.line == lines[at]);
            CHECK(location.column == columns[at]);
        }

        CHECK(diagnostics[1].Message() ==
              "This dictionary section is also in an earlier literal dictionary.");
        const LiteralDictionary* tags = compilation.DictionaryFor(LiteralKind::Tag);
        REQUIRE(tags != nullptr);
        CHECK(tags->Source() == ids[1]);
        CHECK(tags->Contains(LiteralKind::Tag, "A"));
        const LiteralDictionary* actions = compilation.DictionaryFor(LiteralKind::Action);
        REQUIRE(actions != nullptr);
        CHECK(actions->Source() == ids[2]);
        const LiteralDictionary* cvars = compilation.DictionaryFor(LiteralKind::CVar);
        REQUIRE(cvars != nullptr);
        CHECK(cvars->Source() == ids[3]);
        CHECK(compilation.DictionaryFor(LiteralKind::Count) == nullptr);

        auto late = compilation.AddLiteralDictionary(ids[1]);
        CHECK(!late && late.Error() == ErrorCode::InvalidArgument);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLiteralDictionary_CompilationApiMisuse) {
    SystemAllocator allocator;
    {
        SourceSet sources(allocator);
        DiagnosticList diagnostics(allocator);
        Compilation compilation(allocator, sources);
        auto missing = compilation.AddLiteralDictionary(SourceId{3});
        CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);

        // 쓸 수 없는 원문(UTF-8 아님)은 원문 진단만 있고 사전은 없다.
        auto id = sources.TryAdd("Schema/X.sparkdict.json", "\xFF", diagnostics);
        REQUIRE(id);
        REQUIRE(compilation.AddLiteralDictionary(id.Value()));
        const usize before = diagnostics.Count();
        REQUIRE(compilation.Check(diagnostics));
        CHECK(diagnostics.Count() == before);
        CHECK(compilation.DictionaryFor(LiteralKind::Tag) == nullptr);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

// 사전(비어 있으면 없음)과 모듈 하나(full 패키지 Game의 Main.spark)를 검사한 진단이다.
// 검사한 모듈 원문이다(CheckWith).
SourceId mainSource;

struct Checked {
    explicit Checked(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources) {
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    ErrorCode error = ErrorCode::None;
};

// `@cvar`가 쓰는 엔진 WorldService 하나뿐인 schema다.
constexpr StringView WorldServiceSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
  { "name": "WorldService", "id": "5a7e000000000000000000000000000a", "kind": "object",
    "scriptExtensible": true } ] })";

bool CheckWith(Checked& checked, StringView dictionary, StringView source) noexcept {
    auto schema = checked.sources.TryAdd("Schema/Engine.sparkbind.json", WorldServiceSchema,
                                         checked.diagnostics);
    if (!schema || !checked.compilation.AddBindingSchema(schema.Value())) {
        return false;
    }

    if (!dictionary.IsEmpty()) {
        auto id =
            checked.sources.TryAdd("Schema/Game.sparkdict.json", dictionary, checked.diagnostics);
        if (!id || !checked.compilation.AddLiteralDictionary(id.Value())) {
            return false;
        }
    }

    auto manifest = checked.sources.TryAdd("Game/SparksPackage.json5",
                                           "{ name: \"Game\", sparks: 1, profile: \"full\" }",
                                           checked.diagnostics);
    if (!manifest) {
        return false;
    }

    auto package = checked.compilation.AddPackage(manifest.Value());
    auto module = checked.sources.TryAdd("Game/Main.spark", source, checked.diagnostics);
    mainSource = module ? module.Value() : SourceId{};
    if (!package || !module ||
        !checked.compilation.AddModule(package.Value(), module.Value(), "Main.spark")) {
        return false;
    }

    auto ran = checked.compilation.Check(checked.diagnostics);
    if (!ran) {
        checked.error = ran.Error();
        return false;
    }

    checked.diagnostics.Sort(checked.sources);
    return true;
}

void PrintChecked(Allocator& allocator, const Checked& checked) noexcept {
    StringBuilder<1024> out(allocator);
    static_cast<void>(AppendDiagnostics(out, checked.sources, checked.diagnostics));
    platform::WriteDiagnostic(out.View().Data(), out.ByteCount());
}

constexpr StringView LiteralSource = R"(fn F() {
    _ = Tag("Damage.Fir");
    _ = Tag("Zzz");
    _ = Action("Gameplay.Jmup");
    _ = Action("Nope");
    let c: CVarRef<int> = CVar("game.door.speed");
    let d: CVarRef<int> = CVar("game.door.sped");
    let e: CVarRef<string> = CVar("nothing");
    _ = c; _ = d; _ = e;
    _ = Tag("Damage.Burn");
    _ = Tag("Hurt");
}
)";

} // namespace

// 대조 진단의 메시지·고치기(가까운 이름 제시, 종류별 문구)다.
TEST(SparksLiteralDictionary_CheckerMessages) {
    SystemAllocator allocator;
    {
        Checked checked(allocator);
        REQUIRE(CheckWith(checked, FullDictionary, LiteralSource));
        struct Want {
            DiagnosticCode code;
            uint32 line;
            uint32 column;
            StringView message;
            StringView fix;
        };
        const Want wants[] = {
            {DiagnosticCode::UnknownLiteralName, 2, 13, "Unknown tag 'Damage.Fir'.",
             "Write 'Damage.Fire'."},
            {DiagnosticCode::UnknownLiteralName, 3, 13, "Unknown tag 'Zzz'.",
             "Add the tag to the engine and export the dictionary again, or use 'Tag.Find(text)' "
             "at run time."},
            {DiagnosticCode::UnknownLiteralName, 4, 16, "Unknown input action 'Gameplay.Jmup'.",
             "Write 'Gameplay.Jump'."},
            {DiagnosticCode::UnknownLiteralName, 5, 16, "Unknown input action 'Nope'.",
             "Add the input action to the engine and export the dictionary again, or use "
             "'InputAction.Find(text)' at run time."},
            {DiagnosticCode::LiteralTypeMismatch, 6, 32,
             "CVar 'game.door.speed' holds float, not int.", "Use 'CVarRef<float>'."},
            {DiagnosticCode::UnknownLiteralName, 7, 32, "Unknown CVar 'game.door.sped'.",
             "Write 'game.door.speed'."},
            {DiagnosticCode::UnknownLiteralName, 8, 35, "Unknown CVar 'nothing'.",
             "Define it with '@cvar', or add it to the engine and export the dictionary again."},
        };
        bool same = checked.diagnostics.Count() == sizeof(wants) / sizeof(wants[0]);
        const SourceFile& file = checked.sources.Get(mainSource);
        for (usize at = 0; same && at < checked.diagnostics.Count(); ++at) {
            const Diagnostic& diagnostic = checked.diagnostics[at];
            const sparks::SourceLocation location = file.Locate(diagnostic.Span().begin);
            same = diagnostic.Code() == wants[at].code && diagnostic.Source() == mainSource &&
                   location.line == wants[at].line && location.column == wants[at].column &&
                   diagnostic.Message() == wants[at].message && diagnostic.Fix() == wants[at].fix;
        }

        if (!same) {
            PrintChecked(allocator, checked);
        }

        CHECK(same);
        // 태그 redirect(10·11줄)는 진단 없이 받는다(대상 이름은 corpus
        // Codegen/DictionaryRedirect.ir).
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 태그 redirect의 옛 이름은 진단 없이 받고 bytecode 리터럴 참조에는 대상 이름을 싣는다(h-D3).
TEST(SparksLiteralDictionary_RedirectLoadsTheTarget) {
    SystemAllocator allocator;
    {
        Checked checked(allocator);
        const bool ran = CheckWith(checked, FullDictionary,
                                   "fn Old(): Tag {\n    return Tag(\"Damage.Burn\");\n}\n");
        CHECK(checked.error == ErrorCode::None);
        REQUIRE(ran);
        CHECK(checked.diagnostics.IsEmpty());
        if (!checked.diagnostics.IsEmpty()) {
            PrintChecked(allocator, checked);
        }

        StringBuilder<2048> dump(allocator);
        REQUIRE(checked.compilation.AppendBytecodeDump(dump, 0));
        CHECK(dump.View().Contains("literal Tag \"Damage.Fire\"", StringComparison::CaseSensitive));
        CHECK(!dump.View().Contains("Damage.Burn", StringComparison::CaseSensitive));
        if (!dump.View().Contains("literal Tag \"Damage.Fire\"", StringComparison::CaseSensitive)) {
            platform::WriteDiagnostic(dump.View().Data(), dump.ByteCount());
        }
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 사전이 없거나 그 종류의 절이 없거나 형식 오류인 사전이면 그 종류를 대조하지 않는다(h-D1).
TEST(SparksLiteralDictionary_UncheckedKinds) {
    SystemAllocator allocator;
    {
        Checked checked(allocator);
        REQUIRE(CheckWith(checked, StringView(), LiteralSource));
        CHECK(checked.diagnostics.IsEmpty());
        if (!checked.diagnostics.IsEmpty()) {
            PrintChecked(allocator, checked);
        }
    }

    {
        // 태그 절만 있다: 액션·CVar는 대조하지 않는다.
        Checked checked(allocator);
        REQUIRE(CheckWith(checked,
                          "{ \"format\": 1, \"tags\": { \"names\": [\"Damage.Fire\", \"Hurt\", "
                          "\"Zzz\", \"Damage.Burn\"] } }",
                          LiteralSource));
        REQUIRE(checked.diagnostics.Count() == 1);
        CHECK(checked.diagnostics[0].Message() == "Unknown tag 'Damage.Fir'.");
    }

    {
        // 형식 오류 사전은 S1121만 내고 어느 종류도 대조하지 않는다.
        Checked checked(allocator);
        REQUIRE(
            CheckWith(checked, "{ \"format\": 2, \"tags\": { \"names\": [] } }", LiteralSource));
        REQUIRE(checked.diagnostics.Count() == 1);
        CHECK(checked.diagnostics[0].Code() == DiagnosticCode::InvalidLiteralDictionary);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 같은 컴파일의 `@cvar`는 사전 절이 없어도 대조하고, 엔진 사전과 이름이 겹치면 타입이 같아야
// 한다.
TEST(SparksLiteralDictionary_ScriptCVars) {
    constexpr StringView Source = R"(open class DoorSettings : WorldService {
    @cvar("game.door.speed", Help: "Door speed") var Speed = 1;
    @cvar("game.local.count", Help: "Local count") var Count = 3;
}

fn F() {
    let a: CVarRef<int> = CVar("game.local.count");
    let b: CVarRef<float> = CVar("game.local.count");
    _ = a; _ = b;
}
)";
    SystemAllocator allocator;
    {
        Checked checked(allocator);
        REQUIRE(CheckWith(checked, StringView(), Source));
        if (checked.diagnostics.Count() != 1) {
            PrintChecked(allocator, checked);
        }

        REQUIRE(checked.diagnostics.Count() == 1);
        CHECK(checked.diagnostics[0].Code() == DiagnosticCode::LiteralTypeMismatch);
        CHECK(checked.diagnostics[0].Message() == "CVar 'game.local.count' holds int, not float.");
    }

    {
        Checked checked(allocator);
        REQUIRE(CheckWith(checked, FullDictionary, Source));
        REQUIRE(checked.diagnostics.Count() == 2);
        CHECK(checked.diagnostics[0].Message() ==
              "CVar 'game.door.speed' holds float in the engine, not int.");
        CHECK(checked.diagnostics[0].Fix() == "Use another name, or make the field a 'float'.");
        CHECK(checked.diagnostics[1].Message() == "CVar 'game.local.count' holds int, not float.");
        if (checked.diagnostics.Count() != 2) {
            PrintChecked(allocator, checked);
        }
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 언어 서버가 쓰는 공개 질의다(ScriptRuntime 24장 28.8절 h3-D4): 사전 이름 열거(byte 순), 검증
// 리터럴 호출 판정, `@cvar` 표(CVar 리터럴이 없어도 채운다).
TEST(SparksLiteralDictionary_PublicQueries) {
    SystemAllocator allocator;
    {
        Read read(allocator);
        REQUIRE(ReadText(read, FullDictionary));
        const LiteralDictionary& dictionary = read.dictionary;
        CHECK(dictionary.NameAt(LiteralKind::Tag, 0) == "Damage");
        CHECK(dictionary.NameAt(LiteralKind::Tag, 1) == "Damage.Fire");
        CHECK(dictionary.NameAt(LiteralKind::Tag, 2) == "Damage.Frost");
        CHECK(dictionary.NameAt(LiteralKind::Tag, 3) == "Heal");
        CHECK(dictionary.NameAt(LiteralKind::Action, 0) == "Gameplay.Fire");
        CHECK(dictionary.NameAt(LiteralKind::Action, 1) == "Gameplay.Jump");
        CHECK(dictionary.NameAt(LiteralKind::CVar, 0) == "game.door.count");
        CHECK(dictionary.CVarTypeAt(0) == LiteralValueType::Int);
        CHECK(dictionary.NameAt(LiteralKind::CVar, 1) == "game.door.label");
        CHECK(dictionary.CVarTypeAt(1) == LiteralValueType::String);
        CHECK(dictionary.NameAt(LiteralKind::CVar, 2) == "game.door.locked");
        CHECK(dictionary.CVarTypeAt(2) == LiteralValueType::Bool);
        CHECK(dictionary.NameAt(LiteralKind::CVar, 3) == "game.door.speed");
        CHECK(dictionary.CVarTypeAt(3) == LiteralValueType::Float);
    }

    constexpr StringView Source = R"(open class DoorSettings : WorldService {
    @cvar("game.local.count", Help: "Local count") var Count = 3;
    @cvar("game.local.rate", Help: "Local rate") var Rate = 1.5;
    var Plain = 1;
}

fn Named(name: string) {
    _ = name;
}

fn F() {
    _ = Tag("Damage");
    _ = Tag("Heal");
    _ = Action("Gameplay.Jump");
    Named("Damage");
}
)";
    {
        Checked checked(allocator);
        REQUIRE(CheckWith(checked, FullDictionary, Source));
        if (!checked.diagnostics.IsEmpty()) {
            PrintChecked(allocator, checked);
        }

        CHECK(checked.diagnostics.IsEmpty());
        const Compilation& compilation = checked.compilation;
        const SyntaxTree* tree = compilation.ModuleTree(0);
        REQUIRE(tree != nullptr);
        uint32 counts[static_cast<usize>(LiteralKind::Count)] = {};
        uint32 calls = 0;
        for (uint32 node = 0; node < tree->NodeCount(); ++node) {
            LiteralKind kind = LiteralKind::Count;
            calls += tree->Node(node).kind == SyntaxKind::Call ? 1 : 0;
            if (compilation.LiteralCallKind(0, node, kind)) {
                ++counts[static_cast<usize>(kind)];
            }
        }

        CHECK(calls == 4); // Named 호출은 리터럴이 아니다
        CHECK(counts[static_cast<usize>(LiteralKind::Tag)] == 2);
        CHECK(counts[static_cast<usize>(LiteralKind::Action)] == 1);
        CHECK(counts[static_cast<usize>(LiteralKind::CVar)] == 0);
        LiteralKind unused = LiteralKind::Count;
        CHECK(!compilation.LiteralCallKind(1, 0, unused));
        CHECK(!compilation.LiteralCallKind(0, tree->NodeCount(), unused));
        CHECK(!compilation.LiteralCallKind(0, tree->Root(), unused));
        CHECK(unused == LiteralKind::Count);

        // `@cvar` 표: 심볼 순, CVar 리터럴이 없어도 채운다.
        REQUIRE(compilation.ScriptCVarCount() == 2);
        CHECK(compilation.ScriptCVarAt(0).name == "game.local.count");
        CHECK(compilation.ScriptCVarAt(0).type == LiteralValueType::Int);
        CHECK(compilation.ScriptCVarAt(1).name == "game.local.rate");
        CHECK(compilation.ScriptCVarAt(1).type == LiteralValueType::Float);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace sparks_literal_dictionary_tests_file
