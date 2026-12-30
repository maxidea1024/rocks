#include "TagsTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Tags/TagIdSet.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace tag_id_set_tests_file {

using namespace rocks::tags;
using namespace rocks::tags::tagstest;

// 실행 태그 집합 시험이다(Docs/Design/TagDictionary.ko.md 5절 — 부모 포함 판정·닫힘·집합 연산).

namespace {

constexpr StringView SetSource =
    R"({ tags: [ { name: "A.B.C" }, { name: "A.B.D" }, { name: "A.E" }, { name: "F" } ] })";

struct SetFixture {
    explicit SetFixture(Allocator& allocator) noexcept : dictionary(allocator) {
        StringBuilder<256> report(allocator);
        REQUIRE(TryBuildFromText(allocator, SetSource, dictionary, report));
        a = dictionary.Find("A");
        ab = dictionary.Find("A.B");
        abc = dictionary.Find("A.B.C");
        abd = dictionary.Find("A.B.D");
        ae = dictionary.Find("A.E");
        f = dictionary.Find("F");
    }

    TagDictionary dictionary;
    TagId a;
    TagId ab;
    TagId abc;
    TagId abd;
    TagId ae;
    TagId f;
};

bool SameTags(Span<const TagId> actual, Span<const TagId> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (!(actual[index] == expected[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(Tags_SetAddHasRemove) {
    SystemAllocator allocator;
    SetFixture fixture(allocator);
    TagIdSet set(fixture.dictionary, allocator);
    CHECK(set.IsEmpty());
    CHECK(!set.Has(fixture.a));

    auto added = set.TryAdd(fixture.abc);
    REQUIRE(added);
    CHECK(added.Value());
    added = set.TryAdd(fixture.abc);
    REQUIRE(added);
    CHECK(!added.Value());
    CHECK(set.Count() == 1);
    CHECK(set.Has(fixture.a));
    CHECK(set.Has(fixture.ab));
    CHECK(set.Has(fixture.abc));
    CHECK(!set.Has(fixture.abd));
    CHECK(!set.Has(fixture.ae));
    CHECK(!set.Has(fixture.f));
    CHECK(!set.Has(TagId{}));
    CHECK(set.HasExact(fixture.abc));
    CHECK(!set.HasExact(fixture.ab));
    CHECK(!set.HasExact(TagId{}));
    const TagId abcClosure[] = {fixture.a, fixture.ab, fixture.abc};
    CHECK(SameTags(set.TagsWithParents(), Span<const TagId>(abcClosure)));

    REQUIRE(set.TryAdd(fixture.abd));
    const TagId bothClosure[] = {fixture.a, fixture.ab, fixture.abc, fixture.abd};
    CHECK(SameTags(set.TagsWithParents(), Span<const TagId>(bothClosure)));

    CHECK(set.Remove(fixture.abc));
    CHECK(!set.Remove(fixture.abc));
    CHECK(set.Has(fixture.ab));
    CHECK(!set.Has(fixture.abc));
    const TagId abdClosure[] = {fixture.a, fixture.ab, fixture.abd};
    CHECK(SameTags(set.TagsWithParents(), Span<const TagId>(abdClosure)));
    CHECK(set.Remove(fixture.abd));
    CHECK(set.IsEmpty());
    CHECK(set.TagsWithParents().IsEmpty());

    // 명시한 부모는 하위를 빼도 남는다.
    REQUIRE(set.TryAdd(fixture.ab));
    REQUIRE(set.TryAdd(fixture.abc));
    REQUIRE(set.TryAdd(fixture.f));
    CHECK(set.Remove(fixture.abc));
    const TagId parentClosure[] = {fixture.a, fixture.ab, fixture.f};
    CHECK(SameTags(set.TagsWithParents(), Span<const TagId>(parentClosure)));
    const TagId parentTags[] = {fixture.ab, fixture.f};
    CHECK(SameTags(set.Tags(), Span<const TagId>(parentTags)));

    TagIdSet moved = Move(set);
    CHECK(moved.HasExact(fixture.f));
    CHECK(&moved.Dictionary() == &fixture.dictionary);
    moved.Clear();
    CHECK(moved.IsEmpty());
    CHECK(moved.TagsWithParents().IsEmpty());
}

TEST(Tags_SetAnyAll) {
    SystemAllocator allocator;
    SetFixture fixture(allocator);
    TagIdSet state(fixture.dictionary, allocator);
    REQUIRE(state.TryAdd(fixture.abc));
    REQUIRE(state.TryAdd(fixture.f));

    TagIdSet parent(fixture.dictionary, allocator);
    REQUIRE(parent.TryAdd(fixture.ab));
    CHECK(state.HasAny(parent));
    CHECK(!state.HasAnyExact(parent));
    CHECK(state.HasAll(parent));
    CHECK(!state.HasAllExact(parent));

    TagIdSet mixed(fixture.dictionary, allocator);
    REQUIRE(mixed.TryAdd(fixture.ab));
    REQUIRE(mixed.TryAdd(fixture.f));
    CHECK(state.HasAll(mixed));
    CHECK(!state.HasAllExact(mixed));
    CHECK(state.HasAnyExact(mixed));
    REQUIRE(mixed.TryAdd(fixture.ae));
    CHECK(!state.HasAll(mixed));
    CHECK(state.HasAny(mixed));

    TagIdSet other(fixture.dictionary, allocator);
    REQUIRE(other.TryAdd(fixture.ae));
    CHECK(!state.HasAny(other));
    CHECK(!state.HasAll(other));

    // 빈 상대: HasAny는 false, HasAll은 true(UE와 같다).
    TagIdSet empty(fixture.dictionary, allocator);
    CHECK(!state.HasAny(empty));
    CHECK(state.HasAll(empty));
    CHECK(!state.HasAnyExact(empty));
    CHECK(state.HasAllExact(empty));
    CHECK(!empty.HasAny(state));
    CHECK(!empty.HasAll(state));
}

TEST(Tags_SetCopyReplacesTheOldTags) {
    SystemAllocator system;
    SetFixture fixture(system);
    TagIdSet source(fixture.dictionary, system);
    REQUIRE(source.TryAdd(fixture.abc));
    REQUIRE(source.TryAdd(fixture.ae));

    test::NFailAllocator failing(system);
    TagIdSet copy(fixture.dictionary, failing);
    REQUIRE(copy.TryAdd(fixture.f));
    bool copied = false;
    for (uint64 attempt = 1; !copied; ++attempt) {
        failing.FailOnAttempt(attempt);
        copied = copy.TryCopyFrom(source).IsOk();
        failing.DisableFailure();
        // 실패하면 앞의 집합이 그대로다.
        CHECK(copy.Has(fixture.f) != copied);
        CHECK(copy.Has(fixture.ae) == copied);
        CHECK(copied == (attempt > 2));
    }

    CHECK(SameTags(copy.TagsWithParents(), source.TagsWithParents()));
    // 베낀 뒤에는 서로 남남이다.
    CHECK(source.Remove(fixture.abc));
    CHECK(copy.Has(fixture.abc));
    CHECK(copy.Has(fixture.ab));

    const TagIdSet empty(fixture.dictionary, system);
    REQUIRE(copy.TryCopyFrom(empty));
    CHECK(copy.IsEmpty());
    CHECK(copy.TagsWithParents().IsEmpty());
}

TEST(Tags_SetAllocationFailureLeavesSetUnchanged) {
    SystemAllocator system;
    SetFixture fixture(system);
    bool succeeded = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 64 && !succeeded; ++attempt) {
        test::NFailAllocator failing(system);
        TagIdSet set(fixture.dictionary, failing);
        REQUIRE(set.TryAdd(fixture.f));
        failing.FailOnAttempt(attempt);
        const auto added = set.TryAdd(fixture.abc);
        if (!added) {
            ++failures;
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            const TagId unchanged[] = {fixture.f};
            CHECK(SameTags(set.Tags(), Span<const TagId>(unchanged)));
            CHECK(SameTags(set.TagsWithParents(), Span<const TagId>(unchanged)));
            continue;
        }

        CHECK(set.Has(fixture.ab));
        succeeded = true;
    }

    CHECK(succeeded);
    CHECK(failures >= 1);
}

} // namespace tag_id_set_tests_file
