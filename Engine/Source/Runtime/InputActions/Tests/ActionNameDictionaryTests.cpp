#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 액션 이름 사전 시험이다(Docs/Design/InputActions 8절 — IA10): 이름 규칙·충돌(같은 이름 다른
// id·다른 이름 같은 id·대소문자만 다름)·모르는 키·id 없음·결정적 번호·조회 양성·음성·폴더 원천.
using namespace rocks;
using namespace rocks::input;
namespace action_name_dictionary_tests_file {

namespace {

constexpr StringView JumpIdText = "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596";
constexpr StringView FireIdText = "0b9e3c1d-2a4f-4e6b-8c7d-5f1e2d3c4b5a";
constexpr StringView LookIdText = "a1b2c3d4e5f60718293a4b5c6d7e8f90";
constexpr StringView OtherIdText = "11111111222233334444555566667777";

Guid IdOf(StringView text) noexcept {
    auto parsed = TryParseGuid(text);
    CHECK(parsed);
    return parsed ? parsed.Value() : Guid{};
}

bool ReportContains(StringView report, StringView needle) noexcept {
    return report.Contains(needle, StringComparison::CaseSensitive);
}

usize CountReportLines(StringView report) noexcept {
    usize lines = 0;
    for (const char character : report) {
        if (character == '\n') {
            ++lines;
        }
    }

    return lines;
}

// 원천 글자 하나로 사전을 빌드한다(origin "Main.json5").
Result<void> TryBuildFromText(Allocator& allocator, StringView text, ActionNameDictionary& out,
                              StringBuilderBase& report) noexcept {
    ActionNameDictionaryBuilder builder(allocator);
    if (auto added = builder.TryAddText(text, "Main.json5"); !added) {
        return added;
    }

    return builder.TryBuild(out, report);
}

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다). 이름은 실행·시험마다 다르다.
struct ActionScratchDirectory {
    ActionScratchDirectory() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-action-names-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~ActionScratchDirectory() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    bool Write(StringView relative, StringView text) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(text.Data(), text.ByteCount());
        return static_cast<bool>(written.status) && written.bytes == text.ByteCount() &&
               static_cast<bool>(file.Close());
    }

    bool MakeFolder(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        return static_cast<bool>(
            platform::PhysicalFileSystem().MakeDirectory(path, builder.ByteCount()));
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

} // namespace

// 8.4절: 번호는 이름 byte 순 1부터, 조회 양성·음성, 대소문자 구분, comment는 남기지 않는다.
TEST(ActionNames_BuildAndLookup) {
    SystemAllocator allocator;
    ActionNameDictionary dictionary(allocator);
    CHECK(dictionary.Count() == 0);
    CHECK(!dictionary.Contains(NoActionName));
    CHECK(!dictionary.Contains(1));
    CHECK(dictionary.Find("Gameplay.Jump") == NoActionName);

    StringBuilder<512> report(allocator);
    REQUIRE(TryBuildFromText(allocator, R"({
  // 사람이 고치는 파일이라 JSON5 주석·끝 쉼표를 쓴다.
  actions: [
    { name: "Gameplay.Jump", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596", comment: "Jump button" },
    { name: "Gameplay.Fire", id: "0b9e3c1d-2a4f-4e6b-8c7d-5f1e2d3c4b5a" },
    { name: "Look", id: "a1b2c3d4e5f60718293a4b5c6d7e8f90" },
  ],
})",
                             dictionary, report));
    CHECK(report.View().IsEmpty());
    CHECK(dictionary.Count() == 3);

