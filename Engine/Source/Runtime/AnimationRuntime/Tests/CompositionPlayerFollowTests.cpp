#include "CompositionPlayerTestSupport.h"

#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <Core/Memory/SharedPtr.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 재생 하나가 다른 재생이 지나간 구간을 그대로 지나가는 규칙의 시험이다(Docs/Design/
// AnimationComposition 6.12절).
namespace rocks::test {
namespace composition_player_follow_tests_file {

using namespace composition_player_fixture;

// 이진수로 딱 떨어지지 않는 길이를 섞는다.
constexpr double Steps[] = {0.1, 0.016, 0.0, 0.07, 0.25, 0.033, 0.002, 0.15, 0.09, 0.4};
constexpr usize StepCount = sizeof(Steps) / sizeof(Steps[0]);

struct Pair {
    AnimationCompositionHandle leader;
    AnimationCompositionHandle follower;
};

// leader는 other에서, follower는 player에서 재생한다. 두 재생기의 프레임 길이는 달라도 된다.
struct FollowFixture : PlayerFixture {
    FollowFixture() noexcept : other(allocator), leaderEvents(allocator) {
    }

    Pair Start(const MutableData& leaderData, const MutableData& followerData,
               const AnimationCompositionPlaySettings& settings = {}) noexcept {
        Pair pair;
        pair.leader = Play(leaderData, settings, &other);
        pair.follower = Play(followerData);
        const bool follows = !pair.leader.IsNull() && !pair.follower.IsNull() &&
                             player.Follow(pair.follower, other, pair.leader).IsOk();
        ready = ready && follows;
        return pair;
    }

    // other의 한 프레임이다. 즉시 이벤트마다 handler를 부르고 이벤트를 leaderEvents에 적는다.
    template <typename Handler>
    bool LeaderFrame(double delta, Handler&& handler) noexcept {
        if (!other.BeginFrame(delta, AnimationCompositionRootMotionScope::All)) {
            return false;
        }

        AnimationCompositionEvent event;
        const auto see = [&]() noexcept {
            SeenEvent seen;
            seen.phase = event.phase;
            seen.time = event.event->time;
            seen.immediate = event.immediate;
            ready = leaderEvents.TryPushBack(seen).IsOk() && ready;
        };
        while (other.NextImmediateEvent(event)) {
            see();
            handler(event);
        }

        const bool ended = other.EndFrame(ClipEventFilterContext{}, random).IsOk();
        while (other.NextEvent(event)) {
            see();
        }

        AnimationCompositionNotice notice;
        while (other.NextNotice(notice)) {
        }

        return ended && ready;
    }

    bool LeaderFrame(double delta) noexcept {
        return LeaderFrame(delta, [](const AnimationCompositionEvent&) noexcept {});
    }

    bool FollowerFrame(Pair pair, double delta) noexcept {
        return player.TakeLeaderPath(pair.follower, other).IsOk() &&
               Frame(
                   delta, [](const AnimationCompositionEvent&) noexcept {},
                   AnimationCompositionRootMotionScope::All);
    }

    // 자리가 값까지 같은지다.
    bool IsTogether(Pair pair) const noexcept {
        const auto leader = other.Find(pair.leader);
        const auto follower = player.Find(pair.follower);
        return leader && follower && leader->position == follower->position &&
               leader->section == follower->section && follower->leader == pair.leader;
    }

    // 두 재생이 낸 이벤트가 핸들만 빼고 같은지다. only가 있으면 events에서 그 재생의 것만 본다.
    bool SameEvents(AnimationCompositionHandle only = {}) const noexcept {
        usize count = 0;
        for (const SeenEvent& seen : events) {
            if (!only.IsNull() && seen.handle != only.id) {
                continue;
            }

            if (count == leaderEvents.Size()) {
                return false;
            }

            const SeenEvent& other = leaderEvents[count];
            if (seen.phase != other.phase || seen.time != other.time ||
                seen.immediate != other.immediate) {
                return false;
            }

            ++count;
        }

        return count == leaderEvents.Size();
    }

