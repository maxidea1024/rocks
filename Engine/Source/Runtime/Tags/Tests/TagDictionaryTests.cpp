#include "TagsTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace tag_dictionary_tests_file {

using namespace rocks::tags;
using namespace rocks::tags::tagstest;

// 계층 태그 사전 시험이다(Docs/Design/TagDictionary.ko.md TD1 — 이름 규칙·계층·id 유도·충돌·
// redirect·결정적 번호).

namespace {

constexpr StringView HierarchySource = R"json5({
  // 자동 부모: Character, Character.Enemy
  tags: [
    { name: "Character.Enemy.Boss", comment: "Final boss" },
    { name: "Character.Player" },
    { name: "CharacterX" },
    { name: "Character0" },
    { name: "Damage" },
  ],
})json5";

constexpr StringView FireIdText = "6f1c0a3e-9b2d-4c58-a7e1-f0d2c3b4a596";

TagDictionary BuildOrFail(Allocator& allocator, StringView text) noexcept {
    TagDictionary dictionary(allocator);
    StringBuilder<512> report(allocator);
    const auto built = TryBuildFromText(allocator, text, dictionary, report);
    CHECK(built);
    CHECK(report.IsEmpty());
    return dictionary;
}

// 실패해야 하는 원천이다. out이 바뀌지 않았는지와 report에 needle이 있는지 본다.
void ExpectBuildFailure(Allocator& allocator, StringView text, StringView needle) noexcept {
    TagDictionary dictionary(allocator);
    StringBuilder<1024> report(allocator);
    const auto built = TryBuildFromText(allocator, text, dictionary, report);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::InvalidArgument);
    CHECK(dictionary.Count() == 0);
    CHECK(ReportContains(report.View(), needle));
}

} // namespace

TEST(Tags_NameRules) {
    SystemAllocator allocator;
    CHECK(IsValidTagName("A"));
    CHECK(IsValidTagName("Character.Enemy_2.Boss"));
    CHECK(IsValidTagName("_._9"));

    const char* reason = "unchanged";
    CHECK(IsValidTagName("A", &reason));
    CHECK(reason == nullptr);
    CHECK(!IsValidTagName("", &reason));
    CHECK(StringView(reason) == "name is empty");
    CHECK(!IsValidTagName(".A", &reason));
    CHECK(StringView(reason) == "name has an empty segment");
    CHECK(!IsValidTagName("A.", &reason));
    CHECK(StringView(reason) == "name has an empty segment");
    CHECK(!IsValidTagName("A..B"));
    CHECK(!IsValidTagName("A-B", &reason));
    CHECK(StringView(reason) == "name contains a character other than A-Z, a-z, 0-9, '_' and '.'");
    CHECK(!IsValidTagName("A B"));
    CHECK(!IsValidTagName("A/B"));
    CHECK(!IsValidTagName("\xEA\xB0\x80"));

    char longName[MaxTagNameBytes + 1];
    for (char& character : longName) {
        character = 'a';
    }

    CHECK(IsValidTagName(StringView(longName, MaxTagNameBytes)));
    CHECK(!IsValidTagName(StringView(longName, MaxTagNameBytes + 1), &reason));
    CHECK(StringView(reason) == "name is longer than 256 bytes");

    StringBuilder<128> deep(allocator);
    CHECK(deep.TryAppend("a"));
    for (uint32 depth = 1; depth < MaxTagDepth; ++depth) {
        CHECK(deep.TryAppend(".a"));
    }

    CHECK(IsValidTagName(deep.View()));
    CHECK(deep.TryAppend(".a"));
    CHECK(!IsValidTagName(deep.View(), &reason));
    CHECK(StringView(reason) == "name has more than 16 segments");
}

TEST(Tags_DerivedGuidGolden) {
    // 저장 데이터가 이 값에 기댄다 — 바뀌면 모든 유도 id가 깨진다(3절).
    const Guid a = DeriveTagGuid("A");
    CHECK(a.high == 0x65d372a2aa564964ull);
    CHECK(a.low == 0x23fdf2655e457b1cull);
    const Guid boss = DeriveTagGuid("Character.Enemy.Boss");
    CHECK(boss.high == 0xe8d8fb61eaba7992ull);
    CHECK(boss.low == 0xeb0910e7255cdb84ull);
    CHECK(DeriveTagGuid("a") != a);
    CHECK(DeriveTagGuid("A") == a);
}

