#include "CompositionPlayerTestSupport.h"

#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <Core/Memory/SharedPtr.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 재생기가 시간 늘이기를 쓰는 규칙의 시험이다(Docs/Design/AnimationComposition 5.5절).
namespace rocks::test {
namespace composition_player_stretch_tests_file {

using namespace composition_player_fixture;

// 앞 1초(섹션 A)는 원래 빠르기로 남고 뒤 1초(섹션 B)가 배율의 변화를 모두 맡는다. 배율 4/3이면 뒤가
// 2배(전체 1.5초), 0.5면 1/3배(전체 4초)다.
constexpr float Faster = 4.0f / 3.0f;
constexpr float Slower = 0.5f;

struct StretchPlayerFixture : PlayerFixture {
    StretchPlayerFixture() noexcept : data(Make("Body")) {
        ready = ready && data && data->stretchMarkers.TryPushBack({0.0, 0.0f}) &&
                data->stretchMarkers.TryPushBack({1.0, 1.0f});
    }

    AnimationCompositionHandle PlayAt(float rate) noexcept {
        AnimationCompositionPlaySettings settings;
        settings.playRate = rate;
        return Play(data, settings);
    }

    MutableData data;
};

TEST(CompositionPlayerStretch_WholePlay) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationCompositionHandle fast = fixture.PlayAt(Faster);
    REQUIRE(fixture.Frame(0.875));
    CHECK(fixture.IsAt(fast, "A", 0.875f));
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.IsAt(fast, "B", 1.25f));
    // 끝(1.5초)의 0.25초 앞에서 블렌드 아웃을 시작한다.
    REQUIRE(fixture.Frame(0.0625));
    CHECK(fixture.IsIn(fast, BlendPhase::In));
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.IsAt(fast, "B", 1.625f) && fixture.IsIn(fast, BlendPhase::AutoOut) &&
          fixture.HasWeight(fast, 0.75f));
    REQUIRE(fixture.Frame(0.25));
    CHECK(!fixture.player.Find(fast) && fixture.player.IsIdle());

    // 에셋의 rateScale도 배율에 들어간다.
    fixture.data->rateScale = 2.0f;
    const AnimationCompositionHandle slow = fixture.PlayAt(Slower * 0.5f);
    REQUIRE(fixture.Frame(0.5));
    CHECK(fixture.IsAt(slow, "A", 0.5f));
    REQUIRE(fixture.Frame(2.0));
    CHECK(fixture.IsAt(slow, "B", 1.5f));
}

// 표식이 없거나 배율이 1이면 고르게 재생한다.
TEST(CompositionPlayerStretch_Uniform) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationCompositionHandle normal = fixture.PlayAt(1.0f);
    REQUIRE(fixture.Frame(1.25));
    CHECK(fixture.IsAt(normal, "B", 1.25f));
    fixture.data->stretchMarkers.Clear();
    const AnimationCompositionHandle even = fixture.PlayAt(Slower);
    REQUIRE(fixture.Frame(2.5));
    CHECK(fixture.IsAt(even, "B", 1.25f));
}

// 배율을 바꾸면 그 자리에서 새 빠르기로 이어진다. 멈췄다가 이어도 빠르기는 그대로다.
TEST(CompositionPlayerStretch_RateAndPause) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationCompositionHandle handle = fixture.PlayAt(Slower);
    REQUIRE(fixture.Frame(0.5) && fixture.IsAt(handle, "A", 0.5f));
    REQUIRE(fixture.player.SetPlayRate(handle, Faster));
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.IsAt(handle, "A", 0.75f));
    REQUIRE(fixture.Frame(0.375));
    CHECK(fixture.IsAt(handle, "B", 1.25f));

    REQUIRE(fixture.player.SetPaused(handle, true) && fixture.Frame(1.0));
    CHECK(fixture.IsAt(handle, "B", 1.25f));
    REQUIRE(fixture.player.SetPaused(handle, false) && fixture.Frame(0.0625));
    CHECK(fixture.IsAt(handle, "B", 1.375f));

    REQUIRE(fixture.player.SetPlayRate(handle, -Faster) && fixture.Frame(0.125));
    CHECK(fixture.IsAt(handle, "B", 1.125f));
    REQUIRE(fixture.Frame(0.3125));
    CHECK(fixture.IsAt(handle, "A", 0.75f));

    // 멈춘 동안 바꾼 배율은 이을 때 쓴다.
    REQUIRE(fixture.player.SetPaused(handle, true) && fixture.player.SetPlayRate(handle, 1.0f) &&
            fixture.Frame(1.0) && fixture.player.SetPaused(handle, false) && fixture.Frame(0.375));
    CHECK(fixture.IsAt(handle, "B", 1.125f));
    REQUIRE(fixture.player.SetPlayRate(handle, 0.0f) && fixture.Frame(1.0));
    CHECK(fixture.IsAt(handle, "B", 1.125f));
}

