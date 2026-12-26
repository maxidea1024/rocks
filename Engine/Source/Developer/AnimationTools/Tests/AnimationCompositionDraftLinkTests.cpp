#include "CompositionDraftTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/RandomStream.h>

// 컴포지션 초안의 연결된 시간과 마무리 시험이다(Docs/Design/AnimationComposition 13.4.2, 13.4.3,
// 13.13절).
using namespace rocks;
namespace animation_composition_draft_link_tests_file {

#if ROCKS_WITH_EDITOR_DATA

using namespace rocks::composition_draft_test;
using Link = AnimationLinkMethod;

namespace {

// 이벤트 하나를 가진 장면을 고친 뒤 그 이벤트를 돌려준다.
template <class Edit>
ClipEvent EventAfter(float time, float duration, Link method, Edit&& edit) noexcept {
    DraftScene scene;
    AnimationCompositionDraft draft(scene.allocator);
    CHECK(scene.ready && scene.AddEvent(time, duration, method) && scene.Read(draft));
    CHECK(edit(draft));
    CHECK(draft.Finish());
    return draft.Events().Events().IsEmpty() ? ClipEvent{} : draft.Events().Events()[0];
}

bool InsertFront(AnimationCompositionDraft& draft) noexcept {
    return draft.InsertSegment(0, 0.0, MakeClip(Fresh, 0.25)).IsOk();
}

bool SwapFirst(AnimationCompositionDraft& draft) noexcept {
    const uint32 first[] = {0};
    return draft.MoveSegments(0, Indices(first), 9.0).IsOk();
}

bool RemoveSegment(AnimationCompositionDraft& draft, uint32 segment) noexcept {
    const AnimationCompositionSegmentIndex removed[] = {{0, segment}};
    return draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(removed, 1)).IsOk();
}

} // namespace

// 세그먼트의 자리가 바뀔 때: Absolute는 그대로, 나머지는 따라간다.
TEST(AnimationCompositionDraft_LinksFollowMoves) {
    CHECK(EventAfter(1.25f, 0.0f, Link::Absolute, InsertFront).time == 1.25f);
    CHECK(EventAfter(1.25f, 0.0f, Link::Relative, InsertFront).time == 1.5f);
    CHECK(EventAfter(1.25f, 0.0f, Link::Proportional, InsertFront).time == 1.5f);
    // Swing 0–1과 Recover 1–1.5의 순서를 바꾸면 Recover가 0에서 시작한다.
    CHECK(EventAfter(1.25f, 0.0f, Link::Relative, SwapFirst).time == 0.25f);
    CHECK(EventAfter(0.75f, 0.125f, Link::Relative, SwapFirst).time == 1.25f);
    // 경계에 있으면 뒤의 세그먼트다. 조금 어긋나도 같다.
    CHECK(EventAfter(1.0f, 0.0f, Link::Relative, SwapFirst).time == 0.0f);
    CHECK(Near(EventAfter(0.99995f, 0.0f, Link::Relative, SwapFirst).time, 0.0));
    // 트랙의 끝에는 뒤의 것이 없으므로 마지막 세그먼트다.
    CHECK(EventAfter(1.5f, 0.0f, Link::Relative, InsertFront).time == 1.75f);
}

// 세그먼트의 길이가 바뀔 때: Relative는 초를, Proportional은 비율을 지킨다.
TEST(AnimationCompositionDraft_LinksFollowLength) {
    const auto half = [](AnimationCompositionDraft& draft) noexcept {
        return draft.SetSegment(0, 0, MakeSegment(0, 0.0f, 1.0f, 2.0f)).IsOk();
    };
    const auto twice = [](AnimationCompositionDraft& draft) noexcept {
        return draft.SetSegment(0, 0, MakeSegment(0, 0.0f, 1.0f, 0.5f)).IsOk();
    };
    CHECK(EventAfter(0.25f, 0.0f, Link::Relative, half).time == 0.25f);
    CHECK(EventAfter(0.25f, 0.0f, Link::Proportional, half).time == 0.125f);
    CHECK(EventAfter(0.25f, 0.0f, Link::Proportional, twice).time == 0.5f);
    // 짧아진 끝을 넘으면 끝에서 한 프레임 앞이다. 그래야 다음 편집에서도 같은 세그먼트를 따라간다.
    CHECK(EventAfter(0.75f, 0.0f, Link::Relative, half).time == 0.46875f);
    const auto halfThenInsert = [&](AnimationCompositionDraft& draft) noexcept {
        return half(draft) && draft.Finish().IsOk() && SwapFirst(draft);
    };
    CHECK(EventAfter(0.75f, 0.0f, Link::Relative, halfThenInsert).time == 0.96875f);
    // Upper에 연결하면 Default의 변화를 따르지 않는다.
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddEvent(0.75f, 0.0f, Link::Relative, scene.N("Upper")));
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && half(draft) && draft.Finish());
    CHECK(draft.Events().Events()[0].time == 0.75f);
}