    // byte 순: "Gameplay.Fire" < "Gameplay.Jump" < "Look".
    const ActionNameIndex fire = dictionary.Find("Gameplay.Fire");
    const ActionNameIndex jump = dictionary.Find("Gameplay.Jump");
    const ActionNameIndex look = dictionary.Find("Look");
    CHECK(fire == 1);
    CHECK(jump == 2);
    CHECK(look == 3);
    CHECK(dictionary.Name(fire) == "Gameplay.Fire");
    CHECK(dictionary.Name(look) == "Look");
    CHECK(dictionary.IdOf(jump) == IdOf(JumpIdText));
    CHECK(dictionary.IdOf(fire) == IdOf(FireIdText));
    CHECK(dictionary.IdOf(look) == IdOf(LookIdText));
    CHECK(dictionary.Contains(3));
    CHECK(!dictionary.Contains(4));
    CHECK(!dictionary.Contains(NoActionName));

    CHECK(dictionary.FindById(IdOf(JumpIdText)) == jump);
    CHECK(dictionary.FindById(IdOf(LookIdText)) == look);
    CHECK(dictionary.FindById(IdOf(OtherIdText)) == NoActionName);
    CHECK(dictionary.FindById(Guid{}) == NoActionName);

    // 대소문자를 가리고 계층 뜻이 없다(부모 이름이 생기지 않는다).
    CHECK(dictionary.Find("gameplay.jump") == NoActionName);
    CHECK(dictionary.Find("Gameplay") == NoActionName);
    CHECK(dictionary.Find("Gameplay.Jump.Hold") == NoActionName);
    CHECK(dictionary.Find("") == NoActionName);

    // 옮겨도 같은 사전이다.
    ActionNameDictionary moved(Move(dictionary));
    CHECK(moved.Find("Gameplay.Jump") == jump);
    CHECK(moved.Name(jump) == "Gameplay.Jump");
}

// 8.2절: `actions` 생략·빈 원천은 빈 사전이다.
TEST(ActionNames_EmptySources) {
    SystemAllocator allocator;
    StringBuilder<256> report(allocator);
    ActionNameDictionary omitted(allocator);
    REQUIRE(TryBuildFromText(allocator, "{}", omitted, report));
    CHECK(omitted.Count() == 0);

    ActionNameDictionary empty(allocator);
    REQUIRE(TryBuildFromText(allocator, "{ actions: [] }", empty, report));
    CHECK(empty.Count() == 0);

    ActionNameDictionaryBuilder builder(allocator);
    ActionNameDictionary nothing(allocator);
    REQUIRE(builder.TryBuild(nothing, report));
    CHECK(nothing.Count() == 0);
    CHECK(report.View().IsEmpty());
}

// 8.3절: 같은 이름은 id가 같으면 합치고, 원천 순서가 달라도 번호가 같다(결정적).
TEST(ActionNames_MergeAndDeterministicNumbers) {
    SystemAllocator allocator;
    const StringView first = R"({ actions: [
  { name: "B.Action", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" },
  { name: "A.Action", id: "a1b2c3d4e5f60718293a4b5c6d7e8f90" },
] })";
    const StringView second = R"({ actions: [
  { name: "C.Action", id: "11111111222233334444555566667777" },
  { name: "B.Action", id: "6F1C0A3E-9B2D-4C58-A7E1-F0D2C3B4A596", comment: "same id, other form" },
] })";

    ActionNameDictionaryBuilder forward(allocator);
    REQUIRE(forward.TryAddText(first, "First.json5"));
    REQUIRE(forward.TryAddText(second, "Second.json5"));
    ActionNameDictionaryBuilder backward(allocator);
    REQUIRE(backward.TryAddText(second, "Second.json5"));
    REQUIRE(backward.TryAddText(first, "First.json5"));

    StringBuilder<256> report(allocator);
    ActionNameDictionary one(allocator);
    ActionNameDictionary two(allocator);
    REQUIRE(forward.TryBuild(one, report));
    REQUIRE(backward.TryBuild(two, report));
    CHECK(report.View().IsEmpty());
    REQUIRE(one.Count() == 3);
    REQUIRE(two.Count() == 3);
    for (ActionNameIndex index = 1; index <= one.Count(); ++index) {
        CHECK(one.Name(index) == two.Name(index));
        CHECK(one.IdOf(index) == two.IdOf(index));
    }

    CHECK(one.Find("A.Action") == 1);
    CHECK(one.Find("B.Action") == 2);
    CHECK(one.Find("C.Action") == 3);

    // TryBuild는 builder를 바꾸지 않는다(다시 빌드해도 같다).
    ActionNameDictionary again(allocator);
    REQUIRE(forward.TryBuild(again, report));
    CHECK(again.Count() == 3);
    CHECK(again.Find("B.Action") == 2);
}

