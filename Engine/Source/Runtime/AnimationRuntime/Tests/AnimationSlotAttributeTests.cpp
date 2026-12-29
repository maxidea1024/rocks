#include "AnimationSlotTestScene.h"

#include <Animation/ClipPlaybackAttribute.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AR7c 시험이다(Docs/Design/AnimationRuntime 10.3, 10.4절): 슬롯이 속성을 자세와 같은 가중으로
// 섞는지.
namespace rocks::test {
namespace animation_slot_attribute_tests_file {

using namespace animation_slot_fixture;

using Type = AnimationAttributeType;

// 바탕과 클립마다 본의 이동과 값이 같은 벡터 속성 Follow를 둔다. 그러면 섞은 속성은 섞은 본의
// 이동과 같아야 한다. raise는 차이를 둔다.
struct SlotAttributeScene : ProfileFixture {
    SlotAttributeScene() noexcept {
        const Vec3 rest(0.0f, 10.0f, 0.0f);
        ready = ready && AddFollow(hold, Child, {Vec3(0.0f, 20.0f, 0.0f)}) &&
                AddFollow(hold, Root, {Vec3::Zero()}) && AddFollow(move, Child, {rest}) &&
                AddFollow(move, Root, {Vec3::Zero(), Vec3(8.0f, 0.0f, 0.0f)}) &&
                AddFollow(raise, Child, {Vec3(0.0f, 3.0f, 0.0f)}) &&
                sourceChannels.attributes.TrySet(Child, N("Follow"), source[Child].translation) &&
                sourceChannels.attributes.TrySet(Root, N("Follow"), source[Root].translation) &&
                Rebind();
    }

    bool Rebind() noexcept {
        return Bind(hold) && Bind(move) && Bind(raise);
    }

    // 1초 간격의 키다.
    bool AddFollow(SlotComposition& composition, uint16 bone,
                   std::initializer_list<Vec3> values) noexcept {
        ClipPlaybackAttribute attribute = New(bone, "Follow", Type::Vector);
        float time = 0.0f;
        for (const Vec3& value : values) {
            for (const float number : {value.x, value.y, value.z}) {
                if (!attribute.numbers.TryPushBack(number)) {
                    return false;
                }
            }

            if (!attribute.times.TryPushBack(time)) {
                return false;
            }

            time += 1.0f;
        }

        return Attributes(composition).TryPushBack(Move(attribute)).IsOk();
    }

    bool AddFloat(SlotComposition& composition, uint16 bone, StringView name,
                  float value) noexcept {
        ClipPlaybackAttribute attribute = New(bone, name, Type::Float);
        return attribute.times.TryPushBack(0.0f) && attribute.numbers.TryPushBack(value) &&
               Attributes(composition).TryPushBack(Move(attribute));
    }

    bool AddInt(SlotComposition& composition, uint16 bone, StringView name, int32 value) noexcept {
        ClipPlaybackAttribute attribute = New(bone, name, Type::Int);
        return attribute.times.TryPushBack(0.0f) && attribute.integers.TryPushBack(value) &&
               Attributes(composition).TryPushBack(Move(attribute));
    }

    ClipPlaybackAttribute New(uint16 bone, StringView name, Type type) noexcept {
        ClipPlaybackAttribute attribute(allocator);
        attribute.bone = N(bone == Root ? "root" : "child");
        attribute.name = N(name);
        attribute.type = type;
        return attribute;
    }

    static Array<ClipPlaybackAttribute>& Attributes(SlotComposition& composition) noexcept {
        return EditClip(composition.data.clips[0]).playback.attributes;
    }

    const AnimationAttributeValue* Find(uint16 bone, StringView name, Type type) noexcept {
        return outChannels.attributes.Find({bone, N(name), type});
    }

    // 섞은 속성이 섞은 본의 이동과 같은지다.
    bool Follows(std::initializer_list<AnimationSlotPlayback> playbacks) noexcept {
        if (!Evaluate(playbacks, scratch) || outChannels.attributes.Size() != 2) {
            return false;
        }

        for (const uint16 bone : {Root, Child}) {
            const AnimationAttributeValue* value = Find(bone, "Follow", Type::Vector);
            if (value == nullptr || !NearVector(value->Get<Vec3>(), out[bone].translation)) {
                return false;
            }
        }

        return true;
    }

    bool IsFloat(uint16 bone, StringView name, float expected) noexcept {
        const AnimationAttributeValue* value = Find(bone, name, Type::Float);
        return value != nullptr && Near(value->Get<float>(), expected, Tolerance);
    }

