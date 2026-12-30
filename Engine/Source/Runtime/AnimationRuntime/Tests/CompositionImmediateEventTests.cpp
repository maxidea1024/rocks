#include "CompositionPlayerTestSupport.h"

#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 즉시 이벤트 시험이다(Docs/Design/AnimationComposition 6.6, 6.8, 8.2절): 프레임을 나누는 방법,
// 이벤트가 놓인 쪽, 구간 이벤트의 끝, 처리기의 조작, 되풀이 한도.
namespace rocks::test {
namespace composition_immediate_tests_file {

using namespace composition_player_fixture;

struct ExpectedStep {
    Phase phase = Phase::Triggered;
    float time = 0.0f;
    bool reachedEnd = false;
};

// Ticked를 뺀 이벤트가 순서대로 expected와 같은지다.
bool StepsAre(const PlayerFixture& fixture, std::initializer_list<ExpectedStep> expected) noexcept {
    const ExpectedStep* next = expected.begin();
    for (const SeenEvent& seen : fixture.events) {
        if (seen.phase == Phase::Ticked) {
            continue;
        }

        if (next == expected.end() || seen.phase != next->phase || seen.time != next->time ||
            seen.reachedEnd != next->reachedEnd) {
            return false;
        }

        ++next;
    }

    return next == expected.end();
}

// 섹션 하나가 전부이고 끝에서 멈추는 length초 자료다.
MutableData MakeSingle(PlayerFixture& fixture, float length) noexcept {
    const MutableData data = fixture.MakeEmpty("Body", length);
    if (!data || !fixture.AddSection(*data, "A", 0.0f, "")) {
        return {};
    }

    data->autoBlendOut = false;
    return data;
}

// data를 처음부터 total초 재생한다. pieces번으로 똑같이 나눈다.
bool PlayInPieces(PlayerFixture& fixture, const MutableData& data, double total,
                  uint32 pieces) noexcept {
    fixture.player.EndAll();
    AnimationCompositionEvent event;
    while (fixture.player.NextImmediateEvent(event)) {
    }

    fixture.DrainNotices();
    fixture.Forget();
    if (fixture.Play(data).IsNull()) {
        return false;
    }

    for (uint32 piece = 0; piece < pieces; ++piece) {
        if (!fixture.Frame(total / static_cast<double>(pieces))) {
            return false;
        }
    }

    return true;
}

// 이벤트의 시각이 프레임의 끝과 반올림만큼 달라도 한 번씩만 난다. 다른 재생의 이벤트에 맞춰 멈춰도
// 같다.
TEST(CompositionImmediate_FrameEndRounding) {
    constexpr uint32 EventCount = 39;
    constexpr float Spacing = 0.05f;
    // 두 재생의 이벤트가 거의 같지만 정확히 같지는 않은 시각에 놓이게 한다.
    constexpr float OtherRate = 3.0f;
    constexpr double Total = 2.5;
    for (const double delta : {1.0 / 60.0, 1.0 / 30.0, 0.05, 0.1}) {
        PlayerFixture fixture;
        const MutableData data = fixture.Make("Body");
        const MutableData other = fixture.MakeEmpty("Face", 2.0f * OtherRate);
        REQUIRE(data && other && fixture.AddSection(*other, "A", 0.0f, ""));
        for (uint32 index = 1; index <= EventCount; ++index) {
            const float time = Spacing * static_cast<float>(index);
            REQUIRE(fixture.AddEvent(*data, time, 0.0f, true) &&
                    fixture.AddEvent(*other, time * OtherRate, 0.0f, true));
        }

        AnimationCompositionPlaySettings fast;
        fast.playRate = OtherRate;
        const AnimationCompositionHandle first = fixture.Play(data);
        const AnimationCompositionHandle second = fixture.Play(other, fast);
        REQUIRE(!first.IsNull() && !second.IsNull());
        for (double time = 0.0; time < Total; time += delta) {
            REQUIRE(fixture.Frame(delta));
        }

        uint32 firstCount = 0;
        uint32 secondCount = 0;
        for (const SeenEvent& seen : fixture.events) {
            uint32& count = seen.handle == first.id ? firstCount : secondCount;
            const float rate = seen.handle == first.id ? 1.0f : OtherRate;
            ++count;
            CHECK(seen.time == Spacing * static_cast<float>(count) * rate);
        }

        CHECK(firstCount == EventCount && secondCount == EventCount);
    }
}

// 클립이 반복하는 자리에서는 앞 반복의 끝 이벤트와 다음 반복의 처음 이벤트가 모두 난다.
TEST(CompositionImmediate_BothSidesOfBoundary) {
    PlayerFixture fixture;
    const MutableData data = MakeSingle(fixture, 2.0f);
    REQUIRE(data && fixture.AddClipTrack(*data, 1.0f, 1.0f, 2) &&
            fixture.AddClipEvent(*data, 0, 0.0f, 0.0f) &&
            fixture.AddClipEvent(*data, 0, 1.0f, 0.0f));
    for (const uint32 pieces : {1u, 2u, 16u}) {
        REQUIRE(PlayInPieces(fixture, data, 2.0, pieces));
        CHECK(StepsAre(fixture, {{Phase::Triggered, 0.0f, true},
                                 {Phase::Triggered, 1.0f, true},
                                 {Phase::Triggered, 0.0f, true},
                                 {Phase::Triggered, 1.0f, true}}));
    }
}

// 반복마다 구간 이벤트의 시작과 끝을 부른다. 세그먼트가 구간을 자르면 그 자리에서 끝난다.
TEST(CompositionImmediate_StatesInLoops) {
    PlayerFixture fixture;
    const MutableData whole = MakeSingle(fixture, 2.0f);
    REQUIRE(whole && fixture.AddClipTrack(*whole, 1.0f, 1.0f, 2) &&
            fixture.AddClipEvent(*whole, 0, 0.25f, 0.25f));
    // 2초 클립의 앞 1초만 두 번 쓴다. 구간 [0.5, 1.5]는 1초에서 잘린다.
    const MutableData cut = MakeSingle(fixture, 2.0f);
    REQUIRE(cut && fixture.AddClipTrack(*cut, 2.0f, 1.0f, 2) &&
            fixture.AddClipEvent(*cut, 0, 0.5f, 1.0f));
    for (const uint32 pieces : {1u, 2u, 3u, 16u}) {
        REQUIRE(PlayInPieces(fixture, whole, 2.0, pieces));
        CHECK(StepsAre(fixture, {{Phase::Began, 0.25f, false},
                                 {Phase::Ended, 0.25f, true},
                                 {Phase::Began, 0.25f, false},
                                 {Phase::Ended, 0.25f, true}}));
        REQUIRE(PlayInPieces(fixture, cut, 1.75, pieces));
        CHECK(StepsAre(fixture, {{Phase::Began, 0.5f, false},
                                 {Phase::Ended, 0.5f, false},
                                 {Phase::Began, 0.5f, false}}));
    }
}

// 시작을 부른 자리에서 바로 멈춰도 구간 이벤트는 진행 중이다.
TEST(CompositionImmediate_PauseAtBegan) {
    PlayerFixture fixture;
    const MutableData data = MakeSingle(fixture, 2.0f);
    REQUIRE(data && fixture.AddEvent(*data, 0.0f, 0.5f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.25, [&](const AnimationCompositionEvent& event) noexcept {
        if (event.phase == Phase::Began) {
            CHECK(fixture.player.SetPaused(event.handle, true));
        }
    }));
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.EventsAre({{handle.id, Phase::Began, 0.0f, true},
                             {handle.id, Phase::Ticked, 0.0f, true},
                             {handle.id, Phase::Ticked, 0.0f, true}}));
    fixture.Forget();
    REQUIRE(fixture.player.SetPaused(handle, false) && fixture.Frame(0.25) && fixture.Frame(0.25));
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Ticked, 0.0f, true}, {handle.id, Phase::Ended, 0.0f, true}}));
}

