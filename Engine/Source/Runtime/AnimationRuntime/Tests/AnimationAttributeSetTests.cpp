#include "AnimationAttributeTestSupport.h"
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AR7a 시험이다(Docs/Design/AnimationRuntime 10.10절): 속성의 값, 묶음, 섞는 방식의 표.
namespace rocks::test {
namespace animation_attribute_set_tests_file {

// 이 묶음이 열쇠의 순서로 정렬되고 겹치지 않는지, 모두 찾아지는지다.
bool IsOrdered(const AnimationAttributeSet& attributes) noexcept {
    const Span<const AnimationAttribute> values = attributes.Values();
    for (usize index = 0; index < values.Size(); ++index) {
        if (attributes.Find(values[index].key) != &values[index].value ||
            AnimationAttributeTypeOf(values[index].value) != values[index].key.type) {
            return false;
        }

        if (index > 0 && (values[index - 1].key.bone > values[index].key.bone ||
                          values[index - 1].key == values[index].key)) {
            return false;
        }
    }

    return true;
}

TEST(AnimationAttributeValue_HasADefaultForEachType) {
    for (uint32 index = 0; index < AnimationAttributeTypeCount; ++index) {
        const auto type = static_cast<AnimationAttributeType>(index);
        CHECK(AnimationAttributeTypeOf(DefaultAnimationAttributeValue(type)) == type);
    }

    const AnimationAttributeValue transform =
        DefaultAnimationAttributeValue(AnimationAttributeType::Transform);
    CHECK(transform.Get<Transform3f>().scale == Vec3::One());
    CHECK(transform.Get<Transform3f>().rotation == Quat::Identity());
    CHECK(DefaultAnimationAttributeValue(AnimationAttributeType::Quaternion).Get<Quat>() ==
          Quat::Identity());
}

TEST(AnimationAttributeValue_ComparesTextsByContent) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(IsSameAnimationAttributeValue(fixture.Text("left"), fixture.Text("left")));
    CHECK(!IsSameAnimationAttributeValue(fixture.Text("left"), fixture.Text("Left")));
    CHECK(IsSameAnimationAttributeValue(fixture.Text(""), AnimationAttributeText()));
    CHECK(!IsSameAnimationAttributeValue(fixture.Text("None"), AnimationAttributeText()));
    CHECK(!IsSameAnimationAttributeValue(0.0f, int32{0}));
    CHECK(IsSameAnimationAttributeValue(Vec3(1.0f, 2.0f, 3.0f), Vec3(1.0f, 2.0f, 3.0f)));
    const Transform3f moved(Quat::Identity(), Vec3(1.0f, 0.0f, 0.0f), Vec3::One());
    CHECK(!IsSameAnimationAttributeValue(
        moved, DefaultAnimationAttributeValue(AnimationAttributeType::Transform)));
    CHECK(IsSameAnimationAttributeValue(moved, moved));
}

TEST(AnimationAttributeSet_KeepsEveryKeyOnce) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    AnimationAttributeSet attributes(fixture.allocator);
    CHECK(attributes.IsEmpty());
    // 큰 본부터, 이름과 타입을 뒤섞어 넣는다.
    for (uint16 bone = 4; bone-- > 0;) {
        for (const Name& name : fixture.ids) {
            REQUIRE(attributes.TrySet(bone, name, static_cast<float>(bone)));
            REQUIRE(attributes.TrySet(bone, name, int32{bone} + 10));
            REQUIRE(attributes.TrySet(bone, name, fixture.Text("text")));
        }
    }

    CHECK(attributes.Size() == 4 * AnimationAttributeFixture::NameCount * 3);
    CHECK(IsOrdered(attributes));

    // 같은 열쇠는 값만 바뀐다. 이름과 본이 같아도 타입이 다르면 남는다.
    const AnimationAttributeKey key = {2, fixture.ids[3], AnimationAttributeType::Int};
    REQUIRE(attributes.TrySet(2, fixture.ids[3], int32{77}, AnimationAttributeBlendMode::Override));
    CHECK(attributes.Size() == 60);
    CHECK(attributes.Find(key)->Get<int32>() == 77);
    CHECK(attributes.Find({2, fixture.ids[3], AnimationAttributeType::Float})->Get<float>() ==
          2.0f);
    CHECK(attributes.Find({2, fixture.ids[3], AnimationAttributeType::Vector}) == nullptr);
    CHECK(attributes.Find({9, fixture.ids[3], AnimationAttributeType::Int}) == nullptr);

    attributes.Remove(key);
    attributes.Remove(key);
    CHECK(attributes.Find(key) == nullptr);
    CHECK(attributes.Size() == 59);
    CHECK(IsOrdered(attributes));

    // None도 하나의 이름이다.
    REQUIRE(attributes.TrySet(0, Name{}, 5.0f));
    CHECK(attributes.Find({0, Name{}, AnimationAttributeType::Float})->Get<float>() == 5.0f);
    CHECK(IsOrdered(attributes));
    attributes.Clear();
    CHECK(attributes.IsEmpty());
}

