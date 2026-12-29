#include "CompositionDraftTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>

// 컴포지션 초안의 세그먼트, 트랙, 섹션 편집 시험이다(Docs/Design/AnimationComposition 13.13절).
// 연결과 마무리는 AnimationCompositionDraftLinkTests.cpp에 있다.
using namespace rocks;
namespace animation_composition_draft_tests_file {

#if ROCKS_WITH_EDITOR_DATA

using namespace rocks::composition_draft_test;

namespace {

// Finish 뒤 0번 트랙의 클립 순서다. 0은 "없음"과 견준다.
bool OrderIs(const AnimationCompositionDraft& draft, uint64 a, uint64 b, uint64 c = 0) noexcept {
    return ClipAt(draft, 0, 0) == a && ClipAt(draft, 0, 1) == b && ClipAt(draft, 0, 2) == c;
}

} // namespace

// 읽은 그대로 마무리하면 바뀌는 것이 없다.
TEST(AnimationCompositionDraft_ReadsAndKeeps) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddEvent(0.5f, 0.25f));
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && draft.Finish());
    CHECK(draft.TrackCount() == 2 && draft.SegmentCount(0) == 2 && draft.SegmentCount(1) == 1 &&
          draft.SegmentCount(2) == 0);
    CHECK(OrderIs(draft, Swing, Recover) && ClipAt(draft, 1, 0) == Aim);
    CHECK(draft.SegmentStart(0, 1) == 1.0 && draft.SegmentLength(0, 1) == 0.5);
    // 클립의 배율 2로 2초를 재생하므로 1초다.
    CHECK(draft.SegmentLength(1, 0) == 1.0 && draft.Length() == 1.5);
    CHECK(draft.Sections().Size() == 1 && draft.Events().Events()[0].time == 0.5f);

    AnimationCompositionDraftInput bad;
    bad.defaultSection = scene.N("Default");
    CHECK(draft.Read(bad).Error() == ErrorCode::InvalidArgument);
    bad.frame = Frame;
    bad.defaultSection = Name{};
    CHECK(draft.Read(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.TrackCount() == 2);
}

// 넣는 자리: 놓은 시간으로 정렬한다. 시작이 같으면 새것이 앞이다. 있는 클립은 다시 넣지 않는다.
TEST(AnimationCompositionDraft_InsertsByTime) {
    struct Case {
        double time;
        uint32 index;
    };
    const Case cases[] = {{-1.0, 0}, {0.0, 0}, {0.5, 1}, {1.0, 1}, {1.25, 2}, {9.0, 2}};
    for (const Case& expected : cases) {
        DraftScene scene;
        REQUIRE(scene.ready);
        AnimationCompositionDraft draft(scene.allocator);
        REQUIRE(scene.Read(draft));
        auto inserted = draft.InsertSegment(0, expected.time, MakeClip(Fresh, 0.25));
        REQUIRE(inserted);
        CHECK(inserted.Value() == expected.index && draft.Length() == 1.75);
        REQUIRE(draft.Finish());
        CHECK(ClipAt(draft, 0, expected.index) == Fresh && draft.Clips().Size() == 4);
        const AnimationCompositionSegment& value = draft.SlotTracks()[0].segments[expected.index];
        CHECK(value.clipStartTime == 0.0f && value.clipEndTime == 0.25f && value.playRate == 1.0f &&
              value.loopCount == 1);
    }

    DraftScene scene;
    REQUIRE(scene.ready);
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    // 뒤의 트랙에 넣어도 앞 트랙은 그대로다. 붙여넣기는 구간과 배율을 지킨다.
    auto pasted =
        draft.InsertSegment(1, 5.0, MakeClip(Swing, 1.0), MakeSegment(77, 0.25f, 0.75f, -2.0f, 3));
    REQUIRE(pasted && pasted.Value() == 1 && draft.Finish());
    CHECK(draft.Clips().Size() == 3 && ClipAt(draft, 1, 1) == Swing &&
          draft.SegmentLength(1, 1) == 0.75 && draft.SegmentCount(0) == 2);

    const double infinity = platform::PlatformMath::Infinity<double>();
    CHECK(!draft.InsertSegment(2, 0.0, MakeClip(Fresh, 1.0)));
    CHECK(!draft.InsertSegment(0, infinity, MakeClip(Fresh, 1.0)));
    CHECK(!draft.InsertSegment(0, 0.0, MakeClip(0, 1.0)));
    CHECK(!draft.InsertSegment(0, 0.0, MakeClip(Fresh, 0.0)));
    CHECK(!draft.InsertSegment(0, 0.0, MakeClip(Fresh, 1.0, 0.0f)));
    CHECK(!draft.InsertSegment(0, 0.0, MakeClip(Fresh, 1.0), MakeSegment(0, 0.5f, 0.5f)));
    CHECK(!draft.InsertSegment(0, 0.0, MakeClip(Fresh, 1.0), MakeSegment(0, 0.0f, 1.0f, 0.0f)));
    CHECK(!draft.InsertSegment(0, 0.0, MakeClip(Fresh, 1.0), MakeSegment(0, 0.0f, 1.0f, 1.0f, 0)));
    CHECK(draft.Clips().Size() == 3);
}