// 8.2절: 원천 모양·이름 규칙·id 오류는 모두 모아 위치와 함께 알린다.
TEST(ActionNames_SourceErrorsAreCollected) {
    SystemAllocator allocator;
    const StringView text = R"({
  actions: [
    { name: "Bad..Name", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" },
    { name: "No.Id" },
    { id: "a1b2c3d4e5f60718293a4b5c6d7e8f90" },
    { name: 3, id: "11111111222233334444555566667777" },
    { name: "Id.Number", id: 7 },
    { name: "Id.Text", id: "not-a-guid" },
    { name: "Id.Zero", id: "00000000000000000000000000000000" },
    { name: "Comment.Number", id: "0b9e3c1d2a4f4e6b8c7d5f1e2d3c4b5a", comment: 1 },
    { name: "Extra.Key", id: "0b9e3c1d2a4f4e6b8c7d5f1e2d3c4b5b", label: "typo" },
    "not an object",
    { name: "Good.One", id: "0b9e3c1d2a4f4e6b8c7d5f1e2d3c4b5c" },
  ],
  tags: [],
})";
    ActionNameDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAddText(text, "Main.json5"));
    CHECK(builder.ErrorCount() == 11);

    ActionNameDictionary dictionary(allocator);
    StringBuilder<2048> report(allocator);
    const auto built = builder.TryBuild(dictionary, report);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::InvalidArgument);
    CHECK(dictionary.Count() == 0);
    CHECK(CountReportLines(report.View()) == 11);
    CHECK(ReportContains(report.View(), "Main.json5:3:13: action name 'Bad..Name' is invalid: "
                                        "name has an empty segment"));
    CHECK(ReportContains(
        report.View(), "Main.json5:4:5: an action entry has no 'id' (the action's effective id)"));
    CHECK(ReportContains(report.View(), "Main.json5:5:5: an action entry has no 'name'"));
    CHECK(ReportContains(report.View(), "Main.json5:6:13: 'name' must be a string"));
    CHECK(ReportContains(report.View(), "Main.json5:7:30: 'id' must be a GUID string"));
    CHECK(ReportContains(report.View(), "Main.json5:8:28: 'id' 'not-a-guid' is not a GUID"));
    CHECK(ReportContains(report.View(), "Main.json5:9:28: 'id' must not be the zero GUID"));
    CHECK(ReportContains(report.View(), "Main.json5:10:"));
    CHECK(ReportContains(report.View(), "'comment' must be a string"));
    CHECK(ReportContains(report.View(),
                         "unknown key 'label' in an action entry (expected 'name', 'id' or "
                         "'comment')"));
    CHECK(ReportContains(report.View(), "Main.json5:12:5: an 'actions' entry must be an object"));
    CHECK(
        ReportContains(report.View(), "Main.json5:15:9: unknown key 'tags' (expected 'actions')"));
}