// 옮긴 자리에서도 그 구간의 빠르기를 쓴다.
TEST(CompositionPlayerStretch_Moves) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddEvent(*fixture.data, 1.375f, 0.0f, false));
    const AnimationCompositionHandle handle = fixture.PlayAt(Faster);
    REQUIRE(fixture.Frame(0.25) && fixture.player.JumpToSection(handle, fixture.N("B")) &&
            fixture.Frame(0.125));
    CHECK(fixture.IsAt(handle, "B", 1.25f));
    REQUIRE(fixture.player.SetPosition(handle, 0.5f, false) && fixture.Frame(0.25));
    CHECK(fixture.IsAt(handle, "A", 0.75f) && fixture.EventsAre({}));
    REQUIRE(fixture.player.SetPosition(handle, 1.5f, true) && fixture.Frame(0.0625));
    CHECK(fixture.IsAt(handle, "B", 1.625f) &&
          fixture.EventsAre({{handle.id, Phase::Triggered, 1.375f, false}}));
}

// 블렌드 아웃을 시작하는 시간은 실제로 흐르는 시간이다. 역재생도 같다.
TEST(CompositionPlayerStretch_BlendOutTime) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    fixture.data->blendOutTriggerTime = 0.125f;
    const AnimationCompositionHandle trigger = fixture.PlayAt(Faster);
    REQUIRE(fixture.Frame(1.3125));
    CHECK(fixture.IsIn(trigger, BlendPhase::In));
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.IsAt(trigger, "B", 1.875f) && fixture.IsIn(trigger, BlendPhase::AutoOut) &&
          fixture.HasWeight(trigger, 0.75f));

    fixture.player.EndAll();
    fixture.data->blendOutTriggerTime = -1.0f;
    AnimationCompositionPlaySettings settings;
    settings.playRate = -Faster;
    settings.startPosition = 2.0f;
    const AnimationCompositionHandle reverse = fixture.Play(fixture.data, settings);
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.IsAt(reverse, "B", 1.5f));
    REQUIRE(fixture.Frame(0.9375));
    CHECK(fixture.IsAt(reverse, "A", 0.3125f) && fixture.IsIn(reverse, BlendPhase::In));
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.IsAt(reverse, "A", 0.1875f) && fixture.IsIn(reverse, BlendPhase::AutoOut) &&
          fixture.HasWeight(reverse, 0.75f));
    REQUIRE(fixture.Frame(0.25));
    CHECK(!fixture.player.Find(reverse));
}

// 구간만으로 맞출 수 없는 배율이다. 앞 1초가 0.990196초, 뒤가 나머지고 전체는 1초다.
TEST(CompositionPlayerStretch_BeyondLimits) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationCompositionHandle handle = fixture.PlayAt(2.0f);
    REQUIRE(fixture.Frame(0.5));
    CHECK(fixture.IsAt(handle, "A", 0.50495f));
    REQUIRE(fixture.Frame(0.495));
    CHECK(fixture.IsAt(handle, "B", 1.49f));
    REQUIRE(fixture.Frame(0.0625));
    CHECK(!fixture.player.Find(handle));
}

// 반복하는 섹션의 한 바퀴도 늘어난 시간이다.
TEST(CompositionPlayerStretch_Loop) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationCompositionHandle handle = fixture.PlayAt(Faster);
    REQUIRE(fixture.player.SetNextSection(handle, fixture.N("B"), fixture.N("B")));
    // A 1초, B 세 바퀴 1.5초, 나머지 0.25초다.
    REQUIRE(fixture.Frame(2.75));
    CHECK(fixture.IsAt(handle, "B", 1.5f));
}

// 이벤트는 늘어난 시간에 맞춰 나온다. 즉시 이벤트에서 바꾼 배율은 그 순간부터다.
TEST(CompositionPlayerStretch_Events) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddEvent(*fixture.data, 1.25f, 0.0f, true) &&
            fixture.AddEvent(*fixture.data, 1.5f, 0.0f, false));
    const uint64 plain = fixture.PlayAt(Faster).id;
    // 1.25는 1.125초, 1.5는 1.25초에 지난다.
    REQUIRE(fixture.Frame(1.0625));
    CHECK(fixture.EventsAre({}));
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.EventsAre({{plain, Phase::Triggered, 1.25f, true}}));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.EventsAre({{plain, Phase::Triggered, 1.5f, false}}));

    const AnimationCompositionHandle changed = fixture.PlayAt(Faster);
    REQUIRE(fixture.Frame(1.375, [&](const AnimationCompositionEvent& event) noexcept {
        if (event.handle == changed) {
            fixture.ready = fixture.player.SetPlayRate(changed, Slower).IsOk() && fixture.ready;
        }
    }));
    // 남은 0.25초는 1/3배로 간다.
    CHECK(fixture.IsAt(changed, "B", 1.25f + 0.25f / 3.0f));
}