// 옮기기: 새 시작으로 정렬하고, 함께 옮긴 것은 서로의 순서를 지킨다.
TEST(AnimationCompositionDraft_MovesSegments) {
    const auto run = [](Span<const uint32> moved, double offset, uint64 a, uint64 b,
                        uint64 c) noexcept {
        DraftScene scene;
        AnimationCompositionDraft draft(scene.allocator);
        // Swing 0–1, Recover 1–1.5, Fresh 1.5–2.5.
        return scene.ready && scene.Read(draft).IsOk() &&
               draft.InsertSegment(0, 9.0, MakeClip(Fresh, 1.0)).IsOk() &&
               draft.MoveSegments(0, moved, offset).IsOk() && draft.Finish().IsOk() &&
               OrderIs(draft, a, b, c) && draft.Length() == 2.5;
    };
    const uint32 first[] = {0};
    const uint32 middle[] = {1};
    const uint32 last[] = {2};
    const uint32 both[] = {0, 1};
    CHECK(run(Indices(first), 0.9, Swing, Recover, Fresh));
    // 시작이 같아지면 옮긴 것이 앞이다.
    CHECK(run(Indices(first), 1.0, Swing, Recover, Fresh));
    CHECK(run(Indices(first), 1.1, Recover, Swing, Fresh));
    CHECK(run(Indices(first), 9.0, Recover, Fresh, Swing));
    CHECK(run(Indices(middle), -1.0, Recover, Swing, Fresh));
    CHECK(run(Indices(last), -9.0, Fresh, Swing, Recover));
    CHECK(run(Indices(both), 2.0, Fresh, Swing, Recover));

    DraftScene scene;
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.ready && scene.Read(draft));
    CHECK(draft.MoveSegments(1, Indices(middle), 0.0).Error() == ErrorCode::InvalidArgument);
    CHECK(
        draft.MoveSegments(0, Indices(first), platform::PlatformMath::Infinity<double>()).Error() ==
        ErrorCode::InvalidArgument);
}

// 옮기지 않으면 순서도 그대로다. 길이가 0인 세그먼트는 뒤의 것과 시작이 같다.
TEST(AnimationCompositionDraft_MovesNothing) {
    DraftScene scene;
    REQUIRE(scene.ready);
    scene.tracks[0].segments[0].clipEndTime = 0.0f;
    AnimationCompositionDraft draft(scene.allocator);
    const uint32 second[] = {1};
    REQUIRE(scene.Read(draft) && draft.SegmentStart(0, 1) == 0.0 &&
            draft.MoveSegments(0, Indices(second), 0.0) && draft.Finish());
    CHECK(OrderIs(draft, Swing, Recover));
}

// 없는 번호는 새로 더한 클립을 가리키게 되지 않는다.
TEST(AnimationCompositionDraft_KeepsMissingClip) {
    DraftScene scene;
    REQUIRE(scene.ready);
    scene.tracks[0].segments[1].clip = static_cast<uint32>(scene.clips.Size());
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && draft.InsertSegment(1, 9.0, MakeClip(Fresh, 1.0)) &&
            draft.ReplaceSegmentClip(0, 0, MakeClip(Fresh, 1.0)) && draft.Finish());
    CHECK(ClipAt(draft, 0, 0) == Fresh && ClipAt(draft, 1, 1) == Fresh);
    CHECK(draft.SlotTracks()[0].segments[1].clip >= draft.Clips().Size());
}

// 로드하지 못했던 클립을 다시 넣으면 그 클립을 쓰던 세그먼트의 길이도 알게 된다.
TEST(AnimationCompositionDraft_LearnsClipLength) {
    DraftScene scene;
    REQUIRE(scene.ready);
    scene.clips[0].length = 0.0;
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    CHECK(draft.TrimSegment(0, 0, Edge::Back, -0.25).Error() == ErrorCode::NotReady);
    REQUIRE(draft.InsertSegment(1, 9.0, MakeClip(Swing, 1.0, 2.0f)));
    CHECK(draft.SegmentLength(0, 0) == 0.5);
    REQUIRE(draft.TrimSegment(0, 0, Edge::Back, -0.25) && draft.Finish());
    CHECK(draft.SlotTracks()[0].segments[0].clipEndTime == 0.5f && draft.Clips().Size() == 3);
}