// 구간 이벤트: 시작과 끝이 각자의 세그먼트를 따라가고, 세그먼트 안에서 끝나는 구간은 다음 것을
// 따르지 않으며, 순서가 뒤집히면 앞의 길이를 지킨다.
TEST(AnimationCompositionDraft_LinksRanges) {
    ClipEvent event = EventAfter(0.5f, 0.5f, Link::Relative, InsertFront);
    CHECK(event.time == 0.75f && event.duration == 0.5f);
    // 1초에서 끝나는 구간은 Swing의 것이다. Recover가 길어져도 그대로다.
    const auto growSecond = [](AnimationCompositionDraft& draft) noexcept {
        return draft.SetSegment(0, 1, MakeSegment(1, 0.0f, 0.5f, 0.25f)).IsOk();
    };
    event = EventAfter(0.5f, 0.5f, Link::Proportional, growSecond);
    CHECK(event.time == 0.5f && event.duration == 0.5f);
    // 0.5에서 1.25까지: Recover가 네 배로 길어지면 끝이 2초로 간다.
    event = EventAfter(0.5f, 0.75f, Link::Proportional, growSecond);
    CHECK(event.time == 0.5f && event.duration == 1.5f);
    // 순서를 바꾸면 시작은 1.0, 끝은 0.25가 되어 뒤집힌다. 끝을 넘지 않게 마무리가 자른다.
    event = EventAfter(0.5f, 0.75f, Link::Relative, SwapFirst);
    CHECK(event.time == 1.0f && event.duration == 0.5f);
    // 끝의 세그먼트만 지우면 앞의 길이를 지키고 연결도 남는다.
    const auto removeSecond = [](AnimationCompositionDraft& draft) noexcept {
        return RemoveSegment(draft, 1) && draft.InsertSegment(0, 9.0, MakeClip(Fresh, 1.0)).IsOk();
    };
    event = EventAfter(0.5f, 0.75f, Link::Relative, removeSecond);
    CHECK(event.time == 0.5f && event.duration == 0.75f && event.linkMethod == Link::Relative);
}

// 연결된 세그먼트를 지우면 시간은 그대로이고 연결이 풀린다. 세그먼트가 없는 시간은 그대로다.
TEST(AnimationCompositionDraft_UnlinksRemoved) {
    const auto removeFirst = [](AnimationCompositionDraft& draft) noexcept {
        return RemoveSegment(draft, 0) && draft.InsertSegment(0, 9.0, MakeClip(Fresh, 2.0)).IsOk();
    };
    ClipEvent event = EventAfter(0.75f, 0.125f, Link::Relative, removeFirst);
    CHECK(event.time == 0.75f && event.duration == 0.125f && event.linkMethod == Link::Absolute);
    event = EventAfter(1.25f, 0.0f, Link::Relative, removeFirst);
    CHECK(event.time == 0.25f && event.linkMethod == Link::Relative);

    DraftScene scene;
    REQUIRE(scene.ready && scene.AddEvent(1.25f, 0.0f, Link::Relative, scene.N("Upper")));
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && draft.InsertSegment(1, 0.0, MakeClip(Fresh, 1.0)) &&
            draft.Finish());
    CHECK(draft.Events().Events()[0].time == 1.25f &&
          draft.Events().Events()[0].linkMethod == Link::Relative);
}

// 섹션도 따라가지만 첫 섹션은 늘 0초다.
TEST(AnimationCompositionDraft_LinksSections) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("Late", 1.0f, Link::Relative));
    scene.sections[0].linkMethod = Link::Relative;
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && InsertFront(draft));
    CHECK(draft.Sections()[0].startTime == 0.0f && draft.Sections()[1].startTime == 1.25f);
    // Recover를 맨 앞으로 옮기면 첫 섹션과 겹친다. 어느 것을 옮길지 정할 수 없으므로 그대로 둔다.
    const uint32 last[] = {2};
    REQUIRE(draft.MoveSegments(0, Indices(last), -9.0) && draft.Finish());
    CHECK(draft.Sections()[0].name == scene.N("Intro") && draft.Sections()[1].startTime == 0.0f);

    draft.SetLinkMethods(Link::Proportional);
    CHECK(draft.SetLinkSlots(scene.N("Nowhere")).Error() == ErrorCode::NotFound);
    REQUIRE(draft.SetLinkSlots(scene.N("Upper")));
    CHECK(draft.Sections()[1].linkMethod == Link::Proportional &&
          draft.Sections()[1].linkSlot == scene.N("Upper"));
}

