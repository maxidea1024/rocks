#include "CompositionDraftTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 이벤트 초안 시험이다(Docs/Design/AnimationComposition 13.13·13.16.11절): 넣기와 옮기기, 구간의
// 끝, 안쪽 번호, 트랙의 넣기와 지우기, 트랙 만들기, 끝에 맞추기, 정렬.
using namespace rocks;
namespace animation_event_draft_tests_file {

#if ROCKS_WITH_EDITOR_DATA

using namespace rocks::composition_draft_test;

namespace {

ClipEvent MakeEvent(float time, float duration, int32 track) noexcept {
    ClipEvent event;
    event.time = time;
    event.duration = duration;
    event.track = track;
    return event;
}

// 옮길 목록을 span으로 만든다. 부르는 식이 끝날 때까지 산다.
Span<const AnimationEventMove> Moves(std::initializer_list<AnimationEventMove> moves) noexcept {
    return Span<const AnimationEventMove>(moves.begin(), moves.size());
}

struct EventScene {
    EventScene() noexcept : draft(allocator) {
        ready = names.Initialize().IsOk();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // 트랙 셋에 이벤트 넷을 둔다.
    bool Fill() noexcept {
        const Name tracks[] = {N("A"), N("B"), N("C")};
        const ClipEvent events[] = {MakeEvent(0.25f, 0.0f, 0), MakeEvent(0.5f, 0.25f, 1),
                                    MakeEvent(0.75f, 0.0f, 2), MakeEvent(1.0f, 0.0f, 1)};
        return draft.Read(Span<const ClipEvent>(events, 4), Span<const Name>(tracks, 3)).IsOk();
    }

    SystemAllocator allocator;
    NamePool names{allocator};
    AnimationEventDraft draft;
    bool ready = false;
};

} // namespace

// 넣기와 바꾸기는 잘못된 값을 거절하고 그대로 둔다.
TEST(AnimationEventDraft_RejectsBadValues) {
    EventScene scene;
    REQUIRE(scene.ready && scene.Fill());
    const float nan = static_cast<float>(platform::PlatformMath::QuietNaN<double>());
    CHECK(scene.draft.AddEvent(MakeEvent(nan, 0.0f, 0)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.AddEvent(MakeEvent(-1.0f, 0.0f, 0)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.AddEvent(MakeEvent(0.0f, -1.0f, 0)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.AddEvent(MakeEvent(0.0f, 0.0f, 3)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.AddEvent(MakeEvent(0.0f, 0.0f, -1)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.SetEvent(4, MakeEvent(0.0f, 0.0f, 0)).Error() == ErrorCode::InvalidArgument);
    const uint32 missing[] = {4};
    CHECK(scene.draft.RemoveEvents(Indices(missing)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.MoveEvents(Moves({{4, 0}}), 0.1, 4.0).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.MoveEvents(Moves({{0, 0}}), nan, 4.0).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.Events().Size() == 4 && scene.draft.Events()[0].time == 0.25f);

    auto added = scene.draft.AddEvent(MakeEvent(2.0f, 0.5f, 2));
    REQUIRE(added && added.Value() == 4);
    REQUIRE(scene.draft.SetEvent(0, MakeEvent(0.125f, 0.0f, 1)));
    CHECK(scene.draft.Events()[0].time == 0.125f && scene.draft.Events()[0].track == 1);
}

// 그대로 둔 칸은 틀려 있어도 받는다. 틀린 칸이 둘인 이벤트를 한 칸씩 고칠 수 있다.
TEST(AnimationEventDraft_RepairsOneFieldAtATime) {
    EventScene scene;
    const Name tracks[] = {scene.N("A")};
    const float nan = static_cast<float>(platform::PlatformMath::QuietNaN<double>());
    const ClipEvent broken[] = {MakeEvent(-1.0f, nan, 7)};
    REQUIRE(scene.ready &&
            scene.draft.Read(Span<const ClipEvent>(broken, 1), Span<const Name>(tracks, 1)));
    ClipEvent value = MakeEvent(-1.0f, nan, 7);
    value.triggerChance = 0.5f;
    REQUIRE(scene.draft.SetEvent(0, value));
    CHECK(scene.draft.Events()[0].triggerChance == 0.5f);
    value.time = -2.0f;
    CHECK(scene.draft.SetEvent(0, value).Error() == ErrorCode::InvalidArgument);
    value.time = 0.5f;
    REQUIRE(scene.draft.SetEvent(0, value));
    value.track = 8;
    CHECK(scene.draft.SetEvent(0, value).Error() == ErrorCode::InvalidArgument);
    value.track = 0;
    REQUIRE(scene.draft.SetEvent(0, value));
    value.duration = 0.25f;
    REQUIRE(scene.draft.SetEvent(0, value));
    CHECK(scene.draft.Events()[0].time == 0.5f && scene.draft.Events()[0].duration == 0.25f &&
          scene.draft.Events()[0].track == 0);
}

// 여럿을 옮기면 서로의 간격과 구간의 길이를 지킨 채 0초와 끝에서 함께 멈춘다. 트랙은 이벤트마다
// 다르다. 같은 이벤트를 두 번 주어도 한 번만 옮긴다.
TEST(AnimationEventDraft_MovesTogether) {
    EventScene scene;
    REQUIRE(scene.ready && scene.Fill());
    const auto isAt = [&](uint32 index, float time, int32 track) noexcept {
        const ClipEvent& event = scene.draft.Events()[index];
        return event.time == time && event.track == track;
    };

    REQUIRE(scene.draft.MoveEvents(Moves({{1, 0}, {2, 1}, {1, 2}}), 0.5, 4.0));
    CHECK(isAt(1, 1.0f, 0) && isAt(2, 1.25f, 1) && scene.draft.Events()[1].duration == 0.25f);
    // 앞으로는 먼저 놓인 것이 0초에 닿을 때까지다.
    REQUIRE(scene.draft.MoveEvents(Moves({{1, 0}, {2, 2}}), -9.0, 4.0));
    CHECK(isAt(1, 0.0f, 0) && isAt(2, 0.25f, 2));
    // 뒤로는 구간의 끝이나 시점이 길이에 닿을 때까지다.
    REQUIRE(scene.draft.MoveEvents(Moves({{1, 1}, {2, 2}}), 9.0, 2.0));
    CHECK(isAt(1, 1.75f, 1) && isAt(2, 2.0f, 2) && scene.draft.Events()[1].duration == 0.25f);
    REQUIRE(scene.draft.MoveEvents(Moves({{1, 1}}), 0.5, 0.0));
    CHECK(isAt(1, 2.25f, 1) && isAt(0, 0.25f, 0) && isAt(3, 1.0f, 1));

    const float nan = static_cast<float>(platform::PlatformMath::QuietNaN<double>());
    CHECK(scene.draft.MoveEvents(Moves({{0, 1}, {1, 3}}), 0.5, 4.0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.draft.MoveEvents(Moves({{0, 1}}), 0.5, nan).Error() == ErrorCode::InvalidArgument);
    CHECK(isAt(0, 0.25f, 0) && isAt(1, 2.25f, 1));
    CHECK(scene.draft.MoveEvents({}, 0.5, 4.0));
}

// 이미 밖에 있는 것은 더 나가지 않는다. 시간을 옮기지 않으면 그대로다.
TEST(AnimationEventDraft_MovesEventsOutside) {
    EventScene scene;
    const ClipEvent broken[] = {MakeEvent(-1.0f, 0.0f, 0), MakeEvent(2.0f, 1.0f, 0)};
    REQUIRE(scene.ready && scene.draft.Read(Span<const ClipEvent>(broken, 2), {}));
    const auto timesAre = [&](float a, float b) noexcept {
        return scene.draft.Events()[0].time == a && scene.draft.Events()[1].time == b;
    };

    REQUIRE(scene.draft.MoveEvents(Moves({{0, 0}, {1, 1}}), 0.0, 1.0));
    CHECK(timesAre(-1.0f, 2.0f) && scene.draft.Events()[1].track == 1);
    REQUIRE(scene.draft.MoveEvents(Moves({{0, 0}, {1, 1}}), -0.5, 1.0));
    CHECK(timesAre(-1.0f, 2.0f));
    REQUIRE(scene.draft.MoveEvents(Moves({{0, 0}, {1, 1}}), 0.5, 1.0));
    CHECK(timesAre(-1.0f, 2.0f));
    // 안쪽으로는 옮긴다.
    REQUIRE(scene.draft.MoveEvents(Moves({{1, 1}}), -1.5, 1.0));
    CHECK(timesAre(-1.0f, 0.5f));
    REQUIRE(scene.draft.MoveEvents(Moves({{0, 0}}), 1.5, 1.0));
    CHECK(timesAre(0.5f, 0.5f));
}

// 구간의 한쪽 끝을 옮기면 다른 끝은 그대로다. 0초, 길이, 한 프레임에서 멈춘다.
TEST(AnimationEventDraft_TrimsRangedEvents) {
    EventScene scene;
    REQUIRE(scene.ready);
    const ClipEvent events[] = {MakeEvent(0.5f, 0.5f, 0), MakeEvent(0.5f, 0.0078125f, 0),
                                MakeEvent(0.5f, 0.0f, 0), MakeEvent(1.5f, 1.0f, 0)};
    const AnimationEventLimits limits{.length = 2.0, .frame = Frame};
    const auto read = [&]() noexcept {
        return scene.draft.Read(Span<const ClipEvent>(events, 4), {}).IsOk();
    };
    const auto isAt = [&](uint32 index, float time, float duration) noexcept {
        const ClipEvent& event = scene.draft.Events()[index];
        return event.time == time && event.duration == duration;
    };

    REQUIRE(read());
    REQUIRE(scene.draft.TrimEvent(0, AnimationEventEdge::Start, 0.25, limits));
    CHECK(isAt(0, 0.75f, 0.25f));
    REQUIRE(scene.draft.TrimEvent(0, AnimationEventEdge::Start, 5.0, limits));
    CHECK(isAt(0, 0.96875f, 0.03125f));
    REQUIRE(scene.draft.TrimEvent(0, AnimationEventEdge::Start, -5.0, limits));
    CHECK(isAt(0, 0.0f, 1.0f));
    REQUIRE(scene.draft.TrimEvent(0, AnimationEventEdge::End, 5.0, limits));
    CHECK(isAt(0, 0.0f, 2.0f));
    REQUIRE(scene.draft.TrimEvent(0, AnimationEventEdge::End, -5.0, limits));
    CHECK(isAt(0, 0.0f, 0.03125f));

    // 한 프레임보다 짧던 구간은 그 길이까지 줄고, 옮기지 않으면 그대로다.
    REQUIRE(scene.draft.TrimEvent(1, AnimationEventEdge::End, 0.0, limits));
    CHECK(isAt(1, 0.5f, 0.0078125f));
    REQUIRE(scene.draft.TrimEvent(1, AnimationEventEdge::End, -1.0, limits));
    CHECK(isAt(1, 0.5f, 0.0078125f));
    // 이미 길이를 넘은 끝은 더 나가지 않는다.
    REQUIRE(scene.draft.TrimEvent(3, AnimationEventEdge::End, 1.0, limits));
    CHECK(isAt(3, 1.5f, 1.0f));
    REQUIRE(
        scene.draft.TrimEvent(3, AnimationEventEdge::End, 1.0, {.length = 0.0, .frame = Frame}));
    CHECK(isAt(3, 1.5f, 2.0f));

    CHECK(scene.draft.TrimEvent(2, AnimationEventEdge::End, 0.5, limits).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.draft.TrimEvent(4, AnimationEventEdge::End, 0.5, limits).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.draft.TrimEvent(0, AnimationEventEdge::End, 0.5, {}).Error() ==
          ErrorCode::InvalidArgument);
}

// 길이를 치면 같은 한도로 자른다. 0이어도 구간으로 남는다.
TEST(AnimationEventDraft_SetsDuration) {
    EventScene scene;
    REQUIRE(scene.ready && scene.Fill());
    const AnimationEventLimits limits{.length = 2.0, .frame = Frame};
    const auto durationIs = [&](float duration) noexcept {
        return scene.draft.Events()[1].duration == duration;
    };

    REQUIRE(scene.draft.SetDuration(1, 0.75, limits));
    CHECK(durationIs(0.75f));
    REQUIRE(scene.draft.SetDuration(1, 9.0, limits));
    CHECK(durationIs(1.5f));
    REQUIRE(scene.draft.SetDuration(1, 0.0, limits));
    CHECK(durationIs(0.03125f));
    CHECK(scene.draft.SetDuration(1, -1.0, limits).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.SetDuration(0, 1.0, limits).Error() == ErrorCode::InvalidArgument);
    CHECK(durationIs(0.03125f));
}

// 안쪽 번호는 정렬, 지우기, 뜨기에도 같은 것을 가리킨다. 지운 번호를 다시 쓰지 않는다.
TEST(AnimationEventDraft_KeepsIds) {
    constexpr uint32 NoId = AnimationEventDraft::NoId;
    EventScene scene;
    REQUIRE(scene.ready && scene.Fill());
    AnimationEventDraft& draft = scene.draft;
    CHECK(draft.EventId(0) == 0 && draft.EventId(3) == 3 && draft.EventId(4) == NoId);
    CHECK(draft.TrackId(2) == 2 && draft.TrackId(3) == NoId);

    REQUIRE(draft.MoveEvents(Moves({{0, 0}}), 0.625, 4.0));
    draft.Sort();
    CHECK(draft.EventId(0) == 1 && draft.EventId(1) == 2 && draft.EventId(2) == 0 &&
          draft.EventId(3) == 3 && draft.Events()[2].time == 0.875f);
    const uint32 last[] = {3, 0};
    REQUIRE(draft.RemoveEvents(Indices(last)) && draft.AddEvent(MakeEvent(0.0f, 0.0f, 0)));
    CHECK(draft.EventId(0) == 2 && draft.EventId(1) == 0 && draft.EventId(2) == 4);

    REQUIRE(draft.RemoveTrack(2) && draft.InsertTrack(0, scene.N("New")));
    CHECK(draft.TrackId(0) == 3 && draft.TrackId(1) == 0 && draft.TrackId(2) == 1);
    AnimationEventDraft copy(scene.allocator);
    REQUIRE(copy.CopyFrom(draft));
    CHECK(copy.EventId(2) == 4 && copy.TrackId(0) == 3 && copy.Events().Size() == 3);
    REQUIRE(copy.AddEvent(MakeEvent(0.0f, 0.0f, 0)) && copy.AddTrack(scene.N("Next")));
    CHECK(copy.EventId(3) == 5 && copy.TrackId(3) == 4 && draft.EventId(3) == NoId);
}

TEST(AnimationEventDraft_RemovesEvents) {
    EventScene scene;
    REQUIRE(scene.ready && scene.Fill());
    const uint32 some[] = {2, 0};
    REQUIRE(scene.draft.RemoveEvents(Indices(some)));
    REQUIRE(scene.draft.Events().Size() == 2);
    CHECK(scene.draft.Events()[0].time == 0.5f && scene.draft.Events()[1].time == 1.0f);
}

// 트랙을 넣으면 그 자리부터 한 줄 내려가고, 지우면 그 이벤트가 바로 윗줄(첫 줄이면 아랫줄)로 간다.
TEST(AnimationEventDraft_Tracks) {
    EventScene scene;
    REQUIRE(scene.ready && scene.Fill());
    const auto tracksAre = [&](int32 a, int32 b, int32 c, int32 d) noexcept {
        const Span<const ClipEvent> events = scene.draft.Events();
        return events[0].track == a && events[1].track == b && events[2].track == c &&
               events[3].track == d;
    };

    REQUIRE(scene.draft.InsertTrack(1, scene.N("New")));
    CHECK(scene.draft.Tracks().Size() == 4 && scene.draft.Tracks()[1] == scene.N("New"));
    CHECK(tracksAre(0, 2, 3, 2));
    REQUIRE(scene.draft.RemoveTrack(2));
    CHECK(tracksAre(0, 1, 2, 1));
    REQUIRE(scene.draft.RemoveTrack(0));
    CHECK(tracksAre(0, 0, 1, 0));
    REQUIRE(scene.draft.RenameTrack(1, scene.N("Last")));
    CHECK(scene.draft.Tracks()[1] == scene.N("Last"));
    CHECK(scene.draft.InsertTrack(3, scene.N("X")).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.InsertTrack(0, Name{}).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.RenameTrack(2, scene.N("X")).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.draft.RemoveTrack(1));
    CHECK(scene.draft.RemoveTrack(0).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.Tracks().Size() == 1 && tracksAre(0, 0, 0, 0));
}

// 트랙이 없는 에셋: 가장 큰 번호까지 만들고, 있으면 건드리지 않는다. 터무니없는 번호는 세지 않고,
// 그 이벤트는 옮기면 고쳐진다.
TEST(AnimationEventDraft_EnsureTracks) {
    EventScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.draft.EnsureTracks(scene.names));
    REQUIRE(scene.draft.Tracks().Size() == 1);
    CHECK(scene.draft.Tracks()[0] == scene.N("1"));

    const ClipEvent events[] = {MakeEvent(0.0f, 0.0f, 10), MakeEvent(0.5f, 0.0f, 3)};
    REQUIRE(scene.draft.Read(Span<const ClipEvent>(events, 2), {}));
    CHECK(scene.draft.InsertTrack(0, scene.N("X")).Error() == ErrorCode::NotReady);
    REQUIRE(scene.draft.EnsureTracks(scene.names));
    REQUIRE(scene.draft.Tracks().Size() == 11);
    CHECK(scene.draft.Tracks()[9] == scene.N("10") && scene.draft.Tracks()[10] == scene.N("11"));
    REQUIRE(scene.draft.RenameTrack(0, scene.N("Keep")));
    REQUIRE(scene.draft.EnsureTracks(scene.names));
    CHECK(scene.draft.Tracks()[0] == scene.N("Keep"));

    const ClipEvent wild[] = {MakeEvent(0.0f, 0.0f, 2000000000), MakeEvent(0.5f, 0.0f, 1),
                              MakeEvent(0.5f, 0.0f, -3)};
    REQUIRE(scene.draft.Read(Span<const ClipEvent>(wild, 3), {}));
    REQUIRE(scene.draft.EnsureTracks(scene.names));
    CHECK(scene.draft.Tracks().Size() == 2 && scene.draft.Events()[0].track == 2000000000);
    REQUIRE(scene.draft.MoveEvents(Moves({{0, 1}, {2, 0}}), 0.0, 4.0));
    CHECK(scene.draft.Events()[0].track == 1 && scene.draft.Events()[2].track == 0);
}

// 새 트랙의 이름은 쓰지 않는 가장 작은 수다.
TEST(AnimationEventDraft_NamesNewTracks) {
    EventScene scene;
    REQUIRE(scene.ready && scene.draft.EnsureTracks(scene.names));
    REQUIRE(scene.draft.AddTrack(scene.N("3")) && scene.draft.AddTrack(scene.N("Steps")));
    auto name = scene.draft.NewTrackName(scene.names);
    REQUIRE(name && name.Value() == scene.N("2"));
    const auto added = scene.draft.AddTrack(name.Value());
    REQUIRE(added && added.Value() == 3 && scene.draft.Tracks()[3] == scene.N("2"));
    name = scene.draft.NewTrackName(scene.names);
    CHECK(name && name.Value() == scene.N("4"));
}

// 끝을 넘은 것만 맞춘다. 구간은 구간으로 남고, 두 번 불러도 같다.
TEST(AnimationEventDraft_FitsToLength) {
    EventScene scene;
    REQUIRE(scene.ready);
    const ClipEvent events[] = {MakeEvent(0.5f, 0.0f, 0),       MakeEvent(3.0f, 0.0f, 0),
                                MakeEvent(0.5f, 2.0f, 0),       MakeEvent(3.0f, 1.0f, 0),
                                MakeEvent(3.0f, 0.0078125f, 0), MakeEvent(0.5f, 0.5f, 0)};
    REQUIRE(scene.draft.Read(Span<const ClipEvent>(events, 6), {}));
    scene.draft.FitToLength(0.0, Frame);
    CHECK(scene.draft.Events()[1].time == 3.0f);
    for (uint32 pass = 0; pass < 2; ++pass) {
        scene.draft.FitToLength(1.0, Frame);
        const Span<const ClipEvent> fitted = scene.draft.Events();
        CHECK(fitted[0].time == 0.5f && fitted[0].duration == 0.0f);
        CHECK(fitted[1].time == 1.0f && fitted[1].duration == 0.0f);
        CHECK(fitted[2].time == 0.5f && fitted[2].duration == 0.5f);
        CHECK(fitted[3].time == 0.96875f && fitted[3].duration == 0.03125f);
        // 한 프레임보다 짧던 구간은 그 길이를 지킨다.
        CHECK(fitted[4].time == 0.9921875f && fitted[4].duration == 0.0078125f);
        CHECK(fitted[5].time == 0.5f && fitted[5].duration == 0.5f);
    }

    // 전체가 한 프레임보다 짧으면 0초부터 끝까지다.
    scene.draft.FitToLength(0.015625, Frame);
    CHECK(scene.draft.Events()[3].time == 0.0f && scene.draft.Events()[3].duration == 0.015625f);
}

// 유한하지 않은 값은 사용자가 고칠 때까지 남는다.
TEST(AnimationEventDraft_FitKeepsNumbersToRepair) {
    EventScene scene;
    REQUIRE(scene.ready);
    constexpr float Infinite = platform::PlatformMath::Infinity<float>();
    const ClipEvent events[] = {MakeEvent(Infinite, 0.0f, 0), MakeEvent(0.5f, Infinite, 0),
                                MakeEvent(3.0f, 0.0f, 0)};
    REQUIRE(scene.draft.Read(Span<const ClipEvent>(events, 3), {}));
    scene.draft.FitToLength(1.0, Frame);
    const Span<const ClipEvent> fitted = scene.draft.Events();
    CHECK(fitted[0].time == Infinite && fitted[0].duration == 0.0f);
    CHECK(fitted[1].time == 0.5f && fitted[1].duration == Infinite);
    CHECK(fitted[2].time == 1.0f);
}

TEST(AnimationEventDraft_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    AnimationEventDraft draft(failing);
    const ClipEvent events[] = {MakeEvent(0.0f, 0.0f, 0), MakeEvent(0.5f, 0.0f, 1)};
    REQUIRE(draft.Read(Span<const ClipEvent>(events, 2), {}));
    failing.FailFromAttempt(1);
    CHECK(draft.EnsureTracks(names).Error() == ErrorCode::OutOfMemory);
    CHECK(draft.Read(Span<const ClipEvent>(events, 1), {}).Error() == ErrorCode::OutOfMemory);
    CHECK(draft.Events().Size() == 2 && draft.Tracks().IsEmpty());
    failing.DisableFailure();
    CHECK(draft.EnsureTracks(names));
    CHECK(draft.Tracks().Size() == 2);

    // 자리가 남아 있으면 할당하지 않으므로 넣을 때마다 처음부터 실패시키고 실패할 때까지 넣는다.
    const Name line = draft.Tracks()[0];
    failing.FailFromAttempt(1);
    usize count = draft.Events().Size();
    while (draft.AddEvent(MakeEvent(0.0f, 0.0f, 0))) {
        ++count;
    }

    CHECK(draft.Events().Size() == count);
    count = draft.Tracks().Size();
    while (draft.InsertTrack(0, line)) {
        ++count;
    }

    CHECK(draft.Tracks().Size() == count);
    // 넣지 못했으면 이벤트도 내려가지 않는다.
    const int32 top = draft.Events()[0].track;
    CHECK(draft.InsertTrack(0, line).Error() == ErrorCode::OutOfMemory);
    CHECK(draft.Events()[0].track == top);
    failing.DisableFailure();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_event_draft_tests_file