    AnimationCompositionPlayer other;
    Array<SeenEvent> leaderEvents;
};

// 경계와 가운데에 일반·즉시 이벤트와 구간 이벤트가 있는 자료다. B는 loops면 되풀이한다.
MutableData MakeBusy(FollowFixture& fixture, bool loops, StringView group = "Body") noexcept {
    MutableData data = fixture.MakeEmpty(group, 2.0f);
    bool filled = data && fixture.AddSection(*data, "A", 0.0f, "B") &&
                  fixture.AddSection(*data, "B", 1.0f, loops ? "B" : "");
    for (const bool immediate : {false, true}) {
        for (const float time : {0.0f, 0.3f, 1.0f, 1.45f, 2.0f}) {
            filled = filled && PlayerFixture::AddEvent(*data, time, 0.0f, immediate);
        }

        filled = filled && PlayerFixture::AddEvent(*data, 0.6f, 0.9f, immediate);
    }

    return filled ? data : MutableData{};
}

// 프레임 길이가 들쭉날쭉해도 자리와 이벤트가 같다. 자기 시간이 아무리 달라도 된다.
TEST(CompositionPlayerFollow_SamePath) {
    for (const float rate : {1.0f, 0.37f, 2.5f, -1.0f}) {
        for (const bool loops : {false, true}) {
            FollowFixture fixture;
            REQUIRE(fixture.ready);
            const MutableData data = MakeBusy(fixture, loops);
            REQUIRE(data);
            data->autoBlendOut = false;
            AnimationCompositionPlaySettings settings;
            settings.playRate = rate;
            settings.startPosition = rate < 0.0f ? 1.9f : 0.05f;
            const Pair pair = fixture.Start(data, data, settings);
            REQUIRE(fixture.ready && fixture.IsTogether(pair));
            for (usize index = 0; index < StepCount * 3; ++index) {
                REQUIRE(fixture.LeaderFrame(Steps[index % StepCount]));
                REQUIRE(fixture.FollowerFrame(pair, Steps[(index + 3) % StepCount]));
                CHECK(fixture.IsTogether(pair));
                // Ticked의 수도 프레임마다 하나라 같다.
                CHECK(fixture.SameEvents());
                fixture.Forget();
                fixture.leaderEvents.Clear();
            }
        }
    }
}

// 섹션에 들어간 뒤 남은 시간이 위치를 바꾸지 못할 만큼 짧아도 이벤트가 같다. 따르는 재생을 따르는
// 재생도 그렇다.
TEST(CompositionPlayerFollow_TinyCrossing) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = MakeBusy(fixture, true);
    const MutableData lastData = MakeBusy(fixture, true, "Arm");
    REQUIRE(data && lastData);
    AnimationCompositionPlaySettings settings;
    settings.startSection = fixture.N("B");
    const Pair pair = fixture.Start(data, data, settings);
    const AnimationCompositionHandle last = fixture.Play(lastData);
    REQUIRE(fixture.ready && !last.IsNull() &&
            fixture.player.Follow(last, fixture.player, pair.follower));
    // B의 끝에 닿고 아주 조금 더 간다.
    for (const double step : {1.0 + 1e-10, 0.0, 0.1, 0.5}) {
        fixture.Forget();
        fixture.leaderEvents.Clear();
        REQUIRE(fixture.LeaderFrame(step) && fixture.FollowerFrame(pair, step));
        CHECK(fixture.IsTogether(pair));
        CHECK(fixture.player.Find(last)->position == fixture.player.Find(pair.follower)->position);
        CHECK(fixture.SameEvents(pair.follower) && fixture.SameEvents(last));
    }