// 막대의 끝을 끌어 자르기: 정방향과 역방향, 배율, 반복, 두 끝의 상한과 한 프레임.
TEST(AnimationCompositionDraft_TrimsSegment) {
    struct Case {
        float playRate;
        uint32 loopCount;
        Edge edge;
        double offset;
        float start;
        float end;
    };
    // Aim은 2초이고 배율이 2다. 처음 구간은 0.5–1.5초다.
    const Case cases[] = {
        {1.0f, 1, Edge::Front, 0.125, 0.75f, 1.5f},  {1.0f, 1, Edge::Front, -0.125, 0.25f, 1.5f},
        {1.0f, 1, Edge::Front, -9.0, 0.0f, 1.5f},    {1.0f, 1, Edge::Front, 9.0, 1.4375f, 1.5f},
        {1.0f, 1, Edge::Back, 0.125, 0.5f, 1.75f},   {1.0f, 1, Edge::Back, 9.0, 0.5f, 2.0f},
        {1.0f, 1, Edge::Back, -9.0, 0.5f, 0.5625f},  {-1.0f, 1, Edge::Front, 0.125, 0.5f, 1.25f},
        {-1.0f, 1, Edge::Front, -9.0, 0.5f, 2.0f},   {-1.0f, 1, Edge::Back, 0.125, 0.25f, 1.5f},
        {-1.0f, 1, Edge::Back, -0.125, 0.75f, 1.5f}, {0.5f, 2, Edge::Back, 0.5, 0.5f, 1.75f}};
    for (const Case& trim : cases) {
        DraftScene scene;
        REQUIRE(scene.ready);
        scene.tracks[1].segments[0] = MakeSegment(2, 0.5f, 1.5f, trim.playRate, trim.loopCount);
        AnimationCompositionDraft draft(scene.allocator);
        REQUIRE(scene.Read(draft) && draft.TrimSegment(1, 0, trim.edge, trim.offset) &&
                draft.Finish());
        const AnimationCompositionSegment& value = draft.SlotTracks()[1].segments[0];
        CHECK(value.clipStartTime == trim.start && value.clipEndTime == trim.end);
    }

    // 끝이 클립 밖인 구간: 앞을 끌어도 시작이 밖으로 나가지 않고, 뒤를 끌면 끝이 안으로 온다.
    // 전체가 밖이면 자르지 않는다.
    {
        DraftScene scene;
        REQUIRE(scene.ready);
        scene.tracks[0].segments[0] = MakeSegment(0, 0.5f, 3.0f);
        AnimationCompositionDraft draft(scene.allocator);
        REQUIRE(scene.Read(draft) && draft.TrimSegment(0, 0, Edge::Front, 2.0) && draft.Finish());
        CHECK(draft.SlotTracks()[0].segments[0].clipStartTime == 0.96875f &&
              draft.SlotTracks()[0].segments[0].clipEndTime == 3.0f);
        REQUIRE(draft.TrimSegment(0, 0, Edge::Back, 0.0) && draft.Finish());
        CHECK(draft.SlotTracks()[0].segments[0].clipEndTime == 1.0f);
        scene.tracks[0].segments[0] = MakeSegment(0, 1.5f, 3.0f);
        REQUIRE(scene.Read(draft));
        CHECK(draft.TrimSegment(0, 0, Edge::Back, -1.0).Error() == ErrorCode::NotReady);
    }

    // 한 프레임이 float 한 칸보다 짧은 구간이면 시작과 끝이 겹치게 자르지 않는다.
    {
        constexpr double LongClip = 4096.0;
        constexpr uint32 ManyLoops = 1u << 20;
        DraftScene scene;
        REQUIRE(scene.ready);
        scene.clips[0].length = LongClip;
        scene.tracks[0].segments[0] = MakeSegment(0, 4000.0f, 4096.0f, 1.0f, ManyLoops);
        AnimationCompositionDraft draft(scene.allocator);
        REQUIRE(scene.Read(draft) && draft.TrimSegment(0, 0, Edge::Front, 1.0e9) && draft.Finish());
        CHECK(draft.SlotTracks()[0].segments[0].clipStartTime == 4000.0f &&
              draft.SlotTracks()[0].segments[0].clipEndTime == 4096.0f);
    }

    DraftScene scene;
    REQUIRE(scene.ready);
    scene.clips[0].length = 0.0;
    scene.tracks[1].segments[0].loopCount = 0;
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    CHECK(draft.TrimSegment(0, 0, Edge::Back, 0.1).Error() == ErrorCode::NotReady);
    CHECK(draft.TrimSegment(1, 0, Edge::Back, 0.1).Error() == ErrorCode::NotReady);
    CHECK(draft.ResetSegmentLength(0, 0).Error() == ErrorCode::NotReady);
    CHECK(draft.TrimSegment(0, 2, Edge::Back, 0.1).Error() == ErrorCode::InvalidArgument);
}

