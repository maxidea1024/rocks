#include "../../../Developer/AnimationTools/Tests/CompositionDraftTestSupport.h"
#include "../Private/Composition/AnimationCompositionItemNumbers.h"
#include "../Private/HashedValues.h"
#include "SwitchedAllocator.h"

#include <Animation/ClipSource.h>

// 줄, 세그먼트, 섹션, 이벤트, 커브의 번호를 잇는 규칙의 시험이다(Docs/Design/AnimationComposition
// 13.14.3·13.16.4절).
namespace rocks::editor::animation_composition_item_numbers_tests {

using namespace composition_draft_test;

using Numbers = AnimationCompositionItemNumbers;

constexpr uint32 NoId = AnimationCompositionDraft::NoId;

// 장면의 배열이 에셋이다. Open은 에셋을 읽는 것과 같다.
struct NumbersBench {
    NumbersBench() noexcept
        : allocator(scene.allocator), draft(scene.allocator), hashes(scene.allocator),
          numbers(allocator) {
        ready = scene.ready && Open();
    }

    bool Open() noexcept {
        return scene.Read(draft).IsOk() && Hash() && numbers.Read(draft, hashes.View()).IsOk();
    }

    // 이벤트의 값 가운데 시험이 바꾸는 것만 센다. triggerChance가 설정을 대신한다.
    bool Hash() noexcept {
        hashes.Clear();
        bool done = true;
        for (const ClipEvent& event : draft.Events().Events()) {
            ContentHasher hasher;
            AddHashedValue(hasher, event.name);
            AddHashedValue(hasher, event.time);
            AddHashedValue(hasher, event.track);
            AddHashedValue(hasher, event.triggerChance);
            const Optional<ContentHash> hash = hasher.Finish();
            done = done && hashes.TryPushBack(knowsEvents ? hash : NullOpt).IsOk();
        }

        return done;
    }

    uint32 Segment(uint32 track, uint32 index) const noexcept {
        return numbers.SegmentNumber(draft.SegmentId(track, index));
    }

    uint32 Track(uint32 track) const noexcept {
        return numbers.TrackNumber(draft.TrackId(track));
    }

    uint32 Section(uint32 section) const noexcept {
        return numbers.SectionNumber(draft.SectionId(section));
    }

    uint32 Event(uint32 event) const noexcept {
        return numbers.EventNumber(draft.Events().EventId(event));
    }

    uint32 EventTrack(uint32 track) const noexcept {
        return numbers.EventTrackNumber(draft.Events().TrackId(track));
    }

    uint32 Curve(uint32 curve) const noexcept {
        return numbers.CurveNumber(draft.Curves().CurveId(curve));
    }

    // 0.25초 Hit(트랙 A)와 0.5초 Hit(트랙 B), 커브 Heat와 Glow를 둔다.
    bool AddEventsAndCurves() noexcept {
        const bool done = scene.AddEvent(0.25f, 0.0f) && scene.AddEvent(0.5f, 0.0f) &&
                          scene.eventTracks.TryPushBack(scene.N("A")).IsOk() &&
                          scene.eventTracks.TryPushBack(scene.N("B")).IsOk() &&
                          scene.AddCurve("Heat", 1.0f) && scene.AddCurve("Glow", 2.0f);
        if (done) {
            scene.events[1].track = 1;
        }

        return done && Open();
    }

    bool MoveEvent(uint32 event, double offset) noexcept {
        const AnimationEventMove move{.event = event,
                                      .track = draft.Events().Events()[event].track};
        return draft.Events()
            .MoveEvents(Span<const AnimationEventMove>(&move, 1), offset, 0.0)
            .IsOk();
    }

    // 고친 draft를 장면에 쓰고 다시 읽는다. remembers가 거짓이면 밖에서 고친 것과 같다.
    bool Write(bool remembers = true) noexcept {
        if (!draft.Finish()) {
            return false;
        }

        if (remembers) {
            if (!Hash()) {
                return false;
            }

            numbers.Remember(draft, hashes.View());
        }

        scene.clips.Clear();
        scene.tracks.Clear();
        scene.sections.Clear();
        scene.events.Clear();
        scene.eventTracks.Clear();
        scene.curves.Clear();
        bool done = CopyClipEvents(draft.Events().Events(), scene.events) &&
                    scene.eventTracks.TryAppend(draft.Events().Tracks()) &&
                    draft.Curves().CopyTo(scene.curves) &&
                    scene.clips.TryAppend(draft.Clips()).IsOk() &&
                    scene.sections.TryAppend(draft.Sections()).IsOk();
        for (const AnimationCompositionSlotTrack& track : draft.SlotTracks()) {
            AnimationCompositionSlotTrack copy(scene.allocator);
            copy.slot = track.slot;
            done = done && copy.segments.TryAppend(track.segments.View()) &&
                   scene.tracks.TryPushBack(Move(copy));
        }

        return done && Open();
    }

