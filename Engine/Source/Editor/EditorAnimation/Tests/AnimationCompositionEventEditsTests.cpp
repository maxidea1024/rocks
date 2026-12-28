#include "AnimationCompositionEditsTestBench.h"

#include <AnimationTestFixtures/AimEventSettings.generated.h>
#include <AnimationTestFixtures/AnimationTestFixtures.module.generated.h>
#include <Base/InitializerList.h>

// 컴포지션 편집 클래스가 이벤트와 커브를 읽고 쓰는 것의 시험이다(Docs/Design/AnimationComposition
// 13.16.4절).
namespace rocks::editor::animation_composition_event_edits_tests {

using namespace animation_composition_edits_test_support;
using animation_fixture::AimEventSettings;

using DraftEdit = AnimationCompositionDraftEdit;
using ShownTimes = AnimationCompositionShownTimes;

// 커브 Speed(값 1)와 Glow(값 2)를 더하고 Speed를 timeStretchCurve로 고른다.
bool AddCurves(CompositionBench& bench) noexcept {
    return bench.Modify([&](AnimationComposition& composition) noexcept {
        bool done = true;
        float value = 1.0f;
        for (const StringView name : {StringView("Speed"), StringView("Glow")}) {
            ClipCurve curve(composition.curves.GetAllocator());
            curve.name = bench.N(name);
            done = done && curve.curve.TryAddKey(0.0f, value).IsOk() &&
                   composition.curves.TryPushBack(Move(curve)).IsOk();
            value += 1.0f;
        }

        composition.timeStretchCurve = bench.N("Speed");
        return done;
    });
}

// 이벤트 하나를 offset초만큼 옮긴다.
DraftEdit MoveEvent(uint32 event, double offset) noexcept {
    return DraftEdit::CreateLambda([event, offset](AnimationCompositionDraft& draft) noexcept {
        const AnimationEventMove move{.event = event,
                                      .track = draft.Events().Events()[event].track};
        return draft.Events().MoveEvents(Span<const AnimationEventMove>(&move, 1), offset, 0.0);
    });
}

TEST(EditorAnimation_CompositionCurveEditsAreWritten) {
    CompositionBench bench;
    REQUIRE(bench.ready && AddCurves(bench));
    AnimationCompositionEdits& edits = bench.edits;
    (void)edits.Revision();
    const uint32 speed = edits.CurveNumber(0);
    REQUIRE(edits.Draft().Curves().CurveCount() == 2);

    // 같은 값을 다시 쓰면 기록하지 않는다. 초안이 쥔 것은 달라도 값이 같다.
    REQUIRE(
        edits.Edit("Same", DraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
                       const SharedPtr<const ClipCurve> glow = draft.Curves().Curve(1);
                       return draft.Curves().SetCurve(1, glow->curve);
                   })));
    CHECK(bench.History().UndoCount() == 0);

    REQUIRE(edits.Edit("Rename Curve",
                       DraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
                           return draft.Curves().RenameCurve(0, bench.N("Pace"));
                       })));
    CHECK(bench.History().UndoCount() == 1 && edits.CurveNumber(0) == speed);
    CHECK(bench.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.curves.Size() == 2 && composition.curves[0].name == bench.N("Pace") &&
               composition.timeStretchCurve == bench.N("Pace") &&
               composition.curves[1].curve.Evaluate(0.0f) == 2.0f;
    }));

    // 키만 바꾼 것도 고친 것이다.
    REQUIRE(edits.Edit(
        "Edit Curve", DraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            TangentCurve curve(bench.env.allocator);
            auto key = curve.TryAddKey(0.0f, 5.0f);
            return key ? draft.Curves().SetCurve(1, curve) : Result<void>::Failure(key.Error());
        })));
    CHECK(bench.History().UndoCount() == 2);
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.curves[1].curve.Evaluate(0.0f) == 5.0f;
    }));

    REQUIRE(bench.History().Undo() && bench.History().Undo());
    (void)edits.Revision();
    CHECK(edits.CurveNumber(0) == speed && edits.FindCurve(speed) == Optional<uint32>(0u));
    CHECK(bench.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.curves[0].name == bench.N("Speed") &&
               composition.timeStretchCurve == bench.N("Speed") &&
               composition.curves[1].curve.Evaluate(0.0f) == 2.0f;
    }));
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_CompositionEventTracksAreShownBeforeTheyExist) {
    CompositionBench bench;
    REQUIRE(bench.ready && bench.Modify([](AnimationComposition& composition) noexcept {
        composition.eventTracks.Clear();
        composition.events[0].track = 2;
        return true;
    }));
    AnimationCompositionEdits& edits = bench.edits;
    (void)edits.Revision();
    CHECK(edits.Draft().Events().Tracks().Size() == 3);
    const uint32 track = edits.EventTrackNumber(2);
    CHECK(edits.FindEventTrack(track) == Optional<uint32>(2u));
    // 만든 트랙만으로는 단계가 생기지 않는다.
    REQUIRE(edits.Edit("Same", DraftEdit::CreateLambda([](AnimationCompositionDraft&) noexcept {
                           return Result<void>::Success();
                       })));
    CHECK(bench.History().UndoCount() == 0);
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.eventTracks.IsEmpty();
    }));

    // 다음 편집에 함께 쓴다. 번호는 이어진다.
    REQUIRE(edits.Edit("Move Event", MoveEvent(0, 0.25)));
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.eventTracks.Size() == 3 && composition.events[0].time == 1.75f;
    }));
    CHECK(edits.EventTrackNumber(2) == track);
    REQUIRE(bench.History().Undo());
    (void)edits.Revision();
    CHECK(edits.Draft().Events().Tracks().Size() == 3 && edits.EventTrackNumber(2) == track);
}