    // B의 처음에서 0.6초를 갔다.
    CHECK(fixture.IsAt(pair.follower, "B", 1.6f));
}

// leader가 나중에 진행하면 한 프레임 늦지만 이벤트는 모두 나온다.
TEST(CompositionPlayerFollow_LeaderLater) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && PlayerFixture::AddEvent(*data, 0.3f, 0.0f, true) &&
            PlayerFixture::AddEvent(*data, 1.0f, 0.0f, false));
    data->autoBlendOut = false;
    const Pair pair = fixture.Start(data, data);
    REQUIRE(fixture.ready);
    float previous = 0.0f;
    for (const double step : Steps) {
        REQUIRE(fixture.FollowerFrame(pair, step));
        CHECK(fixture.player.Find(pair.follower)->position == previous);
        REQUIRE(fixture.LeaderFrame(step));
        previous = fixture.other.Find(pair.leader)->position;
    }

    REQUIRE(fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.IsTogether(pair) && fixture.SameEvents());
}

// leader가 멈추거나 끝에 머물면 follower도 그 자리에 머물고 아무 이벤트도 내지 않는다.
TEST(CompositionPlayerFollow_HeldLeader) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData leaderData = fixture.Make("Body");
    // 뒤가 더 긴 자료다. 끝에 머문 leader보다 앞으로 가지 않는다.
    const MutableData followerData = fixture.MakeEmpty("Body", 3.0f);
    REQUIRE(leaderData && followerData && fixture.AddSection(*followerData, "A", 0.0f, "B") &&
            fixture.AddSection(*followerData, "B", 1.0f, "") &&
            PlayerFixture::AddEvent(*followerData, 0.55f, 0.0f, false) &&
            PlayerFixture::AddEvent(*followerData, 2.05f, 0.0f, false));
    leaderData->autoBlendOut = false;
    const Pair pair = fixture.Start(leaderData, followerData);
    REQUIRE(fixture.ready && fixture.LeaderFrame(0.5) && fixture.FollowerFrame(pair, 0.5));
    REQUIRE(fixture.other.SetPaused(pair.leader, true));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(fixture.LeaderFrame(0.1) && fixture.FollowerFrame(pair, 0.1));
    }

    CHECK(fixture.IsTogether(pair) && fixture.events.IsEmpty() &&
          fixture.IsAt(pair.follower, "A", 0.5f) && !fixture.player.Find(pair.follower)->paused);
    REQUIRE(fixture.other.SetPaused(pair.leader, false));
    REQUIRE(fixture.LeaderFrame(5.0) && fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.EventsAre({{pair.follower.id, Phase::Triggered, 0.55f, false}}));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(fixture.LeaderFrame(0.1) && fixture.FollowerFrame(pair, 0.1));
    }

    CHECK(fixture.events.Size() == 1 && fixture.IsAt(pair.follower, "B", 2.0f));
}

// leader의 처리기가 프레임 도중에 멈추거나 배율, 연결, 섹션을 바꿔도 지나간 것만 지나간다.
TEST(CompositionPlayerFollow_MidFrameChanges) {
    const auto run = [&](auto&& change, float position, StringView section,
                         std::initializer_list<float> expected) noexcept {
        FollowFixture fixture;
        REQUIRE(fixture.ready);
        const MutableData leaderData = fixture.Make("Body");
        const MutableData followerData = fixture.Make("Body");
        REQUIRE(leaderData && followerData &&
                PlayerFixture::AddEvent(*leaderData, 0.5f, 0.0f, true));
        leaderData->autoBlendOut = false;
        followerData->autoBlendOut = false;
        for (const float time : {0.45f, 0.55f, 0.95f, 1.05f, 1.15f}) {
            REQUIRE(PlayerFixture::AddEvent(*followerData, time, 0.0f, false));
        }

        const Pair pair = fixture.Start(leaderData, followerData);
        REQUIRE(fixture.ready && fixture.LeaderFrame(0.4) && fixture.FollowerFrame(pair, 0.4));
        REQUIRE(fixture.LeaderFrame(
            0.2, [&](const AnimationCompositionEvent&) noexcept { change(fixture, pair.leader); }));
        REQUIRE(fixture.FollowerFrame(pair, 0.2));
        CHECK(fixture.IsTogether(pair) && fixture.IsAt(pair.follower, section, position));
        REQUIRE(fixture.events.Size() == expected.size());
        usize index = 0;
        for (const float time : expected) {
            CHECK(fixture.events[index].time == time);
            ++index;
        }
    };
    run(
        [](FollowFixture& f, AnimationCompositionHandle h) noexcept {
            f.ready = f.other.SetPaused(h, true).IsOk() && f.ready;
        },
        0.5f, "A", {0.45f});
    run(
        [](FollowFixture& f, AnimationCompositionHandle h) noexcept {
            f.ready = f.other.SetPlayRate(h, 2.0f).IsOk() && f.ready;
        },
        0.7f, "A", {0.45f, 0.55f});
    run(
        [](FollowFixture& f, AnimationCompositionHandle h) noexcept {
            f.ready = f.other.JumpToSection(h, f.N("B")).IsOk() && f.ready;
        },
        1.1f, "B", {0.45f, 1.05f});
    // 옮기고 바로 멈춘다.
    run(
        [](FollowFixture& f, AnimationCompositionHandle h) noexcept {
            f.ready = f.other.JumpToSection(h, f.N("B")).IsOk() &&
                      f.other.SetPaused(h, true).IsOk() && f.ready;
        },
        1.0f, "B", {0.45f});
    // 두 번 옮겨도 지나간 것만 나온다. 섹션의 경계에 닿으면 반올림에 따라 섹션이 달라지므로 그
    // 앞에서 멈춘다.
    run(
        [](FollowFixture& f, AnimationCompositionHandle h) noexcept {
            f.ready = f.other.JumpToSection(h, f.N("B")).IsOk() &&
                      f.other.SetPosition(h, 0.87f, false).IsOk() && f.ready;
        },
        0.97f, "A", {0.45f, 0.95f});
}