TEST(Tags_BuildHierarchyAndNumbering) {
    SystemAllocator allocator;
    const TagDictionary dictionary = BuildOrFail(allocator, HierarchySource);

    // 이름 순 번호: Character, Character.Enemy, Character.Enemy.Boss, Character.Player, Character0,
    // CharacterX, Damage ('.'이 마디 글자보다 작다).
    REQUIRE(dictionary.Count() == 7);
    const StringView expected[] = {
        "Character",  "Character.Enemy", "Character.Enemy.Boss", "Character.Player", "Character0",
        "CharacterX", "Damage"};
    for (uint32 index = 0; index < 7; ++index) {
        CHECK(dictionary.Name(TagId{index + 1}) == expected[index]);
        CHECK(dictionary.Find(expected[index]) == TagId{index + 1});
    }

    const TagId character = dictionary.Find("Character");
    const TagId enemy = dictionary.Find("Character.Enemy");
    const TagId boss = dictionary.Find("Character.Enemy.Boss");
    const TagId player = dictionary.Find("Character.Player");
    const TagId characterZero = dictionary.Find("Character0");
    const TagId characterX = dictionary.Find("CharacterX");
    const TagId damage = dictionary.Find("Damage");

    CHECK(dictionary.Parent(boss) == enemy);
    CHECK(dictionary.Parent(enemy) == character);
    CHECK(dictionary.Parent(character) == TagId{});
    CHECK(dictionary.Parent(characterX) == TagId{});
    CHECK(dictionary.Depth(boss) == 3);
    CHECK(dictionary.Depth(character) == 1);
    CHECK(!dictionary.IsExplicit(character));
    CHECK(!dictionary.IsExplicit(enemy));
    CHECK(dictionary.IsExplicit(boss));
    CHECK(dictionary.IsExplicit(player));

    CHECK(dictionary.Matches(boss, character));
    CHECK(dictionary.Matches(boss, enemy));
    CHECK(dictionary.Matches(boss, boss));
    CHECK(dictionary.Matches(player, character));
    CHECK(!dictionary.Matches(enemy, boss));
    CHECK(!dictionary.Matches(player, enemy));
    CHECK(!dictionary.Matches(characterX, character));
    CHECK(!dictionary.Matches(characterZero, character));
    CHECK(!dictionary.Matches(damage, character));
    CHECK(!dictionary.Matches(character, damage));
    CHECK(!dictionary.Matches(TagId{}, character));
    CHECK(!dictionary.Matches(boss, TagId{}));
    CHECK(TagDictionary::MatchesExact(boss, boss));
    CHECK(!TagDictionary::MatchesExact(boss, enemy));
    CHECK(!TagDictionary::MatchesExact(TagId{}, TagId{}));

    CHECK(dictionary.Find("Missing") == TagId{});
    CHECK(dictionary.Find("character") == TagId{});
    CHECK(dictionary.Find("") == TagId{});

    CHECK(dictionary.IdOf(character) == DeriveTagGuid("Character"));
    CHECK(dictionary.IdOf(boss) == DeriveTagGuid("Character.Enemy.Boss"));
    CHECK(dictionary.FindById(dictionary.IdOf(boss)) == boss);
    CHECK(dictionary.FindById(dictionary.IdOf(character)) == character);
    CHECK(dictionary.FindById(Guid{}) == TagId{});
    CHECK(dictionary.FindById(Guid{1, 2}) == TagId{});
    CHECK(dictionary.RedirectCount() == 0);

#if ROCKS_WITH_EDITOR_DATA
    CHECK(dictionary.Comment(boss) == "Final boss");
    CHECK(dictionary.Comment(character).IsEmpty());
#endif

    StringBuilder<64> described(allocator);
    CHECK(dictionary.Describe(boss, described));
    CHECK(described.View() == "Character.Enemy.Boss");
    described.Clear();
    CHECK(dictionary.Describe(TagId{}, described));
    CHECK(described.View() == "<no tag>");
    described.Clear();
    CHECK(dictionary.Describe(TagId{99}, described));
    CHECK(described.View() == "<unknown tag #99>");
    CHECK(!dictionary.Contains(TagId{8}));
    CHECK(dictionary.Contains(TagId{7}));
}

