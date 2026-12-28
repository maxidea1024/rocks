#include "../../../Developer/AnimationTools/Tests/CompositionDraftTestSupport.h"
#include "../Private/Composition/AnimationCompositionItemNumbers.h"
#include "SwitchedAllocator.h"

// 줄, 세그먼트, 섹션의 번호를 잇는 규칙의 시험이다(Docs/Design/AnimationComposition 13.14.3절).
namespace rocks::editor::animation_composition_item_numbers_tests {

using namespace composition_draft_test;

using Numbers = AnimationCompositionItemNumbers;

constexpr uint32 NoId = AnimationCompositionDraft::NoId;

// 장면의 배열이 에셋이다. Open은 에셋을 읽는 것과 같다.
struct NumbersBench {
    NumbersBench() noexcept
        : allocator(scene.allocator), draft(scene.allocator), numbers(allocator) {
        ready = scene.ready && Open();
    }

    bool Open() noexcept {
        return scene.Read(draft).IsOk() && numbers.Read(draft).IsOk();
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

    // 고친 draft를 장면에 쓰고 다시 읽는다. remembers가 거짓이면 밖에서 고친 것과 같다.
    bool Write(bool remembers = true) noexcept {
        if (!draft.Finish()) {
            return false;
        }

        if (remembers) {
            numbers.Remember(draft);
        }

        scene.clips.Clear();
        scene.tracks.Clear();
        scene.sections.Clear();
        bool done = scene.clips.TryAppend(draft.Clips()).IsOk() &&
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
    CHECK(!bench.numbers.Read(bench.draft));
    CHECK(bench.Segment(0, 1) == swing && bench.Segment(0, 0) == recover);
    bench.numbers.Remember(bench.draft);
    bench.allocator.fails = false;
    REQUIRE(bench.Write(false));
    CHECK(bench.Segment(0, 1) == swing && bench.Segment(0, 0) == recover);
}

} // namespace rocks::editor::animation_composition_item_numbers_tests