// 역재생이 구간의 끝에 닿고 아주 짧은 시간이 남아도 시작은 한 번만 난다.
TEST(CompositionImmediate_BackwardTinyRemainder) {
    constexpr double Delta = 1.0 / 60.0;
    constexpr uint32 FramesInside = 75;
    constexpr uint32 FramesToEnd = 30;
    PlayerFixture fixture;
    const MutableData data = MakeSingle(fixture, 2.0f);
    REQUIRE(data && fixture.AddEvent(*data, 0.5f, 0.5f, true));
    AnimationCompositionPlaySettings backward;
    backward.playRate = -1.0f;
    backward.startPosition = 2.0f;
    REQUIRE(!fixture.Play(data, backward).IsNull());
    for (uint32 frame = 0; frame < FramesInside; ++frame) {
        REQUIRE(fixture.Frame(Delta));
    }

    CHECK(StepsAre(fixture, {{Phase::Began, 0.5f, false}}));
    for (uint32 frame = 0; frame < FramesToEnd; ++frame) {
        REQUIRE(fixture.Frame(Delta));
    }

    CHECK(StepsAre(fixture, {{Phase::Began, 0.5f, false}, {Phase::Ended, 0.5f, true}}));
}

// 처리기가 EndAll을 부르면 이번 프레임에 이미 끝난 재생의 일반 구간 이벤트도 끝난다.
TEST(CompositionImmediate_EndAllAfterNaturalEnd) {
    PlayerFixture fixture;
    const MutableData body = fixture.Make("Body");
    const MutableData face = fixture.Make("Face");
    REQUIRE(body && face && fixture.AddEvent(*body, 0.25f, 1.0f, false) &&
            fixture.AddEvent(*face, 1.0f, 0.0f, true));
    const AnimationCompositionHandle first = fixture.Play(body);
    const AnimationCompositionHandle second = fixture.Play(face);
    REQUIRE(fixture.Frame(0.5) && fixture.player.Stop(first));
    fixture.DrainNotices();
    fixture.Forget();
    REQUIRE(fixture.Frame(0.75, [&](const AnimationCompositionEvent&) noexcept {
        CHECK(!fixture.player.Find(first));
        fixture.player.EndAll();
    }));
    CHECK(fixture.EventsAre(
        {{second.id, Phase::Triggered, 1.0f, true}, {first.id, Phase::Ended, 0.25f, false}}));
    CHECK(fixture.NoticesAre(
        {{first.id, Kind::Ended, {}, true}, {second.id, Kind::Ended, {}, true}}));
}