// 값 바꾸기: 클립 번호는 보지 않고, 잘못된 배율은 거절하고, 구간을 그대로 두면 문제가 있어도
// 받는다.
TEST(AnimationCompositionDraft_SetsSegment) {
    DraftScene scene;
    REQUIRE(scene.ready);
    scene.tracks[0].segments[0].clipEndTime = 3.0f;
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    CHECK(draft.SetSegment(0, 0, MakeSegment(9, 0.0f, 3.0f, 2.0f)));
    CHECK(draft.SegmentLength(0, 0) == 1.5);
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.0f, 2.0f)));
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.5f, 0.25f)));
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.0f, 1.0f, 0.0f)));
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.0f, 1.0f, 1.0f, 0)));
    CHECK(draft.SetSegment(0, 0, MakeSegment(0, 0.25f, 1.0f)));
    REQUIRE(draft.Finish());
    CHECK(ClipAt(draft, 0, 0) == Swing);
    REQUIRE(draft.ResetSegmentLength(0, 0) && draft.Finish());
    CHECK(draft.SlotTracks()[0].segments[0].clipStartTime == 0.0f && draft.Length() == 1.5);
}

// 여러 칸이 틀린 세그먼트를 한 칸씩 고친다.
TEST(AnimationCompositionDraft_RepairsSegment) {
    DraftScene scene;
    REQUIRE(scene.ready);
    const float unknown = platform::PlatformMath::QuietNaN<float>();
    scene.tracks[0].segments[0] = MakeSegment(0, 0.75f, 0.25f, 0.0f, 0);
    scene.tracks[0].segments[1] = MakeSegment(1, unknown, 0.5f, unknown);
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    CHECK(!draft.CanTrimSegment(0, 0) && !draft.CanTrimSegment(0, 1));
    CHECK(draft.CanTrimSegment(1, 0) && !draft.CanTrimSegment(1, 1));
    // 배율과 반복이다. 다른 칸이 틀린 채여도 받는다.
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.75f, 0.25f, unknown, 0)));
    CHECK(draft.SetSegment(0, 0, MakeSegment(0, 0.75f, 0.25f, 1.0f, 0)));
    CHECK(draft.SetSegment(0, 0, MakeSegment(0, 0.75f, 0.25f, 1.0f, 2)));
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.75f, 0.25f, 1.0f, 0)));
    // 뒤집힌 구간은 한쪽씩 고칠 수 있지만, 두 끝을 함께 주면 순서가 맞아야 한다.
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.9f, 0.1f, 1.0f, 2)));
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.75f, 2.0f, 1.0f, 2)));
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, -0.5f, 0.25f, 1.0f, 2)));
    CHECK(draft.SetSegment(0, 0, MakeSegment(0, 0.5f, 0.25f, 1.0f, 2)));
    CHECK(draft.SetSegment(0, 0, MakeSegment(0, 0.5f, 1.0f, 1.0f, 2)));
    CHECK(draft.CanTrimSegment(0, 0) && draft.SegmentLength(0, 0) == 1.0);
    // 맞은 뒤에는 다시 뒤집을 수 없다.
    CHECK(!draft.SetSegment(0, 0, MakeSegment(0, 0.5f, 0.25f, 1.0f, 2)));

    CHECK(draft.SetSegment(0, 1, MakeSegment(1, unknown, 0.5f, 2.0f)));
    CHECK(draft.SetSegment(0, 1, MakeSegment(1, 0.0f, 0.5f, 2.0f)));
    CHECK(draft.CanTrimSegment(0, 1) && draft.SegmentLength(0, 1) == 0.25);
}

