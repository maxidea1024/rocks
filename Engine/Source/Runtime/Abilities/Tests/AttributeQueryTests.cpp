#include "../Private/AttributeAggregate.h"
#include "../Private/AttributeQuery.h"
#include "../Private/CapturedAttribute.h"
#include "../Private/EffectContributionSource.h"

#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/EffectModifierTemplate.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Tags/TagRequirements.h>
#include <Tags/Tests/TagsTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 다른 효과가 수치를 읽을 때의 조건이다(Docs/Design/Abilities 3.3절). 값은 이진수로 딱 떨어지게
// 골라 같은지 바로 본다.
namespace rocks::test {

namespace attribute_query_tests_file {

namespace {

using detail::AttributeAggregate;
using detail::AttributeQuery;
using detail::EffectContributionSource;

struct QueryScene {
    static constexpr usize ReportBytes = 256;

    QueryScene() noexcept
        : dictionary(allocator), nothing(dictionary, allocator), aggregate(allocator) {
        StringBuilder<ReportBytes> report(allocator);
        if (!tags::tagstest::TryBuildFromText(
                allocator, R"({ tags: [ { name: "Undead" }, { name: "Fire" }, { name: "Ice" } ] })",
                dictionary, report)) {
            platform::Fatal("The attribute query test tags could not be built");
        }
    }

    // 빈 이름이면 빈 집합이다.
    tags::TagIdSet Set(StringView name) noexcept {
        tags::TagIdSet set(dictionary, allocator);
        if (!name.IsEmpty() && !set.TryAdd(dictionary.Find(name))) {
            platform::Fatal("Test tag set could not be filled");
        }

        return set;
    }

    // 원본이나 대상이 name을 가져야 듣는 변경의 데이터다.
    EffectModifierTemplate Needs(StringView source, StringView target) noexcept {
        EffectModifierTemplate modifier(dictionary, allocator);
        Require(modifier.sourceTags, source);
        Require(modifier.targetTags, target);
        return modifier;
    }

    void Require(tags::ResolvedTagRequirements& out, StringView name) noexcept {
        tags::TagRequirements requirements(allocator);
        if (!name.IsEmpty() && !requirements.required.tags.TryPushBack(
                                   tags::Tag{dictionary.IdOf(dictionary.Find(name))})) {
            platform::Fatal("Test tag condition could not be filled");
        }

        if (!out.Read(requirements)) {
            platform::Fatal("Test tag condition could not be read");
        }
    }

    // 원본이 source, 대상이 target을 가진 효과의 적용이다.
    SharedPtr<const EffectContributionSource> From(StringView source, StringView target) noexcept {
        auto made = SharedPtr<EffectContributionSource>::TryMake(
            allocator, SharedPtr<const AbilityTemplateSet>{}, Set(source), Set(target));
        if (!made) {
            platform::Fatal("Test effect source could not be made");
        }

        return SharedPtr<const EffectContributionSource>(Move(made.Value()));
    }

    // modifier가 있으면 효과가 준 변경이다. source가 없으면 태그 없는 효과로 둔다.
    void Add(float magnitude, const EffectModifierTemplate* modifier,
             SharedPtr<const EffectContributionSource> source = {}, uint8 channel = 0,
             bool active = true) noexcept {
        if (modifier != nullptr && !source) {
            source = From("", "");
        }

        AttributeAggregate::Contribution contribution{
            .channel = channel, .active = active, .magnitude = magnitude, .modifier = modifier};
        contribution.source = Move(source);
        if (!aggregate.Add(contribution)) {
            platform::Fatal("Test contribution could not be added");
        }
    }

    float Read(const AttributeQuery& query, float base = 100.0f) const noexcept {
        return aggregate.Evaluate(base, AttributeStackRule::All, query).value;
    }

