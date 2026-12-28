#include "CompositionMovingFixture.h"

#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSourceList.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 재생기가 모으는, 움직임이 나온 재생의 시험이다(Docs/Design/AnimationComposition 8.6, 11.2절).
namespace rocks::test {
namespace composition_root_motion_source_tests_file {

using namespace composition_player_fixture;

using Source = AnimationCompositionRootMotionSource;
using SourceList = AnimationCompositionRootMotionSourceList;
using Scope = AnimationCompositionRootMotionScope;

constexpr float MotionTolerance = 1.0e-3f;

float TravelOf(const Optional<Transform3f>& motion) noexcept {
    return motion ? motion->translation.x : 0.0f;
}

// 항목의 범위에서 다시 뽑은 움직임이 motion과 같고, 범위마다 위치가 움직였는지다.
bool IsConsistent(const Source& source) noexcept {
    for (const AnimationCompositionRange& range : source.ranges) {
        if (range.begin == range.end) {
            return false;
        }
    }

    const Transform3f again =
        ExtractAnimationCompositionRootMotion(*source.data, *source.binding, source.ranges);
    return !source.ranges.IsEmpty() &&
           Near(again.translation.x, source.motion.translation.x, MotionTolerance);
}

float SumOf(Span<const Source> sources) noexcept {
    RootMotionAccumulator sum;
    for (const Source& source : sources) {
        sum.Accumulate(source.motion);
    }

    return sum.HasRootMotion() ? sum.Transform().translation.x : 0.0f;
}

// 프레임을 하나 돌리고 목록을 새로 채운다.
bool Step(MovingFixture& fixture, double delta, SourceList& list,
          Scope scope = Scope::ActiveOnly) noexcept {
    list.Clear();
    const bool passed =
        fixture.Frame(delta, [](const AnimationCompositionEvent&) noexcept {}, scope);
    fixture.player.CollectRootMotionSources(list);
    return passed;
}

// 어느 방향으로 얼마나 나눠 지나도 항목과 범위가 내놓은 움직임과 같다.
TEST(CompositionRootMotionSources_MatchMotion) {
    for (const float rate : {1.0f, -1.0f}) {
        for (const uint32 pieces : {1u, 3u, 16u}) {
            MovingFixture fixture;
            SourceList list(fixture.allocator);
            REQUIRE(fixture.ready);
            AnimationCompositionPlaySettings settings;
            settings.playRate = rate;
            settings.startPosition = rate > 0.0f ? 0.0f : MovingFixture::ClipLength;
            const AnimationCompositionHandle handle = fixture.Play(fixture.moving, settings);
            // 섹션을 되풀이해 한 프레임이 여러 범위를 지나게 한다.
            const StringView from = rate > 0.0f ? StringView("B") : StringView("A");
            const StringView next = rate > 0.0f ? StringView("A") : StringView("B");
            REQUIRE(!handle.IsNull() &&
                    fixture.player.SetNextSection(handle, fixture.N(from), fixture.N(next)) &&
                    fixture.player.SetNextSection(handle, fixture.N(next), fixture.N(from)));
            float moved = 0.0f;
            for (uint32 piece = 0; piece < pieces; ++piece) {
                REQUIRE(Step(fixture, 5.0 / static_cast<double>(pieces), list));
                REQUIRE(list.Size() == 1);
                const Source& source = list.View()[0];
                CHECK(source.handle == handle && source.isActive && IsConsistent(source));
                CHECK(source.data.AsSharedPtr() == fixture.moving);
                const float combined = TravelOf(fixture.player.CombinedRootMotion());
                CHECK(Near(SumOf(list.View()), combined, MotionTolerance));
                moved += source.motion.translation.x;
            }

            CHECK(Near(moved, rate * 5.0f * MovingFixture::Speed, MotionTolerance));
        }
    }
}

// 한 프레임 도중에 블렌드 아웃을 시작하면 그때까지의 범위만 있다. 모두 모으는 설정이면 끝까지 있다.
TEST(CompositionRootMotionSources_BlendOut) {
    constexpr float BlendOutAt = MovingFixture::ClipLength - BlendTime;
    for (const Scope scope : {Scope::ActiveOnly, Scope::All, Scope::None}) {
        MovingFixture fixture;
        SourceList list(fixture.allocator);
        REQUIRE(fixture.ready && !fixture.Play(fixture.moving).IsNull());
        REQUIRE(Step(fixture, 1.5, list, scope));
        CHECK(list.Size() == (scope == Scope::None ? 0u : 1u));
        REQUIRE(Step(fixture, 0.375, list, scope));
        if (scope == Scope::None) {
            CHECK(list.Size() == 0);
            continue;
        }

        REQUIRE(list.Size() == 1);
        const Source& source = list.View()[0];
        const float end = scope == Scope::ActiveOnly ? BlendOutAt : 1.875f;
        CHECK(!source.isActive && IsConsistent(source));
        CHECK(source.ranges[0].begin == 1.5f && source.ranges[source.ranges.Size() - 1].end == end);

        // 활성인 동안만 모으면 그 뒤에는 항목이 없다. 끝난 재생도 끝난 프레임에는 있다.
        REQUIRE(Step(fixture, 0.25, list, scope));
        CHECK(list.Size() == (scope == Scope::ActiveOnly ? 0u : 1u));
        CHECK(fixture.player.IsIdle());
    }
}

// 즉시 이벤트의 처리기가 새 재생을 시작하면 앞 재생의 항목이 먼저다. 위치를 옮기면 범위가 이어지지
// 않는다.
TEST(CompositionRootMotionSources_ImmediateEvents) {
    MovingFixture fixture;
    SourceList list(fixture.allocator);
    REQUIRE(fixture.ready && fixture.AddEvent(*fixture.moving, 0.5f, 0.0f, true));
    const AnimationCompositionHandle first = fixture.Play(fixture.moving);
    AnimationCompositionHandle second;
    REQUIRE(!first.IsNull());
    REQUIRE(fixture.Frame(0.75, [&](const AnimationCompositionEvent&) noexcept {
        if (second.IsNull()) {
            second = fixture.Play(fixture.moving);
        }
    }));
    fixture.player.CollectRootMotionSources(list);
    REQUIRE(list.Size() == 2);
    const Span<const Source> sources = list.View();
    CHECK(sources[0].handle == first && !sources[0].isActive && IsConsistent(sources[0]));
    CHECK(sources[1].handle == second && sources[1].isActive && IsConsistent(sources[1]));
    CHECK(Near(sources[0].motion.translation.x, 5.0f, MotionTolerance));
    CHECK(Near(sources[1].motion.translation.x, 2.5f, MotionTolerance));

    MovingFixture jumping;
    SourceList jumped(jumping.allocator);
    REQUIRE(jumping.ready && jumping.AddEvent(*jumping.moving, 0.5f, 0.0f, true) &&
            !jumping.Play(jumping.moving).IsNull());
    REQUIRE(jumping.Frame(0.75, [&](const AnimationCompositionEvent& event) noexcept {
        CHECK(jumping.player.JumpToSection(event.handle, jumping.N("B")));
    }));
    jumping.player.CollectRootMotionSources(jumped);
    REQUIRE(jumped.Size() == 1);
    const Source& source = jumped.View()[0];
    REQUIRE(source.ranges.Size() == 2);
    CHECK(source.ranges[0].begin == 0.0f && source.ranges[0].end == 0.5f);
    CHECK(source.ranges[1].begin == 1.0f && source.ranges[1].end == 1.25f);
    CHECK(IsConsistent(source));
}

// 움직임을 끈 클립을 지나도 위치가 움직였으면 항목이 있다. 멈춘 재생과 움직임이 없는 재생은 없다.
TEST(CompositionRootMotionSources_StillParts) {
    MovingFixture fixture;
    SourceList list(fixture.allocator);
    REQUIRE(fixture.ready);
    EditClip(fixture.moving->clips[0]).rootMotion.enable = false;
    const AnimationCompositionHandle handle = fixture.Play(fixture.moving);
    REQUIRE(!handle.IsNull() && Step(fixture, 0.5, list));
    REQUIRE(list.Size() == 1);
    CHECK(list.View()[0].motion.translation.x == 0.0f && IsConsistent(list.View()[0]));
    REQUIRE(Step(fixture, 0.0, list));
    CHECK(list.Size() == 0);
    REQUIRE(fixture.player.SetPaused(handle, true) && Step(fixture, 0.5, list));
    CHECK(list.Size() == 0);

    MovingFixture plain;
    SourceList none(plain.allocator);
    REQUIRE(plain.ready);
    plain.moving->hasRootMotion = false;
    REQUIRE(!plain.Play(plain.moving).IsNull() && Step(plain, 0.5, none));
    CHECK(none.Size() == 0);
}

// 목록은 여러 프레임을 이어 담고, 재생이 지워진 뒤에도 자료와 범위를 갖는다.
TEST(CompositionRootMotionSources_ListOwnsItsData) {
    constexpr uint32 Frames = 20;
    MovingFixture fixture;
    SourceList list(fixture.allocator);
    REQUIRE(fixture.ready && !fixture.Play(fixture.moving).IsNull());
    for (uint32 frame = 0; frame < Frames; ++frame) {
        REQUIRE(fixture.Frame(0.0625));
        fixture.player.CollectRootMotionSources(list);
    }

    fixture.player.EndAll();
    fixture.DrainNotices();
    REQUIRE(fixture.Frame(0.0));
    REQUIRE(list.Size() == Frames);
    float position = 0.0f;
    for (const Source& source : list.View()) {
        CHECK(IsConsistent(source) && source.ranges[0].begin == position);
        position = source.ranges[source.ranges.Size() - 1].end;
    }

    CHECK(position == 0.0625f * static_cast<float>(Frames));
    list.Truncate(3);
    REQUIRE(list.Size() == 3);
    CHECK(IsConsistent(list.View()[2]) && list.View()[2].ranges[0].begin == 0.125f);
    const uint64 shared = fixture.moving.UseCount();
    list.Clear();
    CHECK(list.Size() == 0 && fixture.moving.UseCount() == shared - 3);
}

// 어느 할당이 실패해도 내놓은 움직임에는 항목이 있다. 시간은 그대로 흐른다.
TEST(CompositionRootMotionSources_AllocationFailure) {
    constexpr uint32 MaxAttempts = 100;
    MovingFixture fixture;
    REQUIRE(fixture.ready);
    uint32 dropped = 0;
    uint32 attempt = 1;
    for (; attempt <= MaxAttempts; ++attempt) {
        NFailAllocator failing(fixture.allocator);
        AnimationCompositionPlayer player(failing);
        SourceList list(failing);
        const AnimationCompositionHandle handle = fixture.Play(fixture.moving, {}, &player);
        REQUIRE(!handle.IsNull());
        failing.FailOnAttempt(attempt);
        const bool begun = player.BeginFrame(0.5, Scope::ActiveOnly).IsOk();
        if (begun) {
            AnimationCompositionEvent event;
            while (player.NextImmediateEvent(event)) {
            }

            (void)player.EndFrame(ClipEventFilterContext{}, fixture.random);
            player.CollectRootMotionSources(list);
            const Optional<Transform3f> motion = player.CombinedRootMotion();
            CHECK(motion.HasValue() == (list.Size() == 1));
            CHECK(Near(SumOf(list.View()), TravelOf(motion), MotionTolerance));
            CHECK(!motion || IsConsistent(list.View()[0]));
            dropped += motion ? 0 : 1;
            const auto status = player.Find(handle);
            CHECK(status && status->position == 0.5f);
        }

        const bool finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (!begun) {
            continue;
        }

        // 다음 프레임에는 다시 낸다.
        list.Clear();
        REQUIRE(player.BeginFrame(0.5, Scope::ActiveOnly));
        AnimationCompositionEvent event;
        while (player.NextImmediateEvent(event)) {
        }

        CHECK(player.EndFrame(ClipEventFilterContext{}, fixture.random));
        player.CollectRootMotionSources(list);
        CHECK(list.Size() == 1 && Near(SumOf(list.View()), 5.0f, MotionTolerance));
        if (finished) {
            break;
        }
    }

    // 지나간 범위, 움직임을 낸 범위, 목록의 항목, 목록의 범위가 저마다 한 번은 실패했다.
    CHECK(dropped >= 4 && attempt <= MaxAttempts);
}

} // namespace composition_root_motion_source_tests_file
} // namespace rocks::test