    DraftScene scene;
    SwitchedAllocator allocator;
    AnimationCompositionDraft draft;
    Array<Optional<ContentHash>> hashes;
    // 거짓이면 이벤트의 해시를 구하지 못한 것과 같다.
    bool knowsEvents = true;
    Numbers numbers;
    bool ready = false;
};

TEST(EditorAnimation_CompositionNumbersFollowEdits) {
    NumbersBench bench;
    REQUIRE(bench.ready);
    // 같은 클립 둘이다. 값으로는 가릴 수 없다.
    REQUIRE(bench.draft.InsertSegment(0, 9.0, MakeClip(Swing, 1.0)) && bench.Write());
    const uint32 first = bench.Segment(0, 0);
    const uint32 recover = bench.Segment(0, 1);
    const uint32 last = bench.Segment(0, 2);
    CHECK(first != recover && recover != last && first != last);
    CHECK(bench.Segment(0, 9) == NoId && bench.numbers.TrackNumber(NoId) == NoId);

    // 앞의 것을 맨 뒤로 옮겼다.
    REQUIRE(bench.draft.MoveSegments(0, Indices({0}), 9.0) && bench.Write());
    CHECK(bench.Segment(0, 0) == recover && bench.Segment(0, 1) == last &&
          bench.Segment(0, 2) == first);

    // 새로 넣은 것의 번호를 미리 안다. 지운 번호를 다시 쓰지 않는다.
    const AnimationCompositionSegmentIndex removed{0, 2};
    REQUIRE(bench.draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(&removed, 1)) &&
            bench.Write());
    const auto at = bench.draft.InsertSegment(0, 0.0, MakeClip(Fresh, 1.0));
    REQUIRE(at);
    const uint32 added = bench.Segment(0, at.Value());
    REQUIRE(bench.Write());
    CHECK(bench.Segment(0, at.Value()) == added && added != first && added != last &&
          added != recover);
}

TEST(EditorAnimation_CompositionNumbersComeBackOnUndo) {
    NumbersBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.draft.InsertSegment(0, 9.0, MakeClip(Swing, 1.0)) && bench.Write());
    const uint32 first = bench.Segment(0, 0);
    const uint32 last = bench.Segment(0, 2);
    AnimationCompositionDraft before(bench.scene.allocator);
    REQUIRE(before.CopyFrom(bench.draft));
    // 뒤의 것을 앞으로 옮긴 뒤 되돌린다. 값과 시작만 보면 둘을 뒤바꿔 잇는다.
    REQUIRE(bench.draft.MoveSegments(0, Indices({2}), -9.0) && bench.Write());
    CHECK(bench.Segment(0, 0) == last && bench.Segment(0, 1) == first);
    REQUIRE(bench.draft.CopyFrom(before) && bench.Write(false));
    CHECK(bench.Segment(0, 0) == first && bench.Segment(0, 2) == last);
}

TEST(EditorAnimation_CompositionNumbersLinkOutsideChanges) {
    NumbersBench bench;
    REQUIRE(bench.ready && bench.scene.AddSection("Loop", 0.5f) && bench.Open());
    const uint32 swing = bench.Segment(0, 0);
    const uint32 recover = bench.Segment(0, 1);
    const uint32 aim = bench.Segment(1, 0);
    const uint32 track = bench.Track(1);
    const uint32 intro = bench.Section(0);
    const uint32 loop = bench.Section(1);
    // 줄의 이름, 세그먼트의 값, 섹션의 시작이나 이름 하나만 바뀌면 같은 것이다.
    bench.scene.tracks[1].slot = bench.scene.N("Lower");
    bench.scene.tracks[0].segments[0].playRate = 2.0f;
    bench.scene.sections[0].name = bench.scene.N("Begin");
    bench.scene.sections[1].startTime = 0.75f;
    REQUIRE(bench.Open());
    CHECK(bench.Track(1) == track && bench.Segment(1, 0) == aim);
    CHECK(bench.Segment(0, 0) == swing && bench.Segment(0, 1) == recover);
    CHECK(bench.Section(0) == intro && bench.Section(1) == loop);

    // 지운 자리에 온 다른 세그먼트는 잇지 않는다. 이으면 Delete를 두 번 눌러 고르지 않은 것까지
    // 지운다.
    REQUIRE(bench.scene.tracks[0].segments.TryRemoveAt(0) && bench.Open());
    CHECK(bench.Segment(0, 0) == recover);
    bench.scene.tracks[0].segments[0].clip = 2;
    REQUIRE(bench.Open());
    CHECK(bench.Segment(0, 0) != recover && bench.Segment(0, 0) != swing &&
          bench.Segment(0, 0) != aim);
}