TEST(Tags_ExplicitIdsMergeAcrossSources) {
    SystemAllocator allocator;
    TagDictionaryBuilder builder(allocator);
    CHECK(builder.TryAddText(
        R"({ tags: [ { name: "Damage.Fire", id: "6f1c0a3e-9b2d-4c58-a7e1-f0d2c3b4a596" } ] })",
        "A.json5"));
    // 32자 표기도 같은 id다. id 없는 선언·C++ 선언은 적은 id를 따른다.
    CHECK(builder.TryAddText(
        R"({ tags: [ { name: "Damage.Fire", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" } ] })",
        "B.json5"));
    CHECK(builder.TryAddText(R"({ tags: [ { name: "Damage.Fire", comment: "Burning" } ] })",
                             "C.json5"));
    CHECK(builder.TryAddNative("Damage.Fire", "C++ tag in module 'Test'"));
    CHECK(builder.ErrorCount() == 0);

    TagDictionary dictionary(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(builder.TryBuild(dictionary, report));
    CHECK(dictionary.Count() == 2);
    const TagId fire = dictionary.Find("Damage.Fire");
    const auto fireId = TryParseGuid(FireIdText);
    REQUIRE(fireId);
    CHECK(dictionary.IdOf(fire) == fireId.Value());
    CHECK(dictionary.FindById(fireId.Value()) == fire);
    CHECK(dictionary.FindById(DeriveTagGuid("Damage.Fire")) == TagId{});
    CHECK(dictionary.IsExplicit(fire));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(dictionary.Comment(fire) == "Burning");
#endif

    // 빈 원천·빈 배열은 태그 없이 성공한다.
    TagDictionary empty = BuildOrFail(allocator, "{ tags: [], redirects: [] }");
    CHECK(empty.Count() == 0);
    TagDictionary bare = BuildOrFail(allocator, "{}");
    CHECK(bare.Count() == 0);
}

TEST(Tags_SourceErrorsAreCollected) {
    SystemAllocator allocator;
    constexpr StringView source = R"json5({
  tags: [
    { name: "Bad..Name" },
    { name: "Ok.One", extra: 1 },
    { id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" },
    { name: 5 },
    { name: "Ok.Two", id: "not-a-guid" },
    { name: "Ok.Three", id: "00000000000000000000000000000000" },
    { name: "Ok.Four", comment: 3 },
    "Ok.Five",
    { name: "Ok.Six", id: 7 },
  ],
  redirects: [ { from: "Old" }, { from: "Old.Name", to: "New..Name" }, { from: "A", to: "B", via: "C" }, 3 ],
  other: true,
})json5";
    TagDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAddText(source, "Main.json5"));
    CHECK(builder.ErrorCount() == 14);

    TagDictionary dictionary(allocator);
    StringBuilder<2048> report(allocator);
    const auto built = builder.TryBuild(dictionary, report);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::InvalidArgument);
    CHECK(dictionary.Count() == 0);
    CHECK(CountReportLines(report.View()) == 14);
    CHECK(ReportContains(
        report.View(),
        "Main.json5:3:13: tag name 'Bad..Name' is invalid: name has an empty segment"));
    CHECK(ReportContains(report.View(), "Main.json5:4:30: unknown key 'extra' in a tag entry"));
    CHECK(ReportContains(report.View(), "Main.json5:5:5: a tag entry has no 'name'"));
    CHECK(ReportContains(report.View(), "'name' must be a string"));
    CHECK(ReportContains(report.View(), "'id' 'not-a-guid' is not a GUID"));
    CHECK(ReportContains(report.View(), "'id' must not be the zero GUID"));
    CHECK(ReportContains(report.View(), "'comment' must be a string"));
    CHECK(ReportContains(report.View(), "a 'tags' entry must be an object"));
    CHECK(ReportContains(report.View(), "'id' must be a GUID string"));
    CHECK(ReportContains(report.View(), "a redirect has no 'to'"));
    CHECK(ReportContains(report.View(), "tag name 'New..Name' is invalid"));
    CHECK(ReportContains(report.View(), "unknown key 'via' in a redirect"));
    CHECK(ReportContains(report.View(), "a 'redirects' entry must be an object"));
    CHECK(ReportContains(report.View(), "unknown key 'other' (expected 'tags' or 'redirects')"));

    // 같은 builder로 다시 빌드해도 같은 결과다(TryBuild는 builder를 바꾸지 않는다).
    StringBuilder<2048> again(allocator);
    CHECK(!builder.TryBuild(dictionary, again));
    CHECK(again.View() == report.View());

    ExpectBuildFailure(allocator, "{ tags: [ }", "Main.json5:1:11: invalid JSON5:");
    ExpectBuildFailure(allocator, "[1]", "a tag source must be an object");
    ExpectBuildFailure(allocator, "{ tags: {} }", "'tags' must be an array");
    ExpectBuildFailure(allocator, "{ redirects: 1 }", "'redirects' must be an array");

    TagDictionaryBuilder native(allocator);
    CHECK(native.TryAddNative("Bad..", "C++ tag in module 'Test'"));
    CHECK(native.ErrorCount() == 1);
    StringBuilder<256> nativeReport(allocator);
    CHECK(!native.TryBuild(dictionary, nativeReport));
    CHECK(nativeReport.View() ==
          "C++ tag in module 'Test': tag name 'Bad..' is invalid: name has an empty segment\n");
}