// 지난 섹션의 연결을 바꿔도 이미 지나간 길은 그대로다.
TEST(CompositionPlayerFollow_LinkAfterCrossing) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData leaderData = fixture.Make("Body");
    const MutableData followerData = fixture.Make("Body");
    REQUIRE(leaderData && followerData && PlayerFixture::AddEvent(*leaderData, 1.05f, 0.0f, true) &&
            PlayerFixture::AddEvent(*followerData, 0.05f, 0.0f, false) &&
            PlayerFixture::AddEvent(*followerData, 1.08f, 0.0f, false));
    const Pair pair = fixture.Start(leaderData, followerData);
    REQUIRE(fixture.ready && fixture.LeaderFrame(0.9) && fixture.FollowerFrame(pair, 0.9));
    fixture.Forget();
    REQUIRE(fixture.LeaderFrame(0.2, [&](const AnimationCompositionEvent&) noexcept {
        fixture.ready =
            fixture.other.SetNextSection(pair.leader, fixture.N("A"), fixture.N("A")).IsOk() &&
            fixture.ready;
    }));
    REQUIRE(fixture.FollowerFrame(pair, 0.2));
    CHECK(fixture.IsTogether(pair) &&
          fixture.EventsAre({{pair.follower.id, Phase::Triggered, 1.08f, false}}));
    CHECK(fixture.NoticesAre({{pair.follower.id, Kind::SectionChanged, fixture.N("B"), false}}));
    // 바뀐 연결은 follower에도 적힌다.
    Array<AnimationCompositionLink> links(fixture.allocator);
    REQUIRE(fixture.player.CopyLinkOverrides(pair.follower, links));
    REQUIRE(links.Size() == 1);
    CHECK(links[0].section == fixture.N("A") && links[0].nextSection == fixture.N("A"));
}