TEST(AnimationAttributeSet_CopiesWithoutCopyingTexts) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    AnimationAttributeSet source(fixture.allocator);
    REQUIRE(source.TrySet(1, fixture.ids[4], fixture.Text("hello")));
    REQUIRE(source.TrySet(0, fixture.ids[3], int32{3}, AnimationAttributeBlendMode::Override));
    AnimationAttributeSet copied(fixture.allocator);
    REQUIRE(copied.TrySet(7, fixture.ids[0], 1.0f));
    REQUIRE(copied.TryAssign(source));
    REQUIRE(copied.Size() == 2);
    CHECK(copied.Values()[0].mode == AnimationAttributeBlendMode::Override);
    const AnimationAttributeKey text = {1, fixture.ids[4], AnimationAttributeType::Text};
    CHECK(copied.Find(text)->Get<AnimationAttributeText>().Get() ==
          source.Find(text)->Get<AnimationAttributeText>().Get());
    // 원본이 사라져도 글은 남는다.
    source.Clear();
    CHECK(IsSameAnimationAttributeValue(*copied.Find(text), fixture.Text("hello")));
    REQUIRE(copied.TryAssign(copied));
    CHECK(copied.Size() == 2);
}

TEST(AnimationAttributeSet_StaysWhenAllocationFails) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    NFailAllocator failing(fixture.allocator);
    AnimationAttributeSet attributes(failing);
    AnimationAttributeSet many(fixture.allocator);
    for (uint16 bone = 0; bone < 64; ++bone) {
        REQUIRE(many.TrySet(bone, fixture.ids[0], 1.0f));
    }

    REQUIRE(attributes.TrySet(3, fixture.ids[1], 2.0f));
    failing.FailFromAttempt(1);
    CHECK(!attributes.TryAssign(many));
    uint16 bone = 4;
    while (bone < 64 && attributes.TrySet(bone, fixture.ids[0], 1.0f)) {
        ++bone;
    }

    CHECK(bone < 64);
    CHECK(attributes.Size() == static_cast<uint32>(bone - 3));
    CHECK(attributes.Find({3, fixture.ids[1], AnimationAttributeType::Float})->Get<float>() ==
          2.0f);
    CHECK(IsOrdered(attributes));
    failing.DisableFailure();
    REQUIRE(attributes.TryAssign(many));
    CHECK(attributes.Size() == 64);
}

TEST(AnimationAttributeBlendModeTable_FindsModesByName) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    AnimationAttributeBlendModeTable modes(fixture.allocator);
    CHECK(modes.ModeOf(fixture.ids[0]) == AnimationAttributeBlendMode::Blend);
    REQUIRE(modes.TrySet(fixture.ids[3], AnimationAttributeBlendMode::Override));
    REQUIRE(modes.TrySet(fixture.ids[1], AnimationAttributeBlendMode::Override));
    REQUIRE(modes.TrySet(fixture.ids[0], AnimationAttributeBlendMode::Blend));
    REQUIRE(modes.TrySet(fixture.ids[1], AnimationAttributeBlendMode::Blend));
    CHECK(modes.ModeOf(fixture.ids[3]) == AnimationAttributeBlendMode::Override);
    CHECK(modes.ModeOf(fixture.ids[1]) == AnimationAttributeBlendMode::Blend);
    modes.SetDefault(AnimationAttributeBlendMode::Override);
    CHECK(modes.ModeOf(fixture.ids[0]) == AnimationAttributeBlendMode::Blend);
    CHECK(modes.ModeOf(fixture.ids[4]) == AnimationAttributeBlendMode::Override);

    AnimationAttributeSet attributes(fixture.allocator);
    REQUIRE(attributes.TrySet(0, fixture.ids[0], 1.0f, AnimationAttributeBlendMode::Override));
    REQUIRE(attributes.TrySet(1, fixture.ids[4], 1.0f));
    REQUIRE(attributes.TrySet(2, fixture.ids[3], int32{1}));
    modes.ApplyTo(attributes);
    CHECK(attributes.Values()[0].mode == AnimationAttributeBlendMode::Blend);
    CHECK(attributes.Values()[1].mode == AnimationAttributeBlendMode::Override);
    CHECK(attributes.Values()[2].mode == AnimationAttributeBlendMode::Override);
}

TEST(AnimationAttributeBlendModeTable_StaysWhenAllocationFails) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    NFailAllocator failing(fixture.allocator);
    AnimationAttributeBlendModeTable modes(failing);
    failing.FailOnAttempt(1);
    CHECK(!modes.TrySet(fixture.ids[0], AnimationAttributeBlendMode::Override));
    CHECK(modes.ModeOf(fixture.ids[0]) == AnimationAttributeBlendMode::Blend);
    failing.DisableFailure();
    REQUIRE(modes.TrySet(fixture.ids[0], AnimationAttributeBlendMode::Override));
    CHECK(modes.ModeOf(fixture.ids[0]) == AnimationAttributeBlendMode::Override);
}

} // namespace animation_attribute_set_tests_file
} // namespace rocks::test
