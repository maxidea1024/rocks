#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <AnimationRuntime/RootMotion.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include "BlendPlayerTestSupport.h"

#include <Base/InitializerList.h>

// 지나간 구간(ClipTravel)으로 이벤트와 root motion을 뽑는
// 시험이다(Docs/Design/AnimationRuntime 6.2, 8.1절). 시간은 모두 이진 소수라 이동량을 받는 함수와
// 결과가 같다.
namespace rocks::test {
namespace clip_travel_tests_file {

struct Case {
    double start;
    double move;
    ClipTravel travel;
};

constexpr double Length = 2.0;
constexpr Case Cases[] = {
    {0.25, 0.5, {0.25, 0.75, 0}}, {0.75, -0.5, {0.75, 0.25, 0}},  {0.5, 0.0, {0.5, 0.5, 0}},
    {1.75, 0.5, {1.75, 0.25, 1}}, {0.25, -0.5, {0.25, 1.75, -1}}, {0.5, 6.5, {0.5, 1.0, 3}},
    {0.5, -6.0, {0.5, 0.5, -3}},  {2.0, 0.25, {2.0, 0.25, 1}},    {0.0, -0.25, {0.0, 1.75, -1}},
    {0.0, 2.0, {0.0, 2.0, 0}},    {2.0, -2.0, {2.0, 0.0, 0}},
};

TEST(ClipTravel_Events) {
    SystemAllocator allocator;
    Array<ClipEvent> events(allocator);
    for (const float time : {0.0f, 0.25f, 0.5f, 1.0f, 1.75f, 2.0f}) {
        ClipEvent event;
        event.time = time;
        REQUIRE(events.TryPushBack(Move(event)));
    }

    ClipEvent state;
    state.time = 0.25f;
    state.duration = 0.5f;
    REQUIRE(events.TryPushBack(Move(state)));
    Array<ClipEventHit> moved(allocator);
    Array<ClipEventHit> traveled(allocator);
    for (const Case& entry : Cases) {
        moved.Clear();
        traveled.Clear();
        // 이동량을 받는 함수는 앞으로 두 바퀴 이상 돌면 마지막 조각을 빼먹는다(UE와 같다). 아래에서
        // 따로 본다.
        if (entry.travel.loops > 1) {
            continue;
        }

        REQUIRE(ExtractClipEvents(events.View(), static_cast<float>(Length),
                                  static_cast<float>(entry.start), static_cast<float>(entry.move),
                                  true, moved));
        REQUIRE(
            ExtractClipEvents(events.View(), static_cast<float>(Length), entry.travel, traveled));
        REQUIRE(moved.Size() == traveled.Size());
        for (usize index = 0; index < moved.Size(); ++index) {
            CHECK(moved[index].eventIndex == traveled[index].eventIndex &&
                  moved[index].reachedEnd == traveled[index].reachedEnd);
        }
    }

    // 0.5초부터 끝까지 넷, 온전한 두 바퀴에 일곱씩, 처음부터 1초까지 다섯이다.
    traveled.Clear();
    REQUIRE(ExtractClipEvents(events.View(), static_cast<float>(Length), {0.5, 1.0, 3}, traveled));
    CHECK(traveled.Size() == 4 + 2 * 7 + 5);

    traveled.Clear();
    REQUIRE(ExtractClipEvents(events.View(), 0.0f, {0.0, 0.0, 1}, traveled));
    REQUIRE(ExtractClipEvents({}, 1.0f, {0.0, 1.0, 1}, traveled));
    CHECK(traveled.IsEmpty());
}

TEST(ClipTravel_RootMotion) {
    blend_player_fixture::BlendPlayerScene scene;
    REQUIRE(scene.AddClip(FrameRate::TryCreate(1, 2).Value(), blend_player_fixture::Root,
                          Vec3::Zero(), Vec3(8.0f, 2.0f, 0.0f),
                          Quat::FromUnitAxisAngle(Vec3::Up(), 0.5f)) &&
            scene.AddSample(0) && scene.Start());
    const ClipPlayback& playback = scene.data.clips[0].data->playback;
    REQUIRE(playback.Length() == Length);
    for (const Case& entry : Cases) {
        ClipPoseContext context;
        context.seconds = entry.start;
        const Transform3f moved =
            ExtractRootMotion(scene.bindings[0], playback, context, entry.move, true);
        context.seconds = 0.0;
        const Transform3f traveled =
            ExtractRootMotion(scene.bindings[0], playback, context, entry.travel);
        CHECK(Near(moved.translation.x, traveled.translation.x, 1.0e-4f) &&
              Near(moved.translation.y, traveled.translation.y, 1.0e-4f) &&
              Near(moved.rotation.z, traveled.rotation.z, 1.0e-5f) &&
              Near(moved.rotation.w, traveled.rotation.w, 1.0e-5f));
        CHECK(entry.travel.Moved() == (entry.move != 0.0));
    }
}

// 반복하면 넘어간 바퀴를 세고, 아니면 끝에서 자른다.
TEST(ClipTravel_Move) {
    const auto same = [](const ClipTravel& actual, const ClipTravel& expected) noexcept {
        return actual.startSeconds == expected.startSeconds &&
               actual.endSeconds == expected.endSeconds && actual.loops == expected.loops;
    };
    for (const Case& entry : Cases) {
        CHECK(same(MoveClipTime(entry.start, entry.move, Length, true), entry.travel));
        const double end = math::Clamp(entry.start + entry.move, 0.0, Length);
        CHECK(same(MoveClipTime(entry.start, entry.move, Length, false), {entry.start, end, 0}));
    }

    CHECK(!MoveClipTime(0.0, 1.0, 0.0, true).Moved());
    constexpr double Far = 1.0e300;
    for (const double move : {Far, -Far}) {
        const ClipTravel travel = MoveClipTime(0.5, move, Length, true);
        CHECK(travel.loops == (move > 0.0 ? MaxClipTravelLoops : -MaxClipTravelLoops));
        CHECK(travel.endSeconds >= 0.0 && travel.endSeconds <= Length);
        CHECK(MoveClipTime(0.5, move, Length, false).endSeconds == (move > 0.0 ? Length : 0.0));
    }
}

// 반복이면 가까운 쪽으로 간다. 정확히 절반이면 곧바로 간다. 처음과 끝은 같은 자리다.
TEST(ClipTravel_To) {
    struct Target {
        double start;
        double end;
        ClipTravel travel;
    };

    constexpr Target Targets[] = {
        {0.5, 1.5, {0.5, 1.5, 0}},   {1.5, 0.5, {1.5, 0.5, 0}},    {0.25, 1.5, {0.25, 1.5, -1}},
        {1.5, 0.25, {1.5, 0.25, 1}}, {0.0, 1.75, {0.0, 1.75, -1}}, {2.0, 0.25, {2.0, 0.25, 1}},
        {0.0, 2.0, {2.0, 2.0, 0}},   {2.0, 0.0, {0.0, 0.0, 0}},    {0.5, 0.5, {0.5, 0.5, 0}},
    };
    const auto same = [](const ClipTravel& actual, const ClipTravel& expected) noexcept {
        return actual.startSeconds == expected.startSeconds &&
               actual.endSeconds == expected.endSeconds && actual.loops == expected.loops;
    };
    for (const Target& target : Targets) {
        CHECK(same(TravelClipTo(target.start, target.end, Length, true), target.travel));
        CHECK(same(TravelClipTo(target.start, target.end, Length, false),
                   {target.start, target.end, 0}));
    }

    CHECK(!TravelClipTo(0.0, 0.0, 0.0, true).Moved());
}

} // namespace clip_travel_tests_file
} // namespace rocks::test