TEST(EditorAnimation_CompositionNumbersForgetOldStates) {
    // 같은 클립 둘을 뒤바꾸고 steps번 더 고친 뒤 처음 상태로 되돌린다. 기억한 상태면 처음의 번호다.
    const auto comesBack = [](usize steps) noexcept {
        NumbersBench bench;
        AnimationCompositionDraft before(bench.scene.allocator);
        bool done = bench.ready && bench.draft.InsertSegment(0, 9.0, MakeClip(Swing, 1.0)) &&
                    bench.Write() && before.CopyFrom(bench.draft);
        const uint32 first = bench.Segment(0, 0);
        const uint32 last = bench.Segment(0, 2);
        done = done && bench.draft.MoveSegments(0, Indices({2}), -9.0) && bench.Write();
        for (usize step = 0; done && step < steps; ++step) {
            AnimationCompositionSegment value = *bench.draft.FindSegmentValue(0, 2);
            value.playRate += 0.25f;
            done = bench.draft.SetSegment(0, 2, value) && bench.Write();
        }

        CHECK(done && bench.Segment(0, 0) == last);
        CHECK(bench.draft.CopyFrom(before) && bench.Write(false));
        return bench.Segment(0, 0) == first && bench.Segment(0, 2) == last;
    };
    // 처음 상태와 뒤바꾼 상태가 두 자리를 쓴다.
    CHECK(comesBack(Numbers::MaxStates - 2));
    CHECK(!comesBack(Numbers::MaxStates - 1));
}

TEST(EditorAnimation_CompositionNumbersKeepOnFailure) {
    NumbersBench bench;
    REQUIRE(bench.ready);
    const uint32 swing = bench.Segment(0, 0);
    const uint32 recover = bench.Segment(0, 1);
    REQUIRE(bench.draft.MoveSegments(0, Indices({0}), 9.0) && bench.draft.Finish());
    // 기억하지 못해도 편집은 되고, 다음에 값으로 잇는다.
    bench.allocator.fails = true;
    CHECK(!bench.numbers.Read(bench.draft, bench.hashes.View()));
    CHECK(bench.Segment(0, 1) == swing && bench.Segment(0, 0) == recover);
    bench.numbers.Remember(bench.draft, bench.hashes.View());
    bench.allocator.fails = false;
    REQUIRE(bench.Write(false));
    CHECK(bench.Segment(0, 1) == swing && bench.Segment(0, 0) == recover);
}

TEST(EditorAnimation_CompositionNumbersFollowEvents) {
    NumbersBench bench;
    REQUIRE(bench.ready && bench.AddEventsAndCurves());
    const uint32 first = bench.Event(0);
    const uint32 last = bench.Event(1);
    const uint32 track = bench.EventTrack(1);
    const uint32 glow = bench.Curve(1);
    CHECK(first != last && bench.EventTrack(0) != track && bench.Curve(0) != glow);
    CHECK(bench.Event(9) == NoId && bench.EventTrack(9) == NoId && bench.Curve(9) == NoId);

    // 앞의 이벤트를 뒤로 옮기고, 앞의 트랙과 커브를 지운다.
    const uint32 heat = 0;
    REQUIRE(bench.MoveEvent(0, 0.5) && bench.draft.Events().RemoveTrack(0) &&
            bench.draft.Curves().RemoveCurves(Indices({heat})) && bench.Write());
    CHECK(bench.Event(0) == last && bench.Event(1) == first);
    CHECK(bench.EventTrack(0) == track && bench.Curve(0) == glow);

    // 더한 것의 번호를 미리 안다.
    REQUIRE(bench.draft.Events().AddTrack(bench.scene.N("C")) &&
            bench.draft.Curves().AddCurve(bench.scene.N("Fade"), false));
    const uint32 newTrack = bench.EventTrack(1);
    const uint32 newCurve = bench.Curve(1);
    REQUIRE(bench.Write());
    CHECK(bench.EventTrack(1) == newTrack && newTrack != track && newTrack != NoId);
    CHECK(bench.Curve(1) == newCurve && newCurve != glow && newCurve != NoId);
}

