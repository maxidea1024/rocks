#include "TagsTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <Tags/Tag.generated.h>
#include <Tags/TagValues.h>
#include <Tags/Tags.module.generated.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace tag_values_tests_file {

using namespace rocks::tags;
using namespace rocks::tags::tagstest;

// 저장 값 Tag·TagSet과 실행 값 사이 변환 시험이다(Docs/Design/TagDictionary.ko.md 6절 — 모르는 id는
// 실행 값에서만 빠진다, 이름을 바꿔도 적은 옛 id로 같은 태그를 찾는다).

namespace {

constexpr StringView ValueSource =
    R"({ tags: [ { name: "Status.Stunned" }, { name: "Status.Slowed" }, { name: "Team.Red" } ] })";

} // namespace

TEST(Tags_ValuesResolveAndConvert) {
    SystemAllocator allocator;
    TagDictionary dictionary(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(TryBuildFromText(allocator, ValueSource, dictionary, report));
    const TagId stunned = dictionary.Find("Status.Stunned");
    const TagId slowed = dictionary.Find("Status.Slowed");
    const TagId status = dictionary.Find("Status");
    const TagId red = dictionary.Find("Team.Red");

    const Tag stunnedValue = FromTagId(dictionary, stunned);
    CHECK(stunnedValue.id == DeriveTagGuid("Status.Stunned"));
    CHECK(Resolve(dictionary, stunnedValue) == stunned);
    CHECK(FromTagId(dictionary, TagId{}) == Tag{});
    CHECK(Resolve(dictionary, Tag{}) == TagId{});
    CHECK(Resolve(dictionary, Tag{Guid{7, 7}}) == TagId{});

    TagSet stored(allocator);
    REQUIRE(stored.tags.TryPushBack(FromTagId(dictionary, red)));
    REQUIRE(stored.tags.TryPushBack(Tag{Guid{7, 7}}));
    REQUIRE(stored.tags.TryPushBack(stunnedValue));
    REQUIRE(stored.tags.TryPushBack(stunnedValue));
    REQUIRE(stored.tags.TryPushBack(Tag{}));

    TagIdSet live(dictionary, allocator);
    REQUIRE(live.TryAdd(slowed));
    const auto unknown = TryToTagIdSet(dictionary, stored, live);
    REQUIRE(unknown);
    CHECK(unknown.Value() == 2);
    CHECK(live.Count() == 2);
    CHECK(live.HasExact(stunned));
    CHECK(live.HasExact(red));
    CHECK(!live.HasExact(slowed));
    CHECK(live.Has(status));
    // 모르는 id는 저장 값에 그대로 남는다.
    CHECK(stored.tags.Size() == 5);

    CHECK(HasTag(dictionary, stored, status));
    CHECK(HasTag(dictionary, stored, stunned));
    CHECK(!HasTag(dictionary, stored, slowed));
    CHECK(!HasTag(dictionary, stored, TagId{}));

    TagSet written(allocator);
    REQUIRE(written.tags.TryPushBack(Tag{Guid{1, 1}}));
    REQUIRE(TryFromTagIdSet(live, written));
    REQUIRE(written.tags.Size() == 2);
    // 번호 순(이름 순): Status.Stunned < Team.Red.
    CHECK(written.tags[0] == stunnedValue);
    CHECK(written.tags[1] == FromTagId(dictionary, red));
}

TEST(Tags_ValuesSurviveRenameWithOldId) {
    SystemAllocator allocator;
    TagDictionary before(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(
        TryBuildFromText(allocator, R"({ tags: [ { name: "Damage.Burn" } ] })", before, report));
    const Tag saved = FromTagId(before, before.Find("Damage.Burn"));

    // 이름을 바꾸며 옛 이름의 유도 id를 새 항목에 적었다.
    StringBuilder<256> renamed(allocator);
    REQUIRE(renamed.TryAppendFormat(R"({{ tags: [ {{ name: "Damage.Fire", id: "{}" }} ],
        redirects: [ {{ from: "Damage.Burn", to: "Damage.Fire" }} ] }})",
                                    DeriveTagGuid("Damage.Burn")));
    TagDictionary after(allocator);
    REQUIRE(TryBuildFromText(allocator, renamed.View(), after, report));
    CHECK(Resolve(after, saved) == after.Find("Damage.Fire"));
    CHECK(after.Find("Damage.Burn") == after.Find("Damage.Fire"));
}

TEST(Tags_ValuesAllocationFailure) {
    SystemAllocator system;
    TagDictionary dictionary(system);
    StringBuilder<256> report(system);
    REQUIRE(TryBuildFromText(system, ValueSource, dictionary, report));
    TagSet stored(system);
    REQUIRE(stored.tags.TryPushBack(FromTagId(dictionary, dictionary.Find("Team.Red"))));

    test::NFailAllocator failing(system);
    TagIdSet live(dictionary, failing);
    failing.FailOnAttempt(1);
    const auto converted = TryToTagIdSet(dictionary, stored, live);
    REQUIRE(!converted);
    CHECK(converted.Error() == ErrorCode::OutOfMemory);
    CHECK(live.IsEmpty());

    TagSet out(failing);
    REQUIRE(live.TryAdd(dictionary.Find("Team.Red")));
    failing.FailOnAttempt(1);
    const auto written = TryFromTagIdSet(live, out);
    REQUIRE(!written);
    CHECK(written.Error() == ErrorCode::OutOfMemory);
}

// 스키마: Tag는 Atomic struct(필드 id 하나), TagSet은 Tag 배열 하나다. 모듈 등록이 된다.
TEST(Tags_ReflectionSchemaShape) {
    const TypeSchema& tag = TypeOf<Tag>();
    const TypeSchema& tagSet = TypeOf<TagSet>();
    REQUIRE(tag.fields.Size() == 1);
    CHECK(StringView(tag.fields[0].name.Data(), tag.fields[0].name.Size()) == "id");
    CHECK((tag.flags & static_cast<uint32>(TypeFlags::Atomic)) != 0);
    REQUIRE(tagSet.fields.Size() == 1);
    CHECK(StringView(tagSet.fields[0].name.Data(), tagSet.fields[0].name.Size()) == "tags");
    CHECK((tagSet.flags & static_cast<uint32>(TypeFlags::Atomic)) == 0);

    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::Tags::RegisterModuleTypes(registration));
    CHECK(registration.Unregister());
    CHECK(types.Shutdown());
}

} // namespace tag_values_tests_file