// 슬롯의 이름과 첫 줄이 바뀔 때의 연결: 빈 이름은 앞의 첫 줄을 계속 가리킨다.
TEST(AnimationCompositionDraft_LinksFollowTracks) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddEvent(0.25f, 0.0f, Link::Relative) &&
            scene.AddEvent(0.5f, 0.0f, Link::Relative, scene.N("Upper")) &&
            scene.AddEvent(0.75f, 0.0f, Link::Relative, scene.N("Nowhere")));
    const auto slot = [&](const AnimationCompositionDraft& draft, uint32 event) noexcept {
        return draft.Events().Events()[event].linkSlot;
    };

    AnimationCompositionDraft moved(scene.allocator);
    REQUIRE(scene.Read(moved) && moved.MoveTrackToFront(1));
    CHECK(slot(moved, 0) == scene.N("Default") && slot(moved, 1) == scene.N("Upper") &&
          slot(moved, 2) == scene.N("Default") && moved.SyncSlot() == scene.N("Default"));

    AnimationCompositionDraft removed(scene.allocator);
    REQUIRE(scene.Read(removed) && removed.RemoveTrack(0));
    CHECK(slot(removed, 0).IsNone() && slot(removed, 1) == scene.N("Upper") &&
          slot(removed, 2).IsNone() && removed.SyncSlot().IsNone());
    CHECK(removed.Events().Events()[0].linkMethod == Link::Absolute &&
          removed.Events().Events()[1].linkMethod == Link::Relative &&
          removed.Events().Events()[2].linkMethod == Link::Absolute);

    scene.syncSlot = scene.N("Upper");
    AnimationCompositionDraft renamed(scene.allocator);
    REQUIRE(scene.Read(renamed) && renamed.SetTrackSlot(1, scene.N("Arms")));
    CHECK(slot(renamed, 0).IsNone() && slot(renamed, 1) == scene.N("Arms") &&
          renamed.SyncSlot() == scene.N("Arms"));
    // 다른 줄의 슬롯도 받는다. 뒤의 줄을 바꾸면 그 이름의 연결은 앞의 줄에 남는다.
    REQUIRE(renamed.SetTrackSlot(1, scene.N("Default")));
    REQUIRE(renamed.SetTrackSlot(1, scene.N("Face")));
    CHECK(slot(renamed, 1) == scene.N("Default"));
    CHECK(renamed.SetTrackSlot(1, Name{}).Error() == ErrorCode::InvalidArgument);
}

// 마무리: 섹션 정렬, 끝을 넘은 섹션 여럿, 기본 섹션, 없는 섹션을 가리키는 연결. 두 번 불러도 같다.
TEST(AnimationCompositionDraft_FinishesSections) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("C", 4.0f) && scene.AddSection("A", 1.4375f) &&
            scene.AddSection("B", 3.0f) && scene.AddSection("Low", 0.5f));
    scene.sections[0].nextSection = scene.N("Nowhere");
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    for (uint32 pass = 0; pass < 2; ++pass) {
        REQUIRE(draft.Finish() && draft.Sections().Size() == 5);
        // 끝은 1.5초다. 넘은 둘이 한 프레임씩 띄워 앉고 A도 자리를 내준다.
        CHECK(draft.Sections()[0].name == scene.N("Intro") &&
              draft.Sections()[0].nextSection.IsNone());
        CHECK(draft.Sections()[1].name == scene.N("Low") && draft.Sections()[1].startTime == 0.5f);
        CHECK(draft.Sections()[2].name == scene.N("A") &&
              draft.Sections()[2].startTime == 1.40625f);
        CHECK(draft.Sections()[3].name == scene.N("B") && draft.Sections()[3].startTime == 1.4375f);
        CHECK(draft.Sections()[4].name == scene.N("C") &&
              draft.Sections()[4].startTime == 1.46875f);
    }

    scene.sections.Clear();
    REQUIRE(scene.Read(draft) && draft.Finish());
    REQUIRE(draft.Sections().Size() == 1);
    CHECK(draft.Sections()[0].name == scene.N("Default") && draft.Sections()[0].startTime == 0.0f);
}