    SystemAllocator allocator;
    tags::TagDictionary dictionary;
    tags::TagIdSet nothing;
    AttributeAggregate aggregate;
};

} // namespace

TEST(AttributeQuery_ConditionsUseTheReadersTags) {
    QueryScene scene;
    const EffectModifierTemplate againstUndead = scene.Needs("", "Undead");
    const EffectModifierTemplate withFire = scene.Needs("Fire", "");
    scene.Add(1.0f, nullptr);
    scene.Add(2.0f, &againstUndead);
    scene.Add(4.0f, &withFire);
    const tags::TagIdSet undead = scene.Set("Undead");
    const tags::TagIdSet fire = scene.Set("Fire");
    CHECK(scene.Read({scene.nothing, scene.nothing}) == 101.0f);
    CHECK(scene.Read({scene.nothing, undead}) == 103.0f);
    CHECK(scene.Read({fire, scene.nothing}) == 105.0f);
    CHECK(scene.Read({fire, undead}) == 107.0f);
    // 원본의 태그로 대상의 조건을 채우지 않는다.
    CHECK(scene.Read({undead, fire}) == 101.0f);
}

// 지금 값을 셀 때의 켜짐은 다른 효과가 읽을 때 쓰지 않는다.
TEST(AttributeQuery_IgnoresActive) {
    QueryScene scene;
    const EffectModifierTemplate againstUndead = scene.Needs("", "Undead");
    scene.Add(2.0f, &againstUndead, {}, 0, false);
    CHECK(scene.aggregate.Evaluate(100.0f, AttributeStackRule::All).value == 100.0f);
    CHECK(scene.Read({scene.nothing, scene.Set("Undead")}) == 102.0f);
}

TEST(AttributeQuery_FiltersByTheTagsOfTheGivingEffect) {
    QueryScene scene;
    scene.Add(1.0f, nullptr);
    scene.Add(2.0f, nullptr, scene.From("Fire", "Undead"));
    scene.Add(4.0f, nullptr, scene.From("Ice", "Undead"));
    const tags::TagIdSet fire = scene.Set("Fire");
    const tags::TagIdSet ice = scene.Set("Ice");
    const tags::TagIdSet undead = scene.Set("Undead");
    // 빈 필터는 모두 더한다.
    CHECK(scene.Read({scene.nothing, scene.nothing, &scene.nothing, &scene.nothing}) == 107.0f);
    CHECK(scene.Read({scene.nothing, scene.nothing, &fire}) == 102.0f);
    CHECK(scene.Read({scene.nothing, scene.nothing, nullptr, &undead}) == 106.0f);
    CHECK(scene.Read({scene.nothing, scene.nothing, &ice, &undead}) == 104.0f);
    CHECK(scene.Read({scene.nothing, scene.nothing, &undead}) == 100.0f);
}

TEST(AttributeQuery_StopsAtTheLastChannel) {
    QueryScene scene;
    scene.Add(1.0f, nullptr, {}, 0);
    scene.Add(2.0f, nullptr, {}, 3);
    scene.Add(4.0f, nullptr, {}, 9);
    const auto upTo = [&](uint8 channel) noexcept {
        return scene.Read({scene.nothing, scene.nothing, nullptr, nullptr, channel});
    };
    CHECK(upTo(0) == 101.0f);
    CHECK(upTo(2) == 101.0f);
    CHECK(upTo(3) == 103.0f);
    CHECK(upTo(9) == 107.0f);
}

// 조건에 맞지 않는 감소가 맞는 감소를 가리지 않는다.
TEST(AttributeQuery_StackRuleSeesOnlyWhatCounts) {
    QueryScene scene;
    const EffectModifierTemplate againstUndead = scene.Needs("", "Undead");
    scene.Add(-50.0f, &againstUndead);
    scene.Add(-10.0f, nullptr);
    scene.Add(5.0f, nullptr);
    const auto read = [&](const tags::TagIdSet& target) noexcept {
        return scene.aggregate
            .Evaluate(100.0f, AttributeStackRule::MostNegativeAndAllPositive,
                      AttributeQuery{scene.nothing, target})
            .value;
    };
    CHECK(read(scene.nothing) == 95.0f);
    CHECK(read(scene.Set("Undead")) == 55.0f);
}

TEST(AttributeAggregate_CopyIsIndependent) {
    QueryScene scene;
    scene.Add(1.0f, nullptr);
    AttributeAggregate copy(scene.allocator);
    REQUIRE(copy.Add({.magnitude = 64.0f}));
    REQUIRE(copy.TryCopyFrom(scene.aggregate));
    scene.Add(2.0f, nullptr);
    CHECK(copy.Evaluate(100.0f, AttributeStackRule::All).value == 101.0f);
    CHECK(scene.aggregate.Evaluate(100.0f, AttributeStackRule::All).value == 103.0f);

    NFailAllocator memory(scene.allocator);
    AttributeAggregate failing(memory);
    REQUIRE(failing.Add({.magnitude = 8.0f}));
    memory.FailFromAttempt(1);
    CHECK(failing.TryCopyFrom(scene.aggregate).Error() == ErrorCode::OutOfMemory);
    memory.DisableFailure();
    CHECK(failing.Evaluate(100.0f, AttributeStackRule::All).value == 108.0f);
}

} // namespace attribute_query_tests_file

} // namespace rocks::test
