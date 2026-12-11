#include "TagsTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Tags/NativeTag.h>

using namespace rocks;
namespace native_tag_tests_file {

using namespace rocks::tags;
using namespace rocks::tags::tagstest;

// C++ 선언 태그 시험이다(Docs/Design/TagDictionary.ko.md 4절 — 등록·결합·늦은 등록).

ROCKS_DEFINE_TAG(NativeTestTagAlpha, "Test.NativeTags.Alpha");

TEST(Tags_NativeTagsBind) {
    SystemAllocator allocator;
    CHECK(NativeTestTagAlpha.Name() == "Test.NativeTags.Alpha");
    CHECK(!NativeTestTagAlpha.Module().IsEmpty());
    CHECK(!NativeTestTagAlpha.Id().IsValid());

    TagDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAddRegisteredNatives());
    REQUIRE(builder.TryAddText(R"({ tags: [ { name: "Test.NativeTags.Beta" } ] })", "Main.json5"));
    TagDictionary dictionary(allocator);
    StringBuilder<512> report(allocator);
    REQUIRE(builder.TryBuild(dictionary, report));
    const TagId alpha = dictionary.Find("Test.NativeTags.Alpha");
    REQUIRE(alpha.IsValid());
    CHECK(dictionary.IsExplicit(alpha));
    CHECK(dictionary.IdOf(alpha) == DeriveTagGuid("Test.NativeTags.Alpha"));

    CHECK(BindNativeTags(dictionary) == 0);
    CHECK(NativeTestTagAlpha.Id() == alpha);

    {
        // 결합 뒤 등록은 사전에 없다 — 0과 오류 로그.
        NativeTag late("Test.NativeTags.Late", "TagsTests");
        CHECK(!late.Id().IsValid());
    }

    // 다른 사전으로 푸는 것은 아무것도 하지 않는다.
    TagDictionary other(allocator);
    UnbindNativeTags(other);
    CHECK(NativeTestTagAlpha.Id() == alpha);
    UnbindNativeTags(dictionary);
    CHECK(!NativeTestTagAlpha.Id().IsValid());

    // C++ 선언 없이 빌드한 사전에 결합하면 없는 선언 수를 돌려준다.
    TagDictionary withoutNatives(allocator);
    REQUIRE(TryBuildFromText(allocator, R"({ tags: [ { name: "Test.NativeTags.Beta" } ] })",
                             withoutNatives, report));
    CHECK(BindNativeTags(withoutNatives) >= 1);
    CHECK(!NativeTestTagAlpha.Id().IsValid());
    UnbindNativeTags(withoutNatives);
}

} // namespace native_tag_tests_file
