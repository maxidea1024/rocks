#include "TagsTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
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

    const NativeTagBindReport bound = BindNativeTags(dictionary);
    CHECK(bound.bound);
    CHECK(bound.missing == 0);
    CHECK(bound.mismatched == 0);
    CHECK(NativeTestTagAlpha.Id() == alpha);
    CHECK(IsNativeTagsBound(dictionary));

    {
        // 결합 뒤 등록은 사전에 없다 — 0과 오류 로그.
        NativeTag late("Test.NativeTags.Late", "TagsTests");
        CHECK(!late.Id().IsValid());
    }

    // 다른 사전으로 푸는 것은 아무것도 하지 않는다.
    TagDictionary other(allocator);
    UnbindNativeTags(other);
    CHECK(!IsNativeTagsBound(other));
    CHECK(NativeTestTagAlpha.Id() == alpha);
    UnbindNativeTags(dictionary);
    CHECK(!IsNativeTagsBound(dictionary));
    CHECK(!NativeTestTagAlpha.Id().IsValid());

    // C++ 선언 없이 빌드한 사전에 결합하면 없는 선언 수를 돌려준다.
    TagDictionary withoutNatives(allocator);
    REQUIRE(TryBuildFromText(allocator, R"({ tags: [ { name: "Test.NativeTags.Beta" } ] })",
                             withoutNatives, report));
    const NativeTagBindReport partial = BindNativeTags(withoutNatives);
    CHECK(partial.bound);
    CHECK(partial.missing >= 1);
    CHECK(!NativeTestTagAlpha.Id().IsValid());
    UnbindNativeTags(withoutNatives);
}

namespace {

// C++ 선언과 Beta를 담은 사전을 빌드한다. extra가 비어 있지 않으면 그 이름도 더한다.
void BuildNativeTestDictionary(Allocator& allocator, const char* source, TagDictionary& out) {
    TagDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAddRegisteredNatives());
    REQUIRE(builder.TryAddText(source, "Main.json5"));
    StringBuilder<512> report(allocator);
    REQUIRE(builder.TryBuild(out, report));
}

constexpr const char* NativeTestBetaSource = R"({ tags: [ { name: "Test.NativeTags.Beta" } ] })";
// Alpha 앞 이름을 더해 Alpha 번호를 바꾼다(번호는 이름 순 조밀한 번호다).
constexpr const char* NativeTestShiftedSource =
    R"({ tags: [ { name: "Test.NativeTags.Beta" }, { name: "Test.NativeTags.Aaa" } ] })";

} // namespace

// Engine이 여럿이면 사전을 여럿 결합한다(Docs/Design/TagDictionary.ko.md 7절). 첫 사전이 번호를
// 주고, 번호가 다른 사전은 결합하지 않는다. 처음 사전이 풀려도 남은 사전이 있으면 번호를 두고,
// 마지막 사전이 풀리면 0이다.
TEST(Tags_NativeTagsBindSeveralDictionaries) {
    SystemAllocator allocator;
    TagDictionary first(allocator);
    TagDictionary second(allocator);
    TagDictionary shifted(allocator);
    BuildNativeTestDictionary(allocator, NativeTestBetaSource, first);
    BuildNativeTestDictionary(allocator, NativeTestBetaSource, second);
    BuildNativeTestDictionary(allocator, NativeTestShiftedSource, shifted);
    const TagId alpha = first.Find("Test.NativeTags.Alpha");
    REQUIRE(alpha.IsValid());
    REQUIRE(second.Find("Test.NativeTags.Alpha") == alpha);
    REQUIRE(!(shifted.Find("Test.NativeTags.Alpha") == alpha));

    CHECK(BindNativeTags(first).bound);
    CHECK(BindNativeTags(first).bound);
    CHECK(BindNativeTags(second).bound);
    // 번호가 다른 사전은 결합하지 않는다(번호를 바꾸지 않는다).
    const NativeTagBindReport refused = BindNativeTags(shifted);
    CHECK(!refused.bound);
    CHECK(refused.mismatched >= 1);
    CHECK(NativeTestTagAlpha.Id() == alpha);

    // 결합하지 않은 사전을 푸는 것은 아무 일도 하지 않는다.
    UnbindNativeTags(shifted);
    CHECK(NativeTestTagAlpha.Id() == alpha);
    // 처음 결합한 사전이 먼저 풀려도 남은 사전의 Engine은 번호를 잃지 않는다.
    UnbindNativeTags(first);
    CHECK(NativeTestTagAlpha.Id() == alpha);
    UnbindNativeTags(second);
    CHECK(!NativeTestTagAlpha.Id().IsValid());
    // 결합이 모두 풀리면 다른 번호의 사전도 처음 사전으로 결합된다.
    CHECK(BindNativeTags(shifted).bound);
    CHECK(NativeTestTagAlpha.Id() == shifted.Find("Test.NativeTags.Alpha"));
    UnbindNativeTags(shifted);
    CHECK(!NativeTestTagAlpha.Id().IsValid());

    // 풀린 사전을 다시 풀어도 아무 일도 없다.
    UnbindNativeTags(first);
    CHECK(!NativeTestTagAlpha.Id().IsValid());
}

// 결합 목록이 차면 Error 로그 뒤 결합하지 않는다.
TEST(Tags_NativeTagsBindRefusesBeyondLimit) {
    SystemAllocator allocator;
    UniquePtr<TagDictionary> dictionaries[MaxBoundTagDictionaries + 1];
    for (UniquePtr<TagDictionary>& dictionary : dictionaries) {
        auto made = UniquePtr<TagDictionary>::TryMake(allocator, allocator);
        REQUIRE(made);
        dictionary = Move(made.Value());
        BuildNativeTestDictionary(allocator, NativeTestBetaSource, *dictionary);
    }

    for (uint32 index = 0; index < MaxBoundTagDictionaries; ++index) {
        CHECK(BindNativeTags(*dictionaries[index]).bound);
    }

    const TagId alpha = dictionaries[0]->Find("Test.NativeTags.Alpha");
    CHECK(!BindNativeTags(*dictionaries[MaxBoundTagDictionaries]).bound);
    CHECK(NativeTestTagAlpha.Id() == alpha);
    // 결합하지 않은 사전을 푸는 것은 아무 일도 하지 않는다.
    UnbindNativeTags(*dictionaries[MaxBoundTagDictionaries]);
    CHECK(NativeTestTagAlpha.Id() == alpha);
    for (uint32 index = 0; index < MaxBoundTagDictionaries; ++index) {
        UnbindNativeTags(*dictionaries[index]);
    }

    CHECK(!NativeTestTagAlpha.Id().IsValid());
}

} // namespace native_tag_tests_file