// 같은 시각에서 끝없이 되풀이되는 처리기는 한도에서 멈추고, 다음 프레임은 다시 흐른다.
TEST(CompositionImmediate_StationaryLimit) {
    // 스펙 6.6절의 한도다.
    constexpr usize Limit = 256;
    PlayerFixture fixture;
    const MutableData data = MakeSingle(fixture, 2.0f);
    REQUIRE(data && fixture.AddEvent(*data, 0.25f, 0.5f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(1.0, [&](const AnimationCompositionEvent& event) noexcept {
        if (event.phase != Phase::Ticked) {
            const float rate = event.phase == Phase::Began ? 1.0f : -1.0f;
            CHECK(fixture.player.SetPlayRate(event.handle, rate));
        }
    }));
    CHECK(fixture.events.Size() > Limit && fixture.events.Size() < Limit * 2);
    CHECK(fixture.IsAt(handle, "A", 0.75f) && fixture.HasWeight(handle, 1.0f));
    REQUIRE(fixture.player.SetPlayRate(handle, 1.0f) && fixture.Frame(0.5));
    CHECK(fixture.IsAt(handle, "A", 1.25f));

    // 처리기가 자기를 계속 다시 재생해도 멈춘다.
    const MutableData again = fixture.Make("Body");
    REQUIRE(again && fixture.AddEvent(*again, 0.0f, 0.0f, true));
    fixture.Forget();
    REQUIRE(!fixture.Play(again).IsNull());
    REQUIRE(fixture.Frame(0.25, [&](const AnimationCompositionEvent& event) noexcept {
        if (event.phase == Phase::Triggered) {
            CHECK(!fixture.Play(again).IsNull());
        }
    }));
    usize triggeredCount = 0;
    for (const SeenEvent& seen : fixture.events) {
        triggeredCount += seen.phase == Phase::Triggered ? 1 : 0;
    }

    CHECK(triggeredCount == Limit);
}

// 처리기가 돌아온 뒤에는 이미 다음 섹션이다. 밖에서 멈추거나 앞 섹션의 연결을 바꿔도 되돌아가지
// 않고, 통지는 한 번 나온다.
TEST(CompositionImmediate_ChangeAfterSectionEnd) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 1.0f, 0.0f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(1.0));
    CHECK(fixture.events.Size() == 1 && fixture.IsAt(handle, "B", 1.0f));
    fixture.Forget();
    REQUIRE(fixture.player.SetPaused(handle, true));
    CHECK(fixture.IsAt(handle, "B", 1.0f));
    REQUIRE(fixture.player.SetPaused(handle, false) &&
            fixture.player.SetNextSection(handle, fixture.N("A"), fixture.N("A")));
    CHECK(fixture.IsAt(handle, "B", 1.0f));
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.events.IsEmpty() && fixture.IsAt(handle, "B", 1.25f));
    CHECK(fixture.NoticesAre({{handle.id, Kind::SectionChanged, fixture.N("B")}}));
}