// 에셋의 배율과 시간 늘이기가 달라도 leader의 자리를 지난다.
TEST(CompositionPlayerFollow_OtherRates) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData leaderData = fixture.Make("Body");
    const MutableData followerData = fixture.Make("Body");
    REQUIRE(leaderData && followerData && leaderData->stretchMarkers.TryPushBack({0.0, 0.0f}) &&
            leaderData->stretchMarkers.TryPushBack({1.0, 1.0f}));
    followerData->rateScale = 3.0f;
    leaderData->autoBlendOut = false;
    followerData->autoBlendOut = false;
    AnimationCompositionPlaySettings settings;
    settings.playRate = 0.5f;
    const Pair pair = fixture.Start(leaderData, followerData, settings);
    REQUIRE(fixture.ready);
    for (const double step : Steps) {
        REQUIRE(fixture.LeaderFrame(step * 2.0) && fixture.FollowerFrame(pair, step));
        CHECK(fixture.IsTogether(pair) &&
              fixture.player.Find(pair.follower)->playRate == settings.playRate);
    }

    // 풀리면 옮겨 적은 배율과 자기 rateScale로 간다.
    REQUIRE(fixture.player.StopFollowing(pair.follower));
    const float from = fixture.player.Find(pair.follower)->position;
    REQUIRE(fixture.Frame(0.1));
    const auto released = fixture.player.Find(pair.follower);
    REQUIRE(released);
    CHECK(released->leader.IsNull() && Near(released->position, from + 0.15f, Tolerance));
}

// 프레임 길이가 달라도 블렌드 아웃이 일찍 시작하지 않고, leader와 같은 때에 끝난다.
TEST(CompositionPlayerFollow_BlendOut) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data);
    const Pair pair = fixture.Start(data, data);
    // 한 프레임에 1.5초를 지나가도 남은 0.5초는 블렌드 시간보다 길다.
    REQUIRE(fixture.ready && fixture.LeaderFrame(1.5) && fixture.FollowerFrame(pair, 0.125));
    CHECK(fixture.IsTogether(pair) && fixture.IsIn(pair.follower, BlendPhase::In));
    REQUIRE(fixture.LeaderFrame(0.25) && fixture.FollowerFrame(pair, 0.25));
    CHECK(fixture.IsIn(pair.follower, BlendPhase::AutoOut) && fixture.HasWeight(pair.follower, 1));
    REQUIRE(fixture.LeaderFrame(0.125) && fixture.FollowerFrame(pair, 0.125));
    CHECK(fixture.HasWeight(pair.follower, 0.5f));
    REQUIRE(fixture.LeaderFrame(0.125) && fixture.FollowerFrame(pair, 0.125));
    CHECK(!fixture.other.Find(pair.leader) && !fixture.player.Find(pair.follower));
    // 둘째 프레임에 블렌드 인을 마치고 바로 블렌드 아웃을 시작했다. 한 프레임의 통지는 종류의
    // 차례로 나온다(6.5절).
    CHECK(fixture.NoticesAre({{pair.follower.id, Kind::SectionChanged, fixture.N("B"), false},
                              {pair.follower.id, Kind::BlendingOut, {}, false},
                              {pair.follower.id, Kind::BlendedIn, {}, false},
                              {pair.follower.id, Kind::Ended, {}, false}}));
}

// 스스로 블렌드 아웃하던 leader를 되살리면 follower도 되살아난다.
TEST(CompositionPlayerFollow_Revive) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data);
    const Pair pair = fixture.Start(data, data);
    REQUIRE(fixture.ready && fixture.LeaderFrame(1.875) && fixture.FollowerFrame(pair, 1.875));
    CHECK(fixture.IsIn(pair.follower, BlendPhase::AutoOut));
    REQUIRE(fixture.other.JumpToSection(pair.leader, fixture.N("A")));
    REQUIRE(fixture.LeaderFrame(0.25) && fixture.FollowerFrame(pair, 0.25));
    CHECK(fixture.IsTogether(pair) && fixture.IsIn(pair.follower, BlendPhase::In) &&
          fixture.IsAt(pair.follower, "A", 0.25f));
    // 자리만 옮기는 것은 되살리지 않는다(6.5절).
    REQUIRE(fixture.LeaderFrame(1.625) && fixture.FollowerFrame(pair, 0.01));
    CHECK(fixture.IsIn(pair.follower, BlendPhase::AutoOut));
    REQUIRE(fixture.other.SetPosition(pair.leader, 0.5f, false));
    REQUIRE(fixture.LeaderFrame(0.01) && fixture.FollowerFrame(pair, 0.01));
    CHECK(fixture.IsTogether(pair) && fixture.IsIn(pair.follower, BlendPhase::AutoOut));
}