TEST(EditorAnimation_CompositionEventNumbersSeeSettings) {
    CompositionBench bench;
    REQUIRE(
        bench.ready && generated::AnimationTestFixtures::RegisterModuleTypes(bench.env.modules) &&
        bench.Modify([&](AnimationComposition& composition) noexcept {
            ClipEvent other;
            other.name = bench.N("Hit");
            other.time = 1.5f;
            if (!other.settings.Emplace<AimEventSettings>(bench.env.types, bench.env.allocator)) {
                return false;
            }

            other.settings.Get<AimEventSettings>()->strength = 0.75f;
            return composition.events.TryPushBack(Move(other)).IsOk();
        }));
    AnimationCompositionEdits& edits = bench.edits;
    (void)edits.Revision();
    const uint32 plain = edits.EventNumber(0);
    const uint32 aimed = edits.EventNumber(1);
    CHECK(plain != aimed);
    // 옮겼다 제자리로 가져오면 차례만 바뀐다. 그것도 고친 것이다.
    REQUIRE(edits.Edit("Move Event", MoveEvent(0, 0.5)));
    CHECK(edits.EventNumber(0) == aimed && edits.FindEvent(plain) == Optional<uint32>(1u));
    REQUIRE(edits.Edit("Move Event", MoveEvent(1, -0.5)));
    CHECK(bench.History().UndoCount() == 2);
    CHECK(edits.EventNumber(0) == aimed && edits.EventNumber(1) == plain);
    REQUIRE(bench.History().Undo() && bench.History().Undo());
    (void)edits.Revision();
    CHECK(edits.EventNumber(0) == plain && edits.EventNumber(1) == aimed);
}