// 8.2절: 문서 모양 오류(JSON5 문법·최상위·actions 종류).
TEST(ActionNames_DocumentShapeErrors) {
    SystemAllocator allocator;
    struct Case {
        StringView text;
        StringView expected;
    };
    const Case cases[] = {
        {"{ actions: [ ", "invalid JSON5: "},
        {"[]", "Main.json5:1:1: an action name source must be an object with an 'actions' array"},
        {"{ actions: {} }", "Main.json5:1:12: 'actions' must be an array"},
    };
    for (const Case& item : cases) {
        ActionNameDictionary dictionary(allocator);
        StringBuilder<512> report(allocator);
        const auto built = TryBuildFromText(allocator, item.text, dictionary, report);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        CHECK(CountReportLines(report.View()) == 1);
        if (!ReportContains(report.View(), item.expected)) {
            CHECK(report.View() == item.expected);
        }
    }
}

// 8.3절: 같은 이름 다른 id, 다른 이름 같은 id, 대소문자만 다른 이름은 두 위치와 함께 오류다.
// 실패하면 out은 그대로다.
TEST(ActionNames_ConflictsReportBothLocations) {
    SystemAllocator allocator;
    ActionNameDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAddText(R"({ actions: [
  { name: "Game.Jump", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" },
  { name: "Game.Fire", id: "a1b2c3d4e5f60718293a4b5c6d7e8f90" },
] })",
                               "A.json5"));
    REQUIRE(builder.TryAddText(R"({ actions: [
  { name: "Game.Jump", id: "11111111222233334444555566667777" },
  { name: "Game.Shoot", id: "a1b2c3d4e5f60718293a4b5c6d7e8f90" },
  { name: "game.fire", id: "0b9e3c1d2a4f4e6b8c7d5f1e2d3c4b5a" },
] })",
                               "B.json5"));
    CHECK(builder.ErrorCount() == 0);

    ActionNameDictionary dictionary(allocator);
    ActionNameDictionaryBuilder keeper(allocator);
    REQUIRE(keeper.TryAdd("Kept.Before", IdOf(OtherIdText), "Kept"));
    StringBuilder<256> keptReport(allocator);
    REQUIRE(keeper.TryBuild(dictionary, keptReport));
    REQUIRE(dictionary.Count() == 1);

    StringBuilder<2048> report(allocator);
    const auto built = builder.TryBuild(dictionary, report);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::InvalidArgument);
    CHECK(dictionary.Count() == 1);
    CHECK(dictionary.Find("Kept.Before") == 1);

    // 같은 이름 다른 id(B의 선언이 먼저 읽은 A의 선언과 다르다 — 합친 항목은 A의 id다).
    CHECK(ReportContains(report.View(), "B.json5:2:11: action 'Game.Jump' is declared with id "));
    CHECK(ReportContains(report.View(), " at A.json5:2:11"));
    CHECK(ReportContains(report.View(), "actions 'Game.Shoot' and 'Game.Fire' (at A.json5:3:11) "
                                        "have the same id"));
    CHECK(ReportContains(report.View(), "action 'game.fire' differs from action 'Game.Fire' (at "
                                        "A.json5:3:11) only in letter case"));
    CHECK(CountReportLines(report.View()) == 3);
}

// 8.2절: 코드 원천은 origin을 그대로 앞에 붙인다(이름 규칙·0 id).
TEST(ActionNames_CodeDeclarations) {
    SystemAllocator allocator;
    ActionNameDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAdd("Code.Jump", IdOf(JumpIdText), "GameModule"));
    REQUIRE(builder.TryAdd("Code.Jump", IdOf(JumpIdText), "OtherModule"));
    REQUIRE(builder.TryAdd("Code Bad", IdOf(LookIdText), "GameModule"));
    REQUIRE(builder.TryAdd("Code.Zero", Guid{}, "GameModule"));
    REQUIRE(builder.TryAdd("", Guid{}, "Empty"));
    CHECK(builder.ErrorCount() == 4);

    ActionNameDictionary dictionary(allocator);
    StringBuilder<1024> report(allocator);
    REQUIRE(!builder.TryBuild(dictionary, report));
    CHECK(CountReportLines(report.View()) == 4);
    CHECK(ReportContains(report.View(),
                         "GameModule: action name 'Code Bad' is invalid: name contains a "
                         "character other than A-Z, a-z, 0-9, '_' and '.'"));
    CHECK(ReportContains(report.View(),
                         "GameModule: action 'Code.Zero' has the zero GUID as its id"));
    CHECK(ReportContains(report.View(), "Empty: action name '' is invalid: name is empty"));
    CHECK(ReportContains(report.View(), "Empty: action '' has the zero GUID as its id"));

    ActionNameDictionaryBuilder good(allocator);
    REQUIRE(good.TryAdd("Code.Jump", IdOf(JumpIdText), "GameModule"));
    REQUIRE(good.TryAdd("Code.Jump", IdOf(JumpIdText), "OtherModule"));
    REQUIRE(good.TryBuild(dictionary, report));
    CHECK(dictionary.Count() == 1);
    CHECK(dictionary.IdOf(dictionary.Find("Code.Jump")) == IdOf(JumpIdText));
}