// 안쪽 번호는 자리를 옮기고, 지우고, 정렬하고, 떠 와도 같은 항목을 가리킨다.
TEST(AnimationCompositionDraft_KeepsIds) {
    constexpr uint32 NoId = AnimationCompositionDraft::NoId;
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("Loop", 0.5f) && scene.AddSection("End", 1.0f));
    AnimationCompositionDraft read(scene.allocator);
    REQUIRE(scene.Read(read));
    CHECK(read.TrackId(0) == 0 && read.TrackId(1) == 1 && read.TrackId(2) == NoId);
    CHECK(read.SegmentId(0, 0) == 0 && read.SegmentId(0, 1) == 1 && read.SegmentId(1, 0) == 2);
    CHECK(read.SegmentId(0, 2) == NoId && read.SectionId(2) == 2 && read.SectionId(3) == NoId);

    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(draft.CopyFrom(read) && draft.SlotTracks().IsEmpty());
    // Finish 전의 값이다.
    const uint32 first[] = {0};
    REQUIRE(draft.MoveSegments(0, Indices(first), 2.0));
    CHECK(draft.SegmentId(0, 0) == 1 && draft.SegmentId(0, 1) == 0);
    const AnimationCompositionSegment* value = draft.FindSegmentValue(0, 1);
    REQUIRE(value != nullptr);
    CHECK(draft.Clips()[value->clip].asset.value.low == Swing);
    CHECK(draft.FindSegmentValue(0, 2) == nullptr && draft.FindSegmentValue(2, 0) == nullptr);
    CHECK(read.SegmentId(0, 0) == 0);

    // 트랙을 앞으로 옮기고 더한다.
    REQUIRE(draft.MoveTrackToFront(1) && draft.AddTrack(scene.N("Face")) &&
            draft.DuplicateTrack(1, scene.N("Hands")));
    CHECK(draft.TrackId(0) == 1 && draft.TrackId(1) == 0 && draft.TrackId(2) == 2 &&
          draft.TrackId(3) == 3);
    CHECK(draft.TrackSlot(0) == scene.N("Upper") && draft.TrackSlot(4).IsNone());
    CHECK(draft.SegmentId(0, 0) == 2 && draft.SegmentId(3, 0) == 3 && draft.SegmentId(3, 1) == 4);
    REQUIRE(draft.RemoveTrack(1));
    CHECK(draft.TrackId(1) == 2 && draft.TrackId(2) == 3 && draft.SegmentId(2, 0) == 3);

    // 섹션은 정렬해도, 앞의 것을 지워도 같은 번호다.
    const uint32 loop[] = {1};
    REQUIRE(draft.InsertSegment(0, 9.0, MakeClip(Fresh, 2.0)) &&
            draft.MoveSections(Indices(loop), 1.0) && draft.Finish());
    CHECK(draft.SectionId(0) == 0 && draft.SectionId(1) == 2 && draft.SectionId(2) == 1);
    REQUIRE(draft.RemoveSections(Indices(first)));
    CHECK(draft.SectionId(0) == 2 && draft.SectionId(1) == 1 && draft.FirstSection() == 0);
    // 지운 번호를 다시 쓰지 않는다.
    REQUIRE(draft.AddSection(scene.N("Tail"), 2.5));
    CHECK(draft.SectionId(2) == 3);

    // 앞 번호의 섹션이 뒤에 놓여 있어도 첫 섹션은 시작이 가장 이른 것이다.
    scene.sections.Clear();
    REQUIRE(scene.AddSection("Late", 0.5f) && scene.AddSection("Early", 0.0f) && scene.Read(draft));
    CHECK(draft.FirstSection() == 1);
}

// 클립 바꾸기: 전체를 쓰던 것은 전체, 일부를 쓰던 것은 자르고, 남는 구간이 없으면 전체다.
TEST(AnimationCompositionDraft_ReplacesClip) {
    DraftScene scene;
    REQUIRE(scene.ready);
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && draft.ReplaceSegmentClip(0, 0, MakeClip(Fresh, 2.0)) &&
            draft.Finish());
    CHECK(ClipAt(draft, 0, 0) == Fresh && draft.SegmentLength(0, 0) == 2.0);
    // 쓰지 않게 된 Swing이 빠지고 번호가 당겨진다.
    CHECK(draft.Clips().Size() == 3 && draft.Clips()[0].asset.value.low == Recover);

    REQUIRE(draft.SetSegment(0, 0, MakeSegment(0, 0.5f, 1.5f)));
    REQUIRE(draft.ReplaceSegmentClip(0, 0, MakeClip(Swing, 1.0)) && draft.Finish());
    CHECK(draft.SlotTracks()[0].segments[0].clipStartTime == 0.5f &&
          draft.SlotTracks()[0].segments[0].clipEndTime == 1.0f);
    REQUIRE(draft.ReplaceSegmentClip(0, 0, MakeClip(Fresh, 0.25)) && draft.Finish());
    CHECK(draft.SlotTracks()[0].segments[0].clipStartTime == 0.0f &&
          draft.SlotTracks()[0].segments[0].clipEndTime == 0.25f);
    CHECK(!draft.ReplaceSegmentClip(0, 0, MakeClip(Fresh, 0.0)));
}

