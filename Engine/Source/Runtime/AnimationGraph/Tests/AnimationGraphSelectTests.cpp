#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectByIntProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByIntProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.h>
#include <Base/InitializerList.h>

// 고르기 노드 셋이다(Docs/Design/AnimationGraph 14.8절).
namespace animation_graph_select_tests {

using namespace animation_graph_play_test;

Array<uint8> SelectBlend(PlayScene& scene, AnimationSelectUpdateMode mode,
                         BlendEasing easing = BlendEasing::Linear) noexcept {
    return scene.Record<AnimationSelectBlend>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteEnum("easing", easing) && writer.WriteEnum("updateMode", mode) &&
               (easing != BlendEasing::Custom || writer.WriteGuid("customCurve", CurveGuid));
    });
}

bool WriteBlend(NodePropertyWriter& writer, const Array<uint8>& blend) noexcept {
    return writer.WriteRecord("blend", GeneratedType<AnimationSelectBlend>::Schema(), blend.View())
        .IsOk();
}

// 참이면 재생하는 클립 0(0에서 8), 거짓이면 0에 선 클립 1이다.
struct BoolScene : PlayScene {
    explicit BoolScene(float seconds,
                       AnimationSelectUpdateMode mode = AnimationSelectUpdateMode::WhenRelevant,
                       BlendEasing easing = BlendEasing::Linear, bool hold = false) noexcept {
        REQUIRE(ready && (hold ? AddHold(8.0f) : AddSlide(0.0f, 8.0f)) && AddHold(0.0f));
        if (easing == BlendEasing::Custom) {
            // 늘 0.25를 준다.
            TangentCurve curve(Memory());
            REQUIRE(curve.TryAddKey(0.0f, 0.25f) && curve.TryAddKey(1.0f, 0.25f) &&
                    curves.TryPushBack(Move(curve)));
        }

        condition = Param("Condition", AnimationValueType::Bool, Slot::FromBool(true));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationSelectByBoolNodeKey, {2, 3},
                     {condition, t.Constant(seconds), t.Constant(seconds)});
        const Array<uint8> blend = SelectBlend(*this, mode, easing);
        Properties<AnimationSelectByBoolProperties>(
            [&](NodePropertyWriter& writer) noexcept { return WriteBlend(writer, blend); });
        PlayOptions options;
        options.loop = false;
        (void)PlayClip(0, options);
        (void)PlayClip(1);
        started = Start();
        CHECK(started);
    }

    float Select(bool value, double seconds) noexcept {
        Set(condition, Slot::FromBool(value));
        return Slide(seconds);
    }

    AnimationValueRef condition;
    bool started = false;
};

TEST(AnimationGraphSelect_BlendsOverTheDuration) {
    BoolScene scene(1.0f, AnimationSelectUpdateMode::WhenRelevant, BlendEasing::Linear, true);
    REQUIRE(scene.started);
    // 처음 갱신은 기다리지 않는다.
    CHECK(scene.Select(true, 0.0) == 8.0f);
    // 바뀐 갱신에서도 시간이 흐른다.
    CHECK(Near(scene.Select(false, 0.25), 6.0f, PlayTolerance));
    // 되돌리면 남은 만큼(0.25초)만 걸린다.
    CHECK(Near(scene.Select(true, 0.125), 7.0f, PlayTolerance));
    CHECK(scene.Select(true, 0.125) == 8.0f);
    CHECK(scene.Select(false, 1.0) == 0.0f);
    // 되돌린 뒤의 첫 갱신도 기다리지 않는다.
    scene.graph->Reset();
    CHECK(scene.Select(true, 0.1) == 8.0f);
}

TEST(AnimationGraphSelect_DurationOfZeroOrLess) {
    for (const float seconds : {0.0f, -3.0f}) {
        BoolScene scene(seconds, AnimationSelectUpdateMode::WhenRelevant, BlendEasing::Linear,
                        true);
        REQUIRE(scene.started);
        CHECK(scene.Select(true, 0.1) == 8.0f);
        CHECK(scene.Select(false, 0.0) == 0.0f);
    }
}