TEST(Tags_ConflictsFailTheBuild) {
    SystemAllocator allocator;
    // 같은 이름, 다른 id.
    ExpectBuildFailure(allocator,
                       R"({ tags: [ { name: "A", id: "11111111111111111111111111111111" },
                                   { name: "A", id: "22222222222222222222222222222222" } ] })",
                       "tag 'A' is declared with id");
    // 다른 이름, 같은 id.
    ExpectBuildFailure(allocator,
                       R"({ tags: [ { name: "A", id: "11111111111111111111111111111111" },
                                   { name: "B", id: "11111111111111111111111111111111" } ] })",
                       "have the same id");
    // 적은 id가 자동 부모의 유도 id와 겹친다(이름을 바꿨는데 옛 이름이 아직 부모로 남은 경우).
    StringBuilder<256> renamed(allocator);
    CHECK(renamed.TryAppendFormat(
        R"({{ tags: [ {{ name: "New", id: "{}" }}, {{ name: "Old.Child" }} ] }})",
        DeriveTagGuid("Old")));
    ExpectBuildFailure(allocator, renamed.View(), "tags 'Old' and 'New'");
    // 대소문자만 다른 이름(자동 부모끼리도).
    ExpectBuildFailure(allocator,
                       R"({ tags: [ { name: "Status.Stun" }, { name: "status.Slow" } ] })",
                       "tag 'status' differs from tag 'Status'");
    ExpectBuildFailure(allocator,
                       R"({ tags: [ { name: "Damage.Fire" }, { name: "Damage.FIRE" } ] })",
                       "only in letter case");
}

TEST(Tags_Redirects) {
    SystemAllocator allocator;
    TagDictionaryBuilder builder(allocator);
    CHECK(builder.TryAddText(R"({ tags: [ { name: "Damage.Fire" } ],
        redirects: [ { from: "Damage.Burn", to: "Damage.Scorch" }, { from: "Damage.Scorch", to: "Damage.Fire" } ] })",
                             "A.json5"));
    // 같은 redirect를 다른 원천이 또 적으면 하나로 합친다.
    CHECK(builder.TryAddText(R"({ redirects: [ { from: "Damage.Burn", to: "Damage.Scorch" } ] })",
                             "B.json5"));
    TagDictionary dictionary(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(builder.TryBuild(dictionary, report));
    const TagId fire = dictionary.Find("Damage.Fire");
    REQUIRE(fire.IsValid());
    CHECK(dictionary.Find("Damage.Burn") == fire);
    CHECK(dictionary.Find("Damage.Scorch") == fire);
    CHECK(dictionary.RedirectCount() == 2);
    CHECK(dictionary.Count() == 2);
    // 열거는 옛 이름 byte 순이고 대상은 사슬을 푼 최종 태그다.
    CHECK(dictionary.RedirectAt(0).from == "Damage.Burn");
    CHECK(dictionary.RedirectAt(0).to == fire);
    CHECK(dictionary.RedirectAt(1).from == "Damage.Scorch");
    CHECK(dictionary.RedirectAt(1).to == fire);

    ExpectBuildFailure(allocator, R"({ redirects: [ { from: "A", to: "B" } ] })",
                       "redirect target 'B' (from 'A') is not a tag");
    ExpectBuildFailure(allocator,
                       R"({ redirects: [ { from: "A", to: "B" }, { from: "B", to: "A" } ] })",
                       "redirects starting at 'A' form a cycle");
    ExpectBuildFailure(allocator,
                       R"({ tags: [ { name: "A.B" } ], redirects: [ { from: "A", to: "A.B" } ] })",
                       "redirect source 'A' is still a tag");
    ExpectBuildFailure(allocator,
                       R"({ tags: [ { name: "A" }, { name: "B" } ],
                            redirects: [ { from: "X", to: "A" }, { from: "X", to: "B" } ] })",
                       "'X' is redirected to 'B' here and to 'A' at Main.json5:2:50");
}