// 지우기: 여러 트랙을 한 번에 지우고, 쓰지 않는 클립이 빠지고, 같은 클립 둘은 하나가 된다.
TEST(AnimationCompositionDraft_RemovesSegments) {
    DraftScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.clips.TryPushBack(MakeClip(Recover, 0.5)));
    REQUIRE(scene.tracks[1].segments.TryPushBack(MakeSegment(3, 0.0f, 0.5f)));
    // 없는 클립을 가리키는 번호는 마무리한 뒤에도 없는 번호다.
    REQUIRE(scene.tracks[1].segments.TryPushBack(MakeSegment(40, 0.0f, 0.5f)));
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    const AnimationCompositionSegmentIndex removed[] = {{0, 0}, {1, 0}, {0, 0}};
    const AnimationCompositionSegmentIndex missing[] = {{0, 0}, {1, 3}};
    CHECK(!draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(missing, 2)));
    REQUIRE(draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(removed, 3)) &&
            draft.Finish());
    CHECK(draft.SegmentCount(0) == 1 && draft.SegmentCount(1) == 2);
    CHECK(draft.SegmentStart(0, 0) == 0.0 && ClipAt(draft, 0, 0) == Recover &&
          ClipAt(draft, 1, 0) == Recover && draft.Clips().Size() == 1);
    CHECK(draft.SlotTracks()[1].segments[1].clip >= draft.Clips().Size());
}