TEST(AnimationGraphSelect_UsesTheCustomCurve) {
    BoolScene scene(1.0f, AnimationSelectUpdateMode::WhenRelevant, BlendEasing::Custom, true);
    REQUIRE(scene.started);
    CHECK(scene.Select(false, 0.1) == 0.0f);
    // 곡선이 늘 0.25를 준다.
    CHECK(Near(scene.Select(true, 0.5), 2.0f, PlayTolerance));
    CHECK(Near(scene.Select(true, 0.25), 2.0f, PlayTolerance));
    CHECK(scene.Select(true, 0.25) == 8.0f);
}

TEST(AnimationGraphSelect_CustomCurveNeedsKeys) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(8.0f) && scene.AddHold(0.0f) &&
            scene.curves.TryPushBack(TangentCurve(scene.Memory())));
    const AnimationValueRef one = scene.t.Constant(1.0f);
    const AnimationValueRef condition =
        scene.Param("Condition", AnimationValueType::Bool, Slot::FromBool(true));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationSelectByBoolNodeKey, {2, 3}, {condition, one, one});
    const Array<uint8> blend =
        SelectBlend(scene, AnimationSelectUpdateMode::WhenRelevant, BlendEasing::Custom);
    scene.Properties<AnimationSelectByBoolProperties>(
        [&](NodePropertyWriter& writer) noexcept { return WriteBlend(writer, blend); });
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    const auto binding = scene.Bind(scene.Memory());
    REQUIRE(binding);
    AnimationGraphInstance instance(scene.Memory());
    const auto made = instance.Initialize(binding.Value());
    CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
}

// 0.25를 재생하고 0.25 동안 고르지 않았다가 다시 골라 0.125를 더 재생한 시간이다.
float TimeAfterReturning(AnimationSelectUpdateMode mode) noexcept {
    BoolScene scene(0.0f, mode);
    if (!Must(scene.started)) {
        return -1.0f;
    }

    CHECK(Near(scene.Select(true, 0.25), 2.0f, PlayTolerance));
    CHECK(scene.Select(false, 0.25) == 0.0f);
    return scene.Select(true, 0.125) / 8.0f;
}

TEST(AnimationGraphSelect_UpdateModes) {
    CHECK(Near(TimeAfterReturning(AnimationSelectUpdateMode::WhenRelevant), 0.375f, PlayTolerance));
    CHECK(Near(TimeAfterReturning(AnimationSelectUpdateMode::ResetOnActivate), 0.125f,
               PlayTolerance));
    CHECK(Near(TimeAfterReturning(AnimationSelectUpdateMode::Always), 0.625f, PlayTolerance));
}

TEST(AnimationGraphSelect_ReturningDuringTheBlendDoesNotReset) {
    BoolScene scene(1.0f, AnimationSelectUpdateMode::ResetOnActivate);
    REQUIRE(scene.started);
    CHECK(Near(scene.Select(true, 0.25), 2.0f, PlayTolerance));
    (void)scene.Select(false, 0.25);
    // 아직 보이므로 0.75까지 이어 간다. 남은 0.25초 뒤에는 모두 돌아온다.
    CHECK(Near(scene.Select(true, 0.25), 6.0f, PlayTolerance));
}