TEST(Tags_DeterministicAcrossSourceOrder) {
    SystemAllocator allocator;
    constexpr StringView first = R"({ tags: [ { name: "Zeta.One" }, { name: "Alpha" } ] })";
    constexpr StringView second =
        R"({ tags: [ { name: "Mid.Two" } ], redirects: [ { from: "Old", to: "Alpha" } ] })";

    TagDictionaryBuilder forward(allocator);
    CHECK(forward.TryAddText(first, "1.json5"));
    CHECK(forward.TryAddText(second, "2.json5"));
    TagDictionaryBuilder backward(allocator);
    CHECK(backward.TryAddText(second, "2.json5"));
    CHECK(backward.TryAddText(first, "1.json5"));

    TagDictionary left(allocator);
    TagDictionary right(allocator);
    StringBuilder<128> report(allocator);
    REQUIRE(forward.TryBuild(left, report));
    REQUIRE(backward.TryBuild(right, report));
    REQUIRE(left.Count() == right.Count());
    for (uint32 value = 1; value <= left.Count(); ++value) {
        CHECK(left.Name(TagId{value}) == right.Name(TagId{value}));
        CHECK(left.IdOf(TagId{value}) == right.IdOf(TagId{value}));
    }

    CHECK(left.Hash() == right.Hash());

    TagDictionaryBuilder extra(allocator);
    CHECK(extra.TryAddText(first, "1.json5"));
    CHECK(extra.TryAddText(second, "2.json5"));
    CHECK(extra.TryAddText(R"({ tags: [ { name: "Beta" } ] })", "3.json5"));
    TagDictionary larger(allocator);
    REQUIRE(extra.TryBuild(larger, report));
    CHECK(!(larger.Hash() == left.Hash()));

    // 빌드한 빈 사전도 정해진 해시를 갖는다.
    TagDictionaryBuilder none(allocator);
    TagDictionary empty(allocator);
    REQUIRE(none.TryBuild(empty, report));
    CHECK(!(empty.Hash() == ContentHash{}));
    CHECK(report.IsEmpty());
}

TEST(Tags_BuildAllocationFailures) {
    SystemAllocator system;
    bool succeeded = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < 100000 && !succeeded; ++attempt) {
        test::NFailAllocator failing(system);
        failing.FailOnAttempt(attempt);
        TagDictionaryBuilder builder(failing);
        auto added = builder.TryAddText(HierarchySource, "Main.json5");
        if (!added) {
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            ++failures;
            continue;
        }

        added =
            builder.TryAddText(R"({ redirects: [ { from: "Old", to: "Damage" } ] })", "B.json5");
        if (!added) {
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            ++failures;
            continue;
        }

        TagDictionary dictionary(system);
        StringBuilder<64> report(system);
        const auto built = builder.TryBuild(dictionary, report);
        if (!built) {
            CHECK(built.Error() == ErrorCode::OutOfMemory);
            CHECK(dictionary.Count() == 0);
            CHECK(report.IsEmpty());
            ++failures;
            continue;
        }

        CHECK(dictionary.Count() == 7);
        CHECK(dictionary.Find("Old") == dictionary.Find("Damage"));
        succeeded = true;
    }

    CHECK(succeeded);
    CHECK(failures > 10);
}

} // namespace tag_dictionary_tests_file