// 슬롯 트랙: 더하기, 복제, 지우기, 맨 앞으로 옮기기와 거절.
TEST(AnimationCompositionDraft_Tracks) {
    DraftScene scene;
    REQUIRE(scene.ready);
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    CHECK(draft.AddTrack(scene.N("Upper")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.AddTrack(Name{}).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.DuplicateTrack(0, scene.N("Upper")).Error() == ErrorCode::AlreadyExists);
    auto copied = draft.DuplicateTrack(0, scene.N("Face"));
    REQUIRE(copied && copied.Value() == 2);
    auto added = draft.AddTrack(scene.N("Empty"));
    REQUIRE(added && added.Value() == 3 && draft.Finish());
    CHECK(ClipAt(draft, 2, 0) == Swing && ClipAt(draft, 2, 1) == Recover &&
          draft.SegmentCount(3) == 0 && draft.SlotTracks()[3].slot == scene.N("Empty"));
    // 복사한 것을 옮겨도 원래 것은 그대로다.
    const uint32 first[] = {0};
    REQUIRE(draft.MoveSegments(2, Indices(first), 9.0));

    REQUIRE(draft.MoveTrackToFront(2) && draft.Finish());
    CHECK(draft.SlotTracks()[0].slot == scene.N("Face") &&
          draft.SlotTracks()[1].slot == scene.N("Default") &&
          draft.SlotTracks()[2].slot == scene.N("Upper") &&
          draft.SlotTracks()[3].slot == scene.N("Empty"));
    CHECK(ClipAt(draft, 0, 0) == Recover && ClipAt(draft, 1, 0) == Swing &&
          ClipAt(draft, 2, 0) == Aim);

    REQUIRE(draft.RemoveTrack(1) && draft.RemoveTrack(2) && draft.RemoveTrack(1) && draft.Finish());
    CHECK(draft.TrackCount() == 1 && OrderIs(draft, Recover, Swing) && draft.Clips().Size() == 2);
    CHECK(draft.RemoveTrack(0).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.MoveTrackToFront(1).Error() == ErrorCode::InvalidArgument);
}

// 섹션: 넣기, 이름 바꾸기와 연결, 옮기기의 두 끝, 지우기, 잇기.
TEST(AnimationCompositionDraft_Sections) {
    DraftScene scene;
    REQUIRE(scene.ready);
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    CHECK(draft.AddSection(scene.N("Intro"), 0.5).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.AddSection(scene.N("Loop"), 0.0).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.AddSection(scene.N("Loop"), 1.5).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.AddSection(Name{}, 0.5).Error() == ErrorCode::InvalidArgument);
    auto end = draft.AddSection(scene.N("End"), 1.0);
    auto loop = draft.AddSection(scene.N("Loop"), 0.5);
    REQUIRE(end && end.Value() == 1 && loop && loop.Value() == 2);
    REQUIRE(draft.LinkSectionsInOrder());
    CHECK(draft.Sections()[0].nextSection == scene.N("Loop") &&
          draft.Sections()[2].nextSection == scene.N("End") &&
          draft.Sections()[1].nextSection.IsNone());

    AnimationCompositionSection value = draft.Sections()[2];
    value.name = scene.N("Hold");
    // 자기를 옛 이름으로 가리켜도 새 이름으로 이어진다.
    value.nextSection = scene.N("Loop");
    REQUIRE(draft.SetSection(2, value));
    CHECK(draft.Sections()[0].nextSection == scene.N("Hold") &&
          draft.Sections()[2].nextSection == scene.N("Hold"));
    value.name = scene.N("End");
    CHECK(draft.SetSection(2, value).Error() == ErrorCode::AlreadyExists);
    value = draft.Sections()[2];
    value.nextSection = scene.N("Nowhere");
    CHECK(draft.SetSection(2, value).Error() == ErrorCode::InvalidArgument);
    value = draft.Sections()[0];
    value.startTime = 0.25f;
    CHECK(draft.SetSection(0, value).Error() == ErrorCode::InvalidArgument);

    // 첫 섹션은 옮기지 않는다. 나머지는 0.5초의 간격을 지킨 채 두 끝에 멈춘다.
    const uint32 all[] = {0, 1, 2};
    REQUIRE(draft.MoveSections(Indices(all), 9.0));
    CHECK(draft.Sections()[0].startTime == 0.0f && draft.Sections()[1].startTime == 1.46875f &&
          draft.Sections()[2].startTime == 0.96875f);
    REQUIRE(draft.MoveSections(Indices(all), -9.0));
    CHECK(draft.Sections()[1].startTime == 0.53125f && draft.Sections()[2].startTime == 0.03125f);

    CHECK(draft.RemoveSections(Indices(all)).Error() == ErrorCode::InvalidArgument);
    const uint32 some[] = {0, 2};
    REQUIRE(draft.RemoveSections(Indices(some)) && draft.Finish());
    // 남은 섹션이 첫 섹션이 된다. 지운 것을 가리키던 연결은 비었다.
    REQUIRE(draft.Sections().Size() == 1);
    CHECK(draft.Sections()[0].name == scene.N("End") && draft.Sections()[0].startTime == 0.0f &&
          draft.Sections()[0].nextSection.IsNone());
}

// 첫 섹션을 지우면 마무리를 기다리지 않고 다음 것이 0초로 온다. 이어서 고치는 것도 그 배치를 본다.
TEST(AnimationCompositionDraft_RemovesFirstSection) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("B", 0.5f) &&
            scene.AddSection("C", 1.25f, AnimationLinkMethod::Relative));
    AnimationCompositionDraft draft(scene.allocator);
    const uint32 first[] = {0};
    REQUIRE(scene.Read(draft) && draft.RemoveSections(Indices(first)));
    CHECK(draft.Sections()[0].name == scene.N("B") && draft.Sections()[0].startTime == 0.0f);
    CHECK(draft.AddSection(scene.N("X"), 0.0).Error() == ErrorCode::AlreadyExists);
    AnimationCompositionSection value = draft.Sections()[0];
    value.name = scene.N("Begin");
    REQUIRE(draft.SetSection(0, value));
    // Recover를 앞으로 옮기면 C가 0.25초로 온다. 첫 섹션은 바뀌지 않는다.
    const uint32 second[] = {1};
    REQUIRE(draft.MoveSegments(0, Indices(second), -9.0) && draft.Finish());
    CHECK(draft.Sections()[0].name == scene.N("Begin") && draft.Sections()[0].startTime == 0.0f &&
          draft.Sections()[1].name == scene.N("C") && draft.Sections()[1].startTime == 0.25f);
}