TEST(EditorAnimation_CompositionEventAndCurveProblems) {
    CompositionBench bench;
    REQUIRE(bench.ready && AddCurves(bench) &&
            bench.Modify([&](AnimationComposition& composition) noexcept {
                ClipEvent early;
                early.name = bench.N("Step");
                early.time = 0.5f;
                early.track = 7;
                composition.curves[1].name = bench.N("Speed");
                return composition.events.TryInsert(Move(early), 0).IsOk();
            }));
    AnimationCompositionEdits& edits = bench.edits;
    (void)edits.Revision();
    REQUIRE(edits.FindEventIssue(0) != nullptr && edits.FindCurveIssue(1) != nullptr);
    CHECK(edits.FindEventIssue(0)->issue == AnimationCompositionIssue::Event);
    CHECK(edits.FindEventIssue(0)->clipIssue == ClipIssue::EventTrack);
    CHECK(edits.FindCurveIssue(1)->issue == AnimationCompositionIssue::Curve);
    CHECK(edits.FindEventIssue(1) == nullptr && edits.FindCurveIssue(0) == nullptr);
    CHECK(edits.FindEventIssue(9) == nullptr && edits.FindCurveIssue(9) == nullptr);

    // 끄는 동안 차례가 바뀌어도 제 이벤트에 있다.
    const uint32 hit = edits.EventNumber(1);
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview(
        "Move Event", DraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
            const AnimationEventMove move{.event = 1, .track = 0};
            auto moved =
                draft.Events().MoveEvents(Span<const AnimationEventMove>(&move, 1), -1.25, 0.0);
            draft.Events().Sort();
            return moved;
        })));
    CHECK(edits.FindEvent(hit) == Optional<uint32>(0u) &&
          edits.FindStoredEvent(hit) == Optional<uint32>(1u));
    CHECK(edits.FindEventIssue(0) == nullptr && edits.FindEventIssue(1) != nullptr);
    edits.EndEdit(false);
}

// 트랙이 없는 에셋은 검사가 모든 번호를 받는다. 초안이 만들지 않은 트랙의 이벤트는 문제다.
TEST(EditorAnimation_CompositionEventOnAMissingTrack) {
    CompositionBench bench;
    REQUIRE(bench.ready && bench.Modify([](AnimationComposition& composition) noexcept {
        composition.eventTracks.Clear();
        composition.events[0].track = 100000;
        return true;
    }));
    AnimationCompositionEdits& edits = bench.edits;
    (void)edits.Revision();
    CHECK(edits.Draft().Events().Tracks().Size() == 1);
    REQUIRE(edits.FindEventIssue(0) != nullptr);
    CHECK(edits.FindEventIssue(0)->clipIssue == ClipIssue::EventTrack);

    // 만들어 보이는 트랙의 이벤트는 문제가 아니다.
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.events[0].track = 7;
        return true;
    }));
    (void)edits.Revision();
    CHECK(edits.Draft().Events().Tracks().Size() == 8 && edits.FindEventIssue(0) == nullptr);
}

TEST(EditorAnimation_CompositionPreviewDecidesTitleAndTimes) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    CHECK(edits.ShownTimes() == ShownTimes::Edited);
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview("Trim Event", MoveEvent(0, -0.5), ShownTimes::Stored));
    CHECK(edits.ShownTimes() == ShownTimes::Stored);
    CHECK(edits.Draft().Events().Events()[0].time == 1.0f &&
          edits.TimeDraft().Events().Events()[0].time == 1.5f);
    // 실패한 것은 이름과 보일 시간도 바꾸지 않는다.
    CHECK(!edits.Preview("Move Segment", CompositionBench::MoveOne(0, 9, 1.0)));
    CHECK(edits.ShownTimes() == ShownTimes::Stored);
    REQUIRE(edits.Preview("Move Event", MoveEvent(0, 0.25)));
    CHECK(edits.ShownTimes() == ShownTimes::Edited &&
          edits.TimeDraft().Events().Events()[0].time == 1.75f);
    edits.EndEdit(true);
    CHECK(bench.History().UndoCount() == 1 && bench.History().NextUndoTitle() == "Move Event");

    // 보일 시간은 묶음과 함께 끝난다.
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview("Trim Event", MoveEvent(0, -0.5), ShownTimes::Stored));
    edits.EndEdit(false);
    CHECK(edits.ShownTimes() == ShownTimes::Edited && bench.History().UndoCount() == 1);
    // 옮긴 것이 없으면 기록하지 않는다.
    REQUIRE(edits.BeginEdit());
    edits.EndEdit(true);
    CHECK(bench.History().UndoCount() == 1 && bench.failures == 0);
}

} // namespace rocks::editor::animation_composition_event_edits_tests