// 8.2절: 폴더 바로 아래 `*.json5`만 이름 순, 하위 폴더 제외, 없는 폴더는 빈 원천, 파일 경로가
// 오류 위치다.
TEST(ActionNames_DirectorySources) {
    SystemAllocator allocator;
    ActionScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(folder.Write(
        "B.json5",
        R"({ actions: [ { name: "Game.B", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" } ] })"));
    REQUIRE(folder.Write(
        "A.json5",
        R"({ actions: [ { name: "Game.A", id: "a1b2c3d4e5f60718293a4b5c6d7e8f90" } ] })"));
    REQUIRE(folder.Write("Notes.txt", "not an action source"));
    REQUIRE(folder.Write("Upper.JSON5", "{ broken"));
    REQUIRE(folder.MakeFolder("Nested.json5"));
    REQUIRE(folder.MakeFolder("Sub"));
    REQUIRE(folder.Write(
        "Sub/C.json5",
        R"({ actions: [ { name: "Game.C", id: "11111111222233334444555566667777" } ] })"));

    ActionNameDictionaryBuilder builder(allocator);
    uint32 files = 99;
    REQUIRE(builder.TryAddDirectory(platform::PhysicalFileSystem(), folder.View(), &files));
    CHECK(files == 2);
    CHECK(builder.ErrorCount() == 0);

    StringBuilder<192> missing(allocator);
    REQUIRE(missing.TryAppendFormat("{}/NoSuchFolder", folder.View()));
    REQUIRE(builder.TryAddDirectory(platform::PhysicalFileSystem(), missing.View(), &files));
    CHECK(files == 0);
    CHECK(builder.ErrorCount() == 0);

    ActionNameDictionary dictionary(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(builder.TryBuild(dictionary, report));
    CHECK(dictionary.Count() == 2);
    CHECK(dictionary.Find("Game.A") == 1);
    CHECK(dictionary.Find("Game.B") == 2);
    CHECK(dictionary.Find("Game.C") == NoActionName);

    REQUIRE(folder.Write(
        "Bad.json5",
        R"({ actions: [ { name: "A..B", id: "0b9e3c1d2a4f4e6b8c7d5f1e2d3c4b5a" } ] })"));
    ActionNameDictionaryBuilder broken(allocator);
    REQUIRE(broken.TryAddDirectory(platform::PhysicalFileSystem(), folder.View(), &files));
    CHECK(files == 3);
    CHECK(broken.ErrorCount() == 1);
    ActionNameDictionary rejected(allocator);
    StringBuilder<512> brokenReport(allocator);
    CHECK(!broken.TryBuild(rejected, brokenReport));
    StringBuilder<192> origin(allocator);
    REQUIRE(
        origin.TryAppendFormat("{}/Bad.json5:1:22: action name 'A..B' is invalid", folder.View()));
    CHECK(ReportContains(brokenReport.View(), origin.View()));
}

} // namespace action_name_dictionary_tests_file