// 길이가 0이거나 길이를 모르는 클립이 있으면 끝을 넘은 것을 옮기지 않는다.
TEST(AnimationCompositionDraft_KeepsWhenLengthUnknown) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("Late", 5.0f) && scene.AddEvent(6.0f, 1.0f));
    scene.clips[1].length = 0.0;
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && draft.Finish());
    CHECK(draft.Length() == 1.5 && draft.Sections()[1].startTime == 5.0f &&
          draft.Events().Events()[0].time == 6.0f);
    // 길이를 모르는 세그먼트도 옮기고 지울 수 있다. 지우면 다시 맞춘다.
    REQUIRE(SwapFirst(draft) && RemoveSegment(draft, 0) && draft.Finish());
    CHECK(draft.Length() == 1.0 && draft.Sections()[1].startTime == 0.96875f &&
          draft.Events().Events()[0].time == 0.96875f);

    REQUIRE(scene.Read(draft));
    const AnimationCompositionSegmentIndex all[] = {{0, 0}, {0, 1}, {1, 0}};
    REQUIRE(draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(all, 3)) &&
            draft.Finish());
    CHECK(draft.Length() == 0.0 && draft.Clips().IsEmpty() &&
          draft.Sections()[1].startTime == 5.0f && draft.Events().Events()[0].time == 6.0f);
}

// 무작위로 고쳐도 배열의 규칙(4.3절)을 지킨다. 섹션의 시작이 겹치는 것만 남을 수 있다.
TEST(AnimationCompositionDraft_RandomEdits) {
    constexpr uint64 Seed = 0x41434D3130ull;
    constexpr uint32 Rounds = 1000;
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddSection("A", 0.5f, Link::Relative) &&
            scene.AddSection("B", 1.0f, Link::Proportional) &&
            scene.AddEvent(0.25f, 0.0f, Link::Relative) &&
            scene.AddEvent(0.5f, 0.75f, Link::Proportional) &&
            scene.AddEvent(1.25f, 0.25f, Link::Relative, scene.N("Upper")));
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    RandomStream random(Seed);
    for (uint32 round = 0; round < Rounds; ++round) {
        const uint32 track = random.NextUInt32Below(draft.TrackCount());
        const uint32 count = draft.SegmentCount(track);
        const uint32 segment = count == 0 ? 0 : random.NextUInt32Below(count);
        const uint32 picked[] = {segment};
        const double offset = random.NextDouble01() * 4.0 - 2.0;
        switch (random.NextUInt32Below(7)) {
        case 0:
            CHECK(draft.InsertSegment(track, offset,
                                      MakeClip(Swing + random.NextUInt32Below(2), 1.0)));
            break;
        case 1:
            CHECK(count == 0 || draft.MoveSegments(track, Indices(picked), offset));
            break;
        case 2:
            CHECK(count == 0 ||
                  draft.TrimSegment(track, segment, random.NextBool() ? Edge::Front : Edge::Back,
                                    offset));
            break;
        case 3:
            if (count > (track == 0 ? 1u : 0u)) {
                const AnimationCompositionSegmentIndex removed[] = {{track, segment}};
                CHECK(
                    draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(removed, 1)));
            }

            break;
        case 4:
            CHECK(draft.MoveSections(Indices(picked).Slice(0, segment < 3 ? 1 : 0), offset));
            break;
        case 5:
            CHECK(draft.Events().MoveEvents(Indices(picked).Slice(0, segment < 3 ? 1 : 0), offset,
                                            0));
            break;
        default:
            CHECK(draft.ReplaceSegmentClip(0, 0, MakeClip(Fresh, 0.75)));
            break;
        }

        REQUIRE(draft.Finish());
        const double length = draft.Length();
        REQUIRE(length > 0.0);
        float last = 0.0f;
        for (uint32 index = 0; index < draft.Sections().Size(); ++index) {
            const float start = draft.Sections()[index].startTime;
            CHECK(start >= last && start < static_cast<float>(length));
            CHECK(index != 0 || start == 0.0f);
            last = start;
        }

        last = 0.0f;
        for (const ClipEvent& event : draft.Events().Events()) {
            CHECK(event.time >= last && event.duration >= 0.0f);
            CHECK(static_cast<double>(event.time) + event.duration <= length + 1.0e-4);
            last = event.time;
        }

        CHECK(draft.Events().Events().Size() == 3 && draft.Sections().Size() == 3);
        // 구간은 구간으로 남는다.
        uint32 ranges = 0;
        for (const ClipEvent& event : draft.Events().Events()) {
            ranges += event.duration > 0.0f ? 1u : 0u;
        }

        CHECK(ranges == 2);
        for (uint32 at = 0; at < draft.TrackCount(); ++at) {
            for (const AnimationCompositionSegment& value : draft.SlotTracks()[at].segments) {
                REQUIRE(value.clip < draft.Clips().Size());
                CHECK(value.clipStartTime >= 0.0f && value.clipStartTime < value.clipEndTime &&
                      static_cast<double>(value.clipEndTime) <=
                          draft.Clips()[value.clip].length + 1.0e-4);
            }
        }
    }
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_composition_draft_link_tests_file