// 자세 0, 10, 30 가운데 번호로 고른다.
struct IntScene : PlayScene {
    explicit IntScene(float seconds) noexcept {
        REQUIRE(ready && AddHold(0.0f) && AddHold(10.0f) && AddHold(30.0f));
        index = Param("Index", AnimationValueType::Int, Slot::FromInt(0));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        const AnimationValueRef duration = t.Constant(seconds);
        (void)t.Pose(AnimationSelectByIntNodeKey, {2, 3, 4}, {index, duration, duration, duration});
        const Array<uint8> blend = SelectBlend(*this, AnimationSelectUpdateMode::WhenRelevant);
        Properties<AnimationSelectByIntProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteInteger("inputCount", 3) && WriteBlend(writer, blend);
        });
        for (uint32 clip = 0; clip < 3; ++clip) {
            (void)PlayClip(clip);
        }

        started = Start();
        CHECK(started);
    }

    float Select(int32 value, double seconds) noexcept {
        Set(index, Slot::FromInt(value));
        return Slide(seconds);
    }

    AnimationValueRef index;
    bool started = false;
};

TEST(AnimationGraphSelect_IndexIsClamped) {
    IntScene scene(0.0f);
    REQUIRE(scene.started);
    CHECK(scene.Select(1, 0.1) == 10.0f);
    CHECK(scene.Select(99, 0.1) == 30.0f);
    CHECK(scene.Select(-4, 0.1) == 0.0f);
}

TEST(AnimationGraphSelect_ChangingAgainDuringTheBlend) {
    IntScene scene(1.0f);
    REQUIRE(scene.started);
    CHECK(scene.Select(0, 0.1) == 0.0f);
    CHECK(Near(scene.Select(1, 0.5), 5.0f, PlayTolerance));
    // 셋이 0.25, 0.25, 0.5다.
    CHECK(Near(scene.Select(2, 0.5), 17.5f, PlayTolerance));
    CHECK(scene.Select(2, 0.5) == 30.0f);
}

TEST(AnimationGraphSelect_ByName) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(10.0f) && scene.AddHold(30.0f));
    const AnimationValueRef value =
        scene.Param("Gait", AnimationValueType::Name, Slot::FromName(scene.N("Run")));
    const AnimationValueRef now = scene.t.Constant(0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationSelectByNameNodeKey, {2, 3, 4}, {value, now, now, now});
    const Array<uint8> blend = SelectBlend(scene, AnimationSelectUpdateMode::WhenRelevant);
    scene.Properties<AnimationSelectByNameProperties>([&](NodePropertyWriter& writer) noexcept {
        const StringView names[] = {"Walk", "Run"};
        return writer.WriteTextArray("names", names) && WriteBlend(writer, blend);
    });
    for (uint32 clip = 0; clip < 3; ++clip) {
        (void)scene.PlayClip(clip);
    }

    REQUIRE(scene.Start());
    CHECK(scene.Slide(0.1) == 30.0f);
    // 대소문자를 가리지 않는다.
    scene.Set(value, Slot::FromName(scene.N("walk")));
    CHECK(scene.Slide(0.1) == 10.0f);
    scene.Set(value, Slot::FromName(scene.N("Crawl")));
    CHECK(scene.Slide(0.1) == 0.0f);
    scene.Set(value, Slot::FromName(Name()));
    CHECK(scene.Slide(0.1) == 0.0f);
}

TEST(AnimationGraphSelect_NamesMustDiffer) {
    // 대소문자만 다른 이름도 같은 이름이다.
    for (const StringView second : {StringView("walk"), StringView()}) {
        PlayScene scene;
        REQUIRE(scene.ready && scene.AddHold(0.0f));
        const AnimationValueRef value =
            scene.Param("Gait", AnimationValueType::Name, Slot::FromName(Name()));
        const AnimationValueRef now = scene.t.Constant(0.0f);
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.t.Pose(AnimationSelectByNameNodeKey, {2, 3, 4}, {value, now, now, now});
        scene.Properties<AnimationSelectByNameProperties>([&](NodePropertyWriter& writer) noexcept {
            const StringView names[] = {"Walk", second};
            return writer.WriteTextArray("names", names);
        });
        for (uint32 input = 0; input < 3; ++input) {
            (void)scene.PlayClip(0);
        }

        const auto bound = scene.Bind(scene.Memory());
        CHECK(!bound && bound.Error() == ErrorCode::CorruptData);
    }
}

} // namespace animation_graph_select_tests