// leader가 방금 옮긴 섹션에서 따르기 시작하면 들어갔다고 한 번만 알린다.
TEST(CompositionPlayerFollow_EntersOnce) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data);
    data->autoBlendOut = false;
    Pair pair;
    pair.leader = fixture.Play(data, {}, &fixture.other);
    pair.follower = fixture.Play(data);
    REQUIRE(fixture.other.JumpToSection(pair.leader, fixture.N("B")));
    REQUIRE(fixture.player.Follow(pair.follower, fixture.other, pair.leader));
    REQUIRE(fixture.LeaderFrame(0.1) && fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.IsTogether(pair));
    CHECK(fixture.NoticesAre({{pair.follower.id, Kind::SectionChanged, fixture.N("B"), false}}));
}

// 섹션의 이름이나 길이가 다르면 놓인 섹션을 고르고, 들어맞지 않는 구간은 끝으로 옮기기만 한다.
TEST(CompositionPlayerFollow_OtherSections) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData leaderData = fixture.Make("Body");
    const MutableData followerData = fixture.MakeEmpty("Body", 1.5f);
    REQUIRE(leaderData && followerData && fixture.AddSection(*followerData, "Head", 0.0f, "Tail") &&
            fixture.AddSection(*followerData, "Tail", 0.5f, "") &&
            PlayerFixture::AddEvent(*followerData, 0.2f, 0.0f, false) &&
            PlayerFixture::AddEvent(*followerData, 0.45f, 0.0f, false) &&
            PlayerFixture::AddEvent(*followerData, 0.8f, 0.0f, false));
    leaderData->autoBlendOut = false;
    followerData->autoBlendOut = false;
    const Pair pair = fixture.Start(leaderData, followerData);
    REQUIRE(fixture.ready && fixture.LeaderFrame(0.25) && fixture.FollowerFrame(pair, 0.25));
    CHECK(fixture.IsAt(pair.follower, "Head", 0.25f));
    REQUIRE(fixture.LeaderFrame(0.5) && fixture.FollowerFrame(pair, 0.5));
    CHECK(fixture.IsAt(pair.follower, "Tail", 0.75f));
    REQUIRE(fixture.LeaderFrame(0.2) && fixture.FollowerFrame(pair, 0.2));
    CHECK(fixture.EventsAre({{pair.follower.id, Phase::Triggered, 0.2f, false},
                             {pair.follower.id, Phase::Triggered, 0.8f, false}}));
    REQUIRE(fixture.LeaderFrame(5.0) && fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.IsAt(pair.follower, "Tail", 1.5f));
}

// 너무 많이 밀렸거나 진행하지 않은 동안의 구간은 지나가지 않고 leader의 자리로 간다.
TEST(CompositionPlayerFollow_JumpsAhead) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && PlayerFixture::AddEvent(*data, 0.05f, 0.0f, false) &&
            PlayerFixture::AddEvent(*data, 1.3f, 0.0f, false));
    data->autoBlendOut = false;
    const Pair pair = fixture.Start(data, data);
    REQUIRE(fixture.ready);
    for (uint32 frame = 0; frame < 100; ++frame) {
        REQUIRE(fixture.LeaderFrame(0.01));
    }

    REQUIRE(fixture.FollowerFrame(pair, 0.01));
    CHECK(fixture.IsTogether(pair) && fixture.events.IsEmpty());
    REQUIRE(fixture.LeaderFrame(0.4));
    REQUIRE(fixture.player.TakeLeaderPath(pair.follower, fixture.other));
    fixture.player.ForgetLeaderPaths();
    REQUIRE(fixture.LeaderFrame(0.1) && fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.IsTogether(pair) && fixture.events.IsEmpty());
}