TEST(EditorAnimation_CompositionNumbersTellEqualEventsApart) {
    NumbersBench bench;
    REQUIRE(bench.ready && bench.scene.AddEvent(0.25f, 0.0f) && bench.scene.AddEvent(0.25f, 0.0f) &&
            bench.scene.eventTracks.TryPushBack(bench.scene.N("A")));
    bench.scene.events[1].triggerChance = 0.5f;
    REQUIRE(bench.Open());
    const uint32 first = bench.Event(0);
    const uint32 last = bench.Event(1);
    AnimationCompositionDraft before(bench.scene.allocator);
    REQUIRE(before.CopyFrom(bench.draft));
    // 이름과 시간과 트랙이 같고 설정만 다른 두 이벤트다. 하나를 옮겼다 제자리로 가져오면 차례가
    // 바뀐다. 그것을 처음 상태로 보면, 되돌린 뒤 다른 이벤트를 가리킨다.
    REQUIRE(bench.MoveEvent(0, 0.5) && bench.Write() && bench.MoveEvent(1, -0.5) && bench.Write());
    CHECK(bench.draft.Events().Events()[0].triggerChance == 0.5f);
    CHECK(bench.Event(0) == last && bench.Event(1) == first);
    REQUIRE(bench.draft.CopyFrom(before) && bench.Write(false));
    CHECK(bench.Event(0) == first && bench.Event(1) == last);
}

TEST(EditorAnimation_CompositionNumbersLinkUnknownEvents) {
    // 해시를 구하지 못하면 상태를 기억하지 않고 이름과 트랙으로 잇는다.
    NumbersBench bench;
    bench.knowsEvents = false;
    REQUIRE(bench.ready && bench.AddEventsAndCurves());
    const uint32 first = bench.Event(0);
    const uint32 last = bench.Event(1);
    const uint32 swing = bench.Segment(0, 0);
    CHECK(first != last);
    REQUIRE(bench.MoveEvent(0, 0.5) && bench.Write());
    CHECK(bench.Event(0) == last && bench.Event(1) == first && bench.Segment(0, 0) == swing);
}

TEST(EditorAnimation_CompositionNumbersLinkEventsOutside) {
    NumbersBench bench;
    REQUIRE(bench.ready && bench.AddEventsAndCurves());
    const uint32 first = bench.Event(0);
    const uint32 last = bench.Event(1);
    const uint32 trackA = bench.EventTrack(0);
    const uint32 trackB = bench.EventTrack(1);
    const uint32 heat = bench.Curve(0);
    const uint32 glow = bench.Curve(1);
    // 밖에서 앞에 트랙을 넣고, 한 이벤트의 시간을 바꾸고, 커브의 차례를 바꿨다.
    REQUIRE(bench.scene.eventTracks.TryInsert(bench.scene.N("New"), 0));
    bench.scene.events[0].track = 1;
    bench.scene.events[1].track = 2;
    bench.scene.events[1].time = 0.75f;
    const Name name = bench.scene.curves[0].name;
    bench.scene.curves[0].name = bench.scene.curves[1].name;
    bench.scene.curves[1].name = name;
    REQUIRE(bench.Open());
    CHECK(bench.EventTrack(1) == trackA && bench.EventTrack(2) == trackB &&
          bench.EventTrack(0) != trackA && bench.EventTrack(0) != trackB);
    CHECK(bench.Event(0) == first && bench.Event(1) == last);
    CHECK(bench.Curve(0) == glow && bench.Curve(1) == heat);

    // 이름만 바뀐 트랙과 커브는 자리로 잇는다. 이름이 다른 이벤트는 다른 것이다.
    bench.scene.eventTracks[2] = bench.scene.N("Renamed");
    bench.scene.curves[1].name = bench.scene.N("Fade");
    bench.scene.events[0].name = bench.scene.N("Step");
    REQUIRE(bench.Open());
    CHECK(bench.EventTrack(2) == trackB && bench.Curve(1) == heat && bench.Event(1) == last);
    CHECK(bench.Event(0) != first && bench.Event(0) != last);
}

} // namespace rocks::editor::animation_composition_item_numbers_tests
