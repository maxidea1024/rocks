#include "CompositionDraftTestSupport.h"

#include <Base/Compiler.h>
#include <Platform/PlatformMath.h>

// 이벤트 초안 시험이다(Docs/Design/AnimationComposition 13.13절): 넣기와 옮기기, 트랙의 넣기와
// 지우기, 트랙 만들기, 끝에 맞추기, 정렬.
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
    CHECK(scene.draft.MoveEvents(Indices(missing), 0.1, 0).Error() == ErrorCode::InvalidArgument);
    const uint32 first[] = {0};
    CHECK(scene.draft.MoveEvents(Indices(first), nan, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.draft.Events().Size() == 4 && scene.draft.Events()[0].time == 0.25f);

    auto added = scene.draft.AddEvent(MakeEvent(2.0f, 0.5f, 2));
    REQUIRE(added && added.Value() == 4);
    REQUIRE(scene.draft.SetEvent(0, MakeEvent(0.125f, 0.0f, 1)));
    CHECK(scene.draft.Events()[0].time == 0.125f && scene.draft.Events()[0].track == 1);
}

// 여럿을 옮기면 서로의 간격을 지킨 채 0초와 있는 트랙 안에 멈춘다. 같은 번호를 두 번 주어도 한 번만
// 옮긴다.
TEST(AnimationEventDraft_MovesTogether) {
    EventScene scene;
    REQUIRE(scene.ready && scene.Fill());
    const uint32 pair[] = {1, 2, 1};
    REQUIRE(scene.draft.MoveEvents(Indices(pair), 0.5, -1));
    CHECK(scene.draft.Events()[1].time == 1.0f && scene.draft.Events()[1].track == 0);
    CHECK(scene.draft.Events()[2].time == 1.25f && scene.draft.Events()[2].track == 1);
    CHECK(scene.draft.Events()[1].duration == 0.25f);

    // 앞으로는 먼저 놓인 것이 0초에 닿을 때까지, 위로는 맨 윗줄에 닿을 때까지다.
    REQUIRE(scene.draft.MoveEvents(Indices(pair), -9.0, -5));
    CHECK(scene.draft.Events()[1].time == 0.0f && scene.draft.Events()[2].time == 0.25f);
    CHECK(scene.draft.Events()[1].track == 0 && scene.draft.Events()[2].track == 1);
    REQUIRE(scene.draft.MoveEvents(Indices(pair), 0.0, 5));
    CHECK(scene.draft.Events()[1].track == 1 && scene.draft.Events()[2].track == 2);
    CHECK(scene.draft.Events()[0].time == 0.25f && scene.draft.Events()[3].time == 1.0f);

    // 0초보다 앞에 있는 것이 섞여 있어도, 시간을 옮기지 않으면 그대로다. 앞으로는 더 가지 않는다.
    const ClipEvent broken[] = {MakeEvent(-1.0f, 0.0f, 0), MakeEvent(2.0f, 0.0f, 0)};
    const uint32 both[] = {0, 1};
    REQUIRE(scene.draft.Read(Span<const ClipEvent>(broken, 2), {}));
    REQUIRE(scene.draft.MoveEvents(Indices(both), 0.0, 1));
    CHECK(scene.draft.Events()[0].time == -1.0f && scene.draft.Events()[1].time == 2.0f &&
          scene.draft.Events()[1].track == 1);
    REQUIRE(scene.draft.MoveEvents(Indices(both), -0.5, 0));
    CHECK(scene.draft.Events()[0].time == -1.0f && scene.draft.Events()[1].time == 2.0f);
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

// 트랙이 없는 에셋: 가장 큰 번호까지 만들고, 있으면 건드리지 않고, 터무니없는 번호는 거절한다.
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

    const ClipEvent wild[] = {MakeEvent(0.0f, 0.0f, 2000000000)};
    REQUIRE(scene.draft.Read(Span<const ClipEvent>(wild, 1), {}));
    CHECK(scene.draft.EnsureTracks(scene.names).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.draft.Tracks().IsEmpty());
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