// 문제가 있는 섹션도 한 칸씩 고친다. 같은 이름이 둘이면 뒤의 것을 바꿔도 연결은 앞의 것에 남는다.
TEST(AnimationCompositionDraft_RepairsSections) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("Loop", 0.5f) && scene.AddSection("Loop", 1.0f));
    const float infinity = static_cast<float>(platform::PlatformMath::Infinity<double>());
    const float nan = static_cast<float>(platform::PlatformMath::QuietNaN<double>());
    scene.sections[0].startTime = 0.125f;
    scene.sections[0].nextSection = scene.N("Loop");
    scene.sections[1].nextSection = scene.N("Nowhere");
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    AnimationCompositionSection value = draft.Sections()[2];
    value.name = scene.N("Loop2");
    REQUIRE(draft.SetSection(2, value));
    CHECK(draft.Sections()[0].nextSection == scene.N("Loop"));

    value = draft.Sections()[0];
    value.linkMethod = AnimationLinkMethod::Proportional;
    REQUIRE(draft.SetSection(0, value));
    value.startTime = 0.25f;
    CHECK(draft.SetSection(0, value).Error() == ErrorCode::InvalidArgument);
    value.startTime = 0.0f;
    CHECK(draft.SetSection(0, value));
    value = draft.Sections()[1];
    value.linkMethod = AnimationLinkMethod::Relative;
    CHECK(draft.SetSection(1, value));
    value.nextSection = scene.N("Elsewhere");
    CHECK(draft.SetSection(1, value).Error() == ErrorCode::InvalidArgument);
    value.nextSection = Name{};
    value.startTime = nan;
    CHECK(draft.SetSection(1, value).Error() == ErrorCode::InvalidArgument);

    // 앞의 것을 바꾸면 연결이 따라간다.
    value = draft.Sections()[1];
    value.name = scene.N("Loop1");
    REQUIRE(draft.SetSection(1, value));
    CHECK(draft.Sections()[0].nextSection == scene.N("Loop1"));

    // 유한하지 않은 시작도 다른 칸을 고치는 것을 막지 않는다.
    scene.sections[1].startTime = nan;
    REQUIRE(scene.Read(draft));
    value = draft.Sections()[1];
    value.name = scene.N("Fixed");
    CHECK(draft.SetSection(1, value));
    const uint32 all[] = {0, 1, 2};
    CHECK(draft.MoveSections(Indices(all), infinity).Error() == ErrorCode::InvalidArgument);
}

// 할당이 어디서 실패해도 초안은 그대로다.
TEST(AnimationCompositionDraft_AllocationFailures) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("Loop", 0.5f, AnimationLinkMethod::Relative) &&
            scene.AddEvent(1.25f, 0.0f, AnimationLinkMethod::Relative));
    const uint32 first[] = {0};
    const AnimationCompositionSegmentIndex removed[] = {{0, 0}};
    AnimationCompositionDraft copied(scene.allocator);
    REQUIRE(scene.Read(copied));
    const auto edit = [&](AnimationCompositionDraft& draft, uint32 step) noexcept {
        switch (step) {
        case 0:
            return draft.InsertSegment(0, 0.0, MakeClip(Fresh, 1.0)).Error();
        case 1:
            return draft.MoveSegments(0, Indices(first), 9.0).Error();
        case 2:
            return draft.TrimSegment(0, 0, Edge::Back, -0.5).Error();
        case 3:
            return draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(removed, 1))
                .Error();
        case 4:
            return draft.DuplicateTrack(0, scene.N("Face")).Error();
        case 5:
            return draft.RemoveTrack(0).Error();
        case 6:
            return draft.MoveTrackToFront(1).Error();
        case 7:
            return draft.ReplaceSegmentClip(0, 0, MakeClip(Fresh, 2.0)).Error();
        case 8:
            return scene.Read(draft).Error();
        case 9:
            return draft.SetSegment(0, 0, MakeSegment(0, 0.0f, 0.5f)).Error();
        case 10:
            return draft.ResetSegmentLength(0, 0).Error();
        case 11:
            return draft.AddTrack(scene.N("Face")).Error();
        case 12:
            return draft.AddSection(scene.N("End"), 1.0).Error();
        case 13:
            return draft.LinkSectionsInOrder().Error();
        case 14:
            return draft.CopyFrom(copied).Error();
        default:
            return draft.Finish().Error();
        }
    };

    constexpr uint32 Steps = 16;
    constexpr uint64 MaxAttempts = 64;
    for (uint32 step = 0; step < Steps; ++step) {
        test::NFailAllocator failing(scene.allocator);
        bool finished = false;
        for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
            AnimationCompositionDraft draft(failing);
            REQUIRE(scene.Read(draft));
            failing.FailOnAttempt(attempt);
            const ErrorCode error = edit(draft, step);
            finished = error == ErrorCode::None;
            failing.DisableFailure();
            CHECK(finished || error == ErrorCode::OutOfMemory);
            if (!finished) {
                CHECK(draft.TrackCount() == 2 && draft.SegmentCount(0) == 2 &&
                      draft.SegmentCount(1) == 1 && draft.Length() == 1.5 &&
                      draft.Clips().Size() == 3 && draft.Sections().Size() == 2 &&
                      draft.Sections()[1].startTime == 0.5f &&
                      draft.Events().Events()[0].time == 1.25f &&
                      draft.Sections()[1].linkSlot.IsNone() &&
                      draft.Sections()[0].nextSection.IsNone());
            }
        }

        CHECK(finished);
    }
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_composition_draft_tests_file