// 구간 이벤트도 늘어난 시간에 시작하고 끝난다. 0.5와 1.5는 0.5초와 1.25초에 지나고, 끝은 그것을
// 지난 다음 프레임에 온다.
TEST(CompositionPlayerStretch_StateEvents) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddEvent(*fixture.data, 0.5f, 1.0f, false));
    REQUIRE(!fixture.PlayAt(Faster).IsNull());
    const auto count = [&](Phase phase) noexcept {
        uint32 found = 0;
        for (const SeenEvent& event : fixture.events) {
            found += event.phase == phase ? 1 : 0;
        }

        return found;
    };
    REQUIRE(fixture.Frame(0.4375));
    CHECK(count(Phase::Began) == 0);
    REQUIRE(fixture.Frame(0.125));
    CHECK(count(Phase::Began) == 1);
    REQUIRE(fixture.Frame(0.625));
    CHECK(count(Phase::Ended) == 0);
    REQUIRE(fixture.Frame(0.125));
    CHECK(count(Phase::Ended) == 0);
    REQUIRE(fixture.Frame(0.0625));
    CHECK(count(Phase::Began) == 1 && count(Phase::Ended) == 1);
}

// 프레임을 어떻게 나눠도 이벤트와 통지가 같다.
TEST(CompositionPlayerStretch_SplitsAgree) {
    // 끝(1.5초)을 넘긴다.
    constexpr double Total = 1.7;
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready && fixture.AddEvent(*fixture.data, 0.3f, 0.0f, false) &&
            fixture.AddEvent(*fixture.data, 0.7f, 0.0f, true) &&
            fixture.AddEvent(*fixture.data, 1.0f, 0.0f, false) &&
            fixture.AddEvent(*fixture.data, 1.4f, 0.0f, false) &&
            fixture.AddEvent(*fixture.data, 2.0f, 0.0f, false));
    for (const uint32 pieces : {1u, 7u, 1000u}) {
        fixture.Forget();
        REQUIRE(!fixture.PlayAt(Faster).IsNull());
        for (uint32 piece = 0; piece < pieces; ++piece) {
            REQUIRE(fixture.Frame(Total / static_cast<double>(pieces)));
        }

        uint32 immediateCount = 0;
        Array<float> times(fixture.allocator);
        for (const SeenEvent& event : fixture.events) {
            immediateCount += event.immediate ? 1 : 0;
            REQUIRE(event.immediate || times.TryPushBack(event.time));
        }

        REQUIRE(immediateCount == 1 && times.Size() == 4);
        CHECK(times[0] == 0.3f && times[1] == 1.0f && times[2] == 1.4f && times[3] == 2.0f);
        CHECK(fixture.notices.Size() == 4 && fixture.player.IsIdle());
    }
}

// 도중의 위치에서 이어받은 재생은 처음부터 재생한 것과 함께 간다.
TEST(CompositionPlayerStretch_Resume) {
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationCompositionHandle original = fixture.PlayAt(Faster);
    REQUIRE(fixture.Frame(0.875));
    const auto status = fixture.player.Find(original);
    REQUIRE(status);
    AnimationCompositionPlaySettings settings;
    settings.playRate = status->playRate;
    settings.startSection = status->section;
    settings.startPosition = status->position;
    settings.stopOthersInGroup = false;
    AnimationCompositionPlayResume resume;
    resume.phase = status->phase;
    resume.blend.time = status->blendTime;
    resume.blend.easing = status->blendEasing;
    resume.blendFrom = status->blendFrom;
    resume.blendElapsed = status->blendElapsed;
    settings.resume = resume;
    const AnimationCompositionHandle resumed = fixture.Play(fixture.data, settings);
    for (const double delta : {0.0625, 0.1875, 0.25}) {
        REQUIRE(fixture.Frame(delta));
        const auto first = fixture.player.Find(original);
        const auto second = fixture.player.Find(resumed);
        REQUIRE(first && second);
        CHECK(first->section == second->section && first->phase == second->phase &&
              Near(first->position, second->position, Tolerance) &&
              Near(first->weight, second->weight, Tolerance));
    }
}

// 시작할 때의 할당 실패는 재생을 만들지 않는다. 시작한 뒤에는 배율을 바꿔도 실패하지 않는다.
TEST(CompositionPlayerStretch_Allocation) {
    constexpr uint32 MaxAttempts = 100;
    StretchPlayerFixture fixture;
    REQUIRE(fixture.ready);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        NFailAllocator failing(fixture.allocator);
        AnimationCompositionPlayer player(failing);
        failing.FailOnAttempt(attempt);
        const AnimationCompositionHandle handle = fixture.Play(fixture.data, {}, &player);
        failing.DisableFailure();
        if (!handle.IsNull()) {
            failing.FailFromAttempt(1);
            CHECK(player.SetPlayRate(handle, Faster) && player.SetPlayRate(handle, Slower) &&
                  player.SetPlayRate(handle, 1.0f));
            failing.DisableFailure();
            break;
        }

        ++failures;
        CHECK(player.IsIdle());
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

} // namespace composition_player_stretch_tests_file
} // namespace rocks::test