    bool IsInt(uint16 bone, StringView name, int32 expected) noexcept {
        const AnimationAttributeValue* value = Find(bone, name, Type::Int);
        return value != nullptr && value->Get<int32>() == expected;
    }
};

TEST(AnimationSlotAttributes_FollowThePose) {
    SlotAttributeScene scene;
    REQUIRE(scene.ready);
    const auto hold = [&](float weight) noexcept { return scene.hold.Play(0.5f, weight); };
    const auto move = [&](float weight) noexcept { return scene.move.Play(0.5f, weight); };
    const auto raise = [&](float weight) noexcept { return scene.raise.Play(0.5f, weight); };
    CHECK(scene.Follows({}));
    CHECK(scene.Follows({hold(0.0f), raise(0.0f)}));
    CHECK(scene.Follows({hold(0.25f)}));
    CHECK(scene.Follows({hold(1.0f)}));
    CHECK(scene.Follows({hold(1.0f), move(1.0f)}));
    CHECK(scene.Follows({hold(0.5f), move(0.25f)}));
    CHECK(scene.Follows({raise(1.0f)}));
    CHECK(scene.Follows({raise(0.5f), hold(0.25f)}));
    CHECK(scene.Follows({hold(1.0f), raise(1.0f)}));
    CHECK(scene.Follows({raise(1.0f), raise(1.0f), move(0.5f)}));
}

// 본마다 가중이 다르면 속성도 그 본의 가중을 쓴다.
TEST(AnimationSlotAttributes_FollowThePoseByBone) {
    SlotAttributeScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Follows({scene.In(scene.move, "Fast", 0.25)}));
    CHECK(scene.Follows({scene.In(scene.move, "Fast", 0.75)}));
    CHECK(scene.Follows({scene.In(scene.move, "Half", 0.5)}));
    CHECK(scene.Follows({scene.Out(scene.hold, "Fast", 0.25), scene.In(scene.move, "Fast", 0.25)}));
    CHECK(scene.Follows({scene.hold.Play(0.5f, 0.25f), scene.In(scene.move, "Fast", 0.25)}));
    CHECK(scene.Follows({scene.hold.Play(0.5f, 0.5f), scene.In(scene.move, "Fast", 0.5)}));
    CHECK(scene.Follows({scene.hold.Play(0.5f, 0.5f), scene.In(scene.move, "Instant", 0.0)}));
    CHECK(scene.Follows({scene.In(scene.hold, "Never", 1.0)}));
    CHECK(scene.Follows({scene.hold.Play(0.5f, 1.0f), scene.In(scene.raise, "Half", 1.0)}));
    CHECK(scene.Follows({scene.In(scene.hold, "Fast", 0.25), scene.raise.Play(0.5f, 1.0f)}));
    CHECK(scene.Follows({scene.In(scene.raise, "Fast", 0.25)}));
}

// 한쪽에만 있는 속성의 다른 쪽은 기본값이다.
TEST(AnimationSlotAttributes_MissingIsTheDefault) {
    SlotAttributeScene scene;
    REQUIRE(scene.ready && scene.AddFloat(scene.hold, Child, "Glow", 8.0f) &&
            scene.AddFloat(scene.raise, Child, "Lift", 2.0f) && scene.Rebind() &&
            scene.sourceChannels.attributes.TrySet(Child, scene.N("Base"), 4.0f));
    REQUIRE(scene.Evaluate({scene.hold.Play(0.5f, 0.25f), scene.raise.Play(0.5f, 0.5f)},
                           scene.scratch));
    CHECK(scene.IsFloat(Child, "Glow", 2.0f) && scene.IsFloat(Child, "Base", 3.0f) &&
          scene.IsFloat(Child, "Lift", 1.0f));

    // 바탕을 모두 덮으면 바탕에만 있던 속성은 없다.
    REQUIRE(scene.Evaluate({scene.hold.Play(0.5f, 1.0f)}, scene.scratch));
    CHECK(scene.IsFloat(Child, "Glow", 8.0f) && scene.outChannels.attributes.Size() == 3);
    REQUIRE(scene.Evaluate({scene.In(scene.hold, "Fast", 1.0)}, scene.scratch));
    CHECK(scene.IsFloat(Child, "Glow", 8.0f) && scene.outChannels.attributes.Size() == 3);

    // 앞의 결과는 남지 않는다.
    REQUIRE(scene.Evaluate({scene.move.Play(0.5f, 1.0f)}, scene.scratch));
    CHECK(scene.outChannels.attributes.Size() == 2);
    REQUIRE(scene.Evaluate({}, scene.scratch));
    CHECK(scene.outChannels.attributes.Size() == 3 && scene.IsFloat(Child, "Base", 4.0f));

    // 프로필이 있으면 본마다 다르다. child는 0.5, root는 0.25다.
    REQUIRE(scene.AddFloat(scene.hold, Root, "Glow", 8.0f) && scene.Rebind());
    REQUIRE(scene.Evaluate({scene.In(scene.hold, "Fast", 0.25)}, scene.scratch));
    CHECK(scene.IsFloat(Child, "Glow", 4.0f) && scene.IsFloat(Root, "Glow", 2.0f) &&
          scene.IsFloat(Child, "Base", 2.0f));
}

// 표에 적은 이름은 가중이 큰 쪽의 값이다.
TEST(AnimationSlotAttributes_UseTheModes) {
    SlotAttributeScene scene;
    REQUIRE(scene.ready && scene.AddInt(scene.hold, Child, "Step", 3) &&
            scene.AddInt(scene.hold, Child, "Count", 3) && scene.Rebind());
    AnimationAttributeBlendModeTable modes(scene.allocator);
    REQUIRE(modes.TrySet(scene.N("Step"), AnimationAttributeBlendMode::Override));
    scene.attributeModes = &modes;
    AnimationAttributeSet& source = scene.sourceChannels.attributes;
    REQUIRE(source.TrySet(Child, scene.N("Step"), 9, AnimationAttributeBlendMode::Override) &&
            source.TrySet(Child, scene.N("Count"), 9));
    REQUIRE(scene.Evaluate({scene.hold.Play(0.5f, 0.25f)}, scene.scratch));
    // 0.25 · 3 + 0.75 · 9 = 7.5
    CHECK(scene.IsInt(Child, "Step", 9) && scene.IsInt(Child, "Count", 8));
    REQUIRE(scene.Evaluate({scene.hold.Play(0.5f, 0.75f)}, scene.scratch));
    // 0.75 · 3 + 0.25 · 9 = 4.5
    CHECK(scene.IsInt(Child, "Step", 3) && scene.IsInt(Child, "Count", 5));

    // 바탕에 없어도 표의 방식을 따른다.
    source.Clear();
    REQUIRE(scene.Evaluate({scene.hold.Play(0.5f, 0.25f)}, scene.scratch));
    CHECK(scene.IsInt(Child, "Step", 3) && scene.IsInt(Child, "Count", 1));
}

// 평가 목록에 없는 본의 속성은 가중과 상관없이 바탕의 것이다.
TEST(AnimationSlotAttributes_KeepTheSourceOutsideTheRequiredBones) {
    SlotAttributeScene scene;
    REQUIRE(scene.ready && scene.AddFloat(scene.hold, Child, "Glow", 8.0f) &&
            scene.AddFloat(scene.hold, Root, "Glow", 8.0f) && scene.Rebind());
    const AnimationSlotPlayback full = scene.hold.Play(0.5f, 1.0f);
    const AnimationSlotPlayback half = scene.hold.Play(0.5f, 0.5f);
    const AnimationSlotPlayback raise = scene.raise.Play(0.5f, 0.5f);
    // 본별 가중의 버퍼에 두 본의 값을 남겨 둔다.
    const AnimationSlotPlayback fast = scene.In(scene.hold, "Fast", 0.5);
    REQUIRE(scene.Evaluate({fast}, scene.scratch) && scene.Require({Root}));
    const std::initializer_list<AnimationSlotPlayback> cases[] = {
        {full}, {half}, {full, raise}, {fast}, {fast, raise}, {raise}, {}};
    for (const std::initializer_list<AnimationSlotPlayback>& playbacks : cases) {
        REQUIRE(scene.Evaluate(playbacks, scene.scratch));
        const AnimationAttributeValue* kept = scene.Find(Child, "Follow", Type::Vector);
        CHECK(kept != nullptr && kept->Get<Vec3>() == scene.source[Child].translation);
        CHECK(scene.Find(Child, "Glow", Type::Float) == nullptr);
    }

    REQUIRE(scene.Evaluate({half}, scene.scratch));
    CHECK(scene.IsFloat(Root, "Glow", 4.0f));
}

// 작업 버퍼를 다시 쓰면 할당하지 않는다. 어느 할당이 실패해도 오류를 돌려주고, 그 뒤 다시 부르면
// 맞는 결과가 나온다.
TEST(AnimationSlotAttributes_Allocation) {
    constexpr uint32 MaxAttempts = 200;
    SlotAttributeScene scene;
    REQUIRE(scene.ready && scene.AddFloat(scene.hold, Child, "Glow", 8.0f) && scene.Rebind());
    const std::initializer_list<AnimationSlotPlayback> plain = {
        scene.hold.Play(0.5f, 0.25f), scene.move.Play(0.5f, 0.25f), scene.raise.Play(0.5f, 0.5f)};
    const std::initializer_list<AnimationSlotPlayback> byBone = {
        scene.hold.Play(0.5f, 0.25f), scene.In(scene.move, "Fast", 0.25),
        scene.In(scene.raise, "Half", 0.5)};
    for (const std::initializer_list<AnimationSlotPlayback>& playbacks : {plain, byBone}) {
        NFailAllocator failing(scene.allocator);
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
            AnimationSlotScratch fresh(failing);
            PoseChannels channels(failing);
            failing.FailOnAttempt(attempt);
            const auto evaluated = scene.EvaluateInto(playbacks, fresh, false, channels);
            failing.DisableFailure();
            if (evaluated) {
                break;
            }

            CHECK(evaluated.Error() == ErrorCode::OutOfMemory);
            REQUIRE(scene.EvaluateInto(playbacks, fresh, false, channels));
            CHECK(channels.attributes.Size() == 3);
            ++failures;
        }

        CHECK(failures > 0 && failures < MaxAttempts);

        AnimationSlotScratch scratch(failing);
        PoseChannels channels(failing);
        REQUIRE(scene.EvaluateInto(playbacks, scratch, false, channels));
        const uint64 before = failing.Attempts();
        REQUIRE(scene.EvaluateInto(playbacks, scratch, false, channels));
        CHECK(failing.Attempts() == before);
    }
}

} // namespace animation_slot_attribute_tests_file
} // namespace rocks::test