// leader도 멈춘 동안에는 놓친 것이 없으므로 다시 진행할 때 이벤트가 빠지지 않는다.
TEST(CompositionPlayerFollow_NothingMissed) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && PlayerFixture::AddEvent(*data, 0.3f, 0.0f, false));
    const Pair pair = fixture.Start(data, data);
    REQUIRE(fixture.ready && fixture.LeaderFrame(0.25) && fixture.FollowerFrame(pair, 0.25));
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(fixture.player.TakeLeaderPath(pair.follower, fixture.other));
        fixture.player.ForgetLeaderPaths();
    }

    REQUIRE(fixture.LeaderFrame(0.1) && fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.IsTogether(pair) &&
          fixture.EventsAre({{pair.follower.id, Phase::Triggered, 0.3f, false}}));
}

// 시작하지 않은 leader를 기다리는 동안 제자리에 있고, 시작한 자리부터 함께 간다.
TEST(CompositionPlayerFollow_WaitsForLeader) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && PlayerFixture::AddEvent(*data, 0.05f, 0.0f, false));
    Pair pair;
    pair.leader = AnimationCompositionHandle::Create();
    pair.follower = fixture.Play(data);
    REQUIRE(fixture.player.HoldForLeader(pair.follower, pair.leader));
    CHECK(fixture.player.TakeLeaderPath(pair.follower, fixture.other).Error() ==
          ErrorCode::NotFound);
    REQUIRE(fixture.Frame(3.0));
    CHECK(fixture.IsAt(pair.follower, "A", 0.0f) && fixture.HasWeight(pair.follower, 1.0f));
    AnimationCompositionPlaySource source;
    source.data = data;
    source.binding = fixture.binding;
    REQUIRE(fixture.other.Play(source, {}, pair.leader));
    REQUIRE(fixture.LeaderFrame(0.1) && fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.IsTogether(pair) && fixture.SameEvents() && fixture.events.Size() == 1);
}

// 같은 재생기에서는 시작한 차례와 상관없이 leader부터 진행한다. 셋을 이어도 같은 프레임에 맞는다.
TEST(CompositionPlayerFollow_SamePlayer) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    MutableData data[3];
    AnimationCompositionHandle handles[3];
    constexpr StringView Groups[] = {"Body", "Arm", "Face"};
    for (usize index = 0; index < 3; ++index) {
        data[index] = fixture.Make(Groups[index]);
        REQUIRE(data[index]);
        data[index]->autoBlendOut = false;
        // 셋째에만 즉시 이벤트가 있다.
        REQUIRE(index != 2 || PlayerFixture::AddEvent(*data[index], 0.5f, 0.0f, true));
        handles[index] = fixture.Play(data[index]);
    }

    // 셋째가 이끌고 첫째가 맨 뒤다.
    AnimationCompositionPlayer& player = fixture.player;
    REQUIRE(player.Follow(handles[0], player, handles[1]));
    REQUIRE(player.Follow(handles[1], player, handles[2]));
    CHECK(player.Follow(handles[2], player, handles[0]).Error() == ErrorCode::CycleDetected);
    CHECK(player.Follow(handles[2], player, handles[2]).Error() == ErrorCode::InvalidArgument);
    CHECK(player.Find(handles[2])->leader.IsNull());
    REQUIRE(fixture.Frame(0.4));
    REQUIRE(fixture.Frame(0.2, [&](const AnimationCompositionEvent& event) noexcept {
        fixture.ready = event.handle == handles[2] &&
                        player.JumpToSection(handles[2], fixture.N("B")).IsOk() && fixture.ready;
    }));
    for (const AnimationCompositionHandle handle : handles) {
        CHECK(fixture.IsAt(handle, "B", 1.1f));
    }

    CHECK(player.Find(handles[0])->position == player.Find(handles[2])->position);
}