// 섹션 시작의 즉시 이벤트에서 바로 떠나도 그 섹션의 통지가 나온다.
TEST(CompositionImmediate_JumpAtSectionStart) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddClipTrack(*data, 1.0f, 1.0f, 2) &&
            fixture.AddClipEvent(*data, 0, 0.0f, 0.0f));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5));
    fixture.Forget();
    bool jumped = false;
    REQUIRE(fixture.Frame(0.75, [&](const AnimationCompositionEvent& event) noexcept {
        if (!jumped) {
            jumped = true;
            CHECK(fixture.IsAt(event.handle, "B", 1.0f));
            CHECK(fixture.player.JumpToSection(event.handle, fixture.N("A")));
        }
    }));
    CHECK(StepsAre(fixture, {{Phase::Triggered, 0.0f, true}, {Phase::Triggered, 0.0f, true}}));
    CHECK(fixture.IsAt(handle, "A", 0.25f));
    CHECK(fixture.NoticesAre({{handle.id, Kind::SectionChanged, fixture.N("B")},
                              {handle.id, Kind::SectionChanged, fixture.N("A")}}));
}

// 한 바퀴를 정확히 돈 자리에서 배율을 바꿔도 처음의 이벤트가 바퀴마다 난다.
TEST(CompositionImmediate_ChangeAtLap) {
    PlayerFixture fixture;
    const MutableData data = fixture.MakeEmpty("Body", 1.0f);
    REQUIRE(data && fixture.AddSection(*data, "A", 0.0f, "A") &&
            fixture.AddEvent(*data, 0.0f, 0.0f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(1.0));
    CHECK(fixture.events.Size() == 1);
    REQUIRE(fixture.player.SetPlayRate(handle, 1.0f) && fixture.Frame(0.25));
    CHECK(fixture.events.Size() == 2);
}

// 블렌드 인을 막 마친 상태를 이어받으면 시각의 반올림과 상관없이 BlendedIn을 다시 내지 않는다.
TEST(CompositionImmediate_ResumeFinishedBlend) {
    constexpr uint32 Attempts = 300;
    constexpr float Blend = 0.1f;
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data);
    AnimationCompositionPlaySettings settings;
    settings.resume = AnimationCompositionPlayResume{};
    settings.resume->blend.time = Blend;
    settings.resume->blend.easing = BlendEasing::Linear;
    settings.resume->blendElapsed = static_cast<double>(Blend);
    for (uint32 attempt = 0; attempt < Attempts; ++attempt) {
        REQUIRE(!fixture.Play(data, settings).IsNull() && fixture.Frame(0.0137));
    }

    for (const SeenNotice& notice : fixture.notices) {
        CHECK(notice.kind != Kind::BlendedIn);
    }
}

} // namespace composition_immediate_tests_file
} // namespace rocks::test