// 재생 자료에 즉시 이벤트가 있는 follower의 처리기가 관계를 끊거나 재생을 멈춰도 된다.
TEST(CompositionPlayerFollow_HandlerReleases) {
    for (const bool stops : {false, true}) {
        FollowFixture fixture;
        REQUIRE(fixture.ready);
        const MutableData leaderData = fixture.Make("Body");
        const MutableData followerData = fixture.Make("Body");
        REQUIRE(leaderData && followerData &&
                PlayerFixture::AddEvent(*followerData, 0.25f, 0.0f, true) &&
                PlayerFixture::AddEvent(*followerData, 0.35f, 0.0f, true));
        const Pair pair = fixture.Start(leaderData, followerData);
        REQUIRE(fixture.ready && fixture.LeaderFrame(0.5));
        REQUIRE(fixture.player.TakeLeaderPath(pair.follower, fixture.other));
        REQUIRE(fixture.Frame(0.5, [&](const AnimationCompositionEvent&) noexcept {
            const auto done = stops ? fixture.player.Stop(pair.follower)
                                    : fixture.player.StopFollowing(pair.follower);
            fixture.ready = done.IsOk() && fixture.ready;
        }));
        CHECK(fixture.events.Size() == 1);
        // 끊긴 재생은 끝까지 따른다.
        CHECK(fixture.IsAt(pair.follower, "A", stops ? 0.5f : 0.25f));
    }
}

// leader가 끝나면 마지막 구간까지 가고 다음 프레임부터 스스로 간다.
TEST(CompositionPlayerFollow_LeaderEnds) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data);
    const Pair pair = fixture.Start(data, data);
    REQUIRE(fixture.ready && fixture.LeaderFrame(0.25) && fixture.FollowerFrame(pair, 0.25));
    REQUIRE(fixture.other.Stop(pair.leader));
    REQUIRE(fixture.LeaderFrame(0.125) && fixture.FollowerFrame(pair, 0.125));
    CHECK(fixture.IsTogether(pair) && fixture.IsIn(pair.follower, BlendPhase::In));
    REQUIRE(fixture.LeaderFrame(0.25) && fixture.FollowerFrame(pair, 0.25));
    CHECK(!fixture.other.Find(pair.leader) && fixture.IsAt(pair.follower, "A", 0.5f) &&
          fixture.player.Find(pair.follower)->leader.IsNull());
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.IsAt(pair.follower, "A", 0.75f));
}

// 따르는 동안 막는 조작과, 실패해도 남는 앞의 관계다.
TEST(CompositionPlayerFollow_Errors) {
    FollowFixture fixture;
    REQUIRE(fixture.ready);
    const MutableData data = fixture.Make("Body");
    REQUIRE(data);
    const Pair pair = fixture.Start(data, data);
    REQUIRE(fixture.ready);
    AnimationCompositionPlayer& player = fixture.player;
    const AnimationCompositionHandle handle = pair.follower;
    CHECK(player.JumpToSection(handle, fixture.N("B")).Error() == ErrorCode::Unsupported);
    CHECK(player.SetNextSection(handle, fixture.N("A"), {}).Error() == ErrorCode::Unsupported);
    CHECK(player.SetPosition(handle, 0.5f, false).Error() == ErrorCode::Unsupported);
    CHECK(player.SetPlayRate(handle, 2.0f).Error() == ErrorCode::Unsupported);
    CHECK(player.SetPaused(handle, true).Error() == ErrorCode::Unsupported);
    const AnimationCompositionHandle unknown = AnimationCompositionHandle::Create();
    CHECK(player.Follow(handle, fixture.other, unknown).Error() == ErrorCode::StaleHandle);
    CHECK(player.Follow(unknown, fixture.other, pair.leader).Error() == ErrorCode::StaleHandle);
    CHECK(player.StopFollowing(unknown).Error() == ErrorCode::StaleHandle);
    CHECK(player.HoldForLeader(handle, handle).Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.LeaderFrame(0.25) && fixture.FollowerFrame(pair, 0.1));
    CHECK(fixture.IsTogether(pair));
    REQUIRE(fixture.other.Stop(pair.leader));
    REQUIRE(player.StopFollowing(handle));
    REQUIRE(player.StopFollowing(handle));
    REQUIRE(player.SetPaused(handle, true));
    // 블렌드 아웃 중인 재생도 따른다.
    REQUIRE(player.Follow(handle, fixture.other, pair.leader));
    CHECK(fixture.IsTogether(pair) && !player.Find(handle)->paused);
}

} // namespace composition_player_follow_tests_file
} // namespace rocks::test
