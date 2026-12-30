#include "CompositionPlayerTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 동기 그룹을 이끌 재생을 고르는 시험이다(Docs/Design/AnimationGraph 18.9절).
namespace rocks::test {
namespace composition_player_sync_tests_file {

using namespace composition_player_fixture;

struct SyncFixture : PlayerFixture {
    SyncFixture() noexcept : sources(allocator) {
    }

    // 섹션이 둘인 2초 컴포지션이다. 마커는 L 0.5초, R 1.5초다.
    MutableData MakeSynced(StringView slotGroup = "Group", bool hasMarkers = true) noexcept {
        MutableData data = Make(slotGroup);
        if (!data) {
            return data;
        }

        data->syncGroup = N("Feet");
        ClipSyncMarker marker;
        marker.name = N("L");
        marker.time = 0.5f;
        bool added = !hasMarkers || data->syncMarkers.TryPushBack(marker).IsOk();
        marker.name = N("R");
        marker.time = 1.5f;
        added = added && (!hasMarkers || data->syncMarkers.TryPushBack(marker).IsOk());
        return added ? data : MutableData{};
    }

    static AnimationCompositionPlayBlend SlowBlend() noexcept {
        AnimationCompositionPlayBlend blend;
        blend.time = 4.0f;
        blend.easing = BlendEasing::Linear;
        return blend;
    }

    bool Collect() noexcept {
        return player.CollectSyncSources(sources).IsOk();
    }

    Array<AnimationCompositionSyncSource> sources;
};

TEST(CompositionPlayerSync_OnlyWhileBlendingOut) {
    SyncFixture fixture;
    const MutableData data = fixture.MakeSynced();
    REQUIRE(fixture.ready && data);
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5) && fixture.Collect());
    CHECK(fixture.sources.IsEmpty());
    REQUIRE(fixture.player.Stop(handle, SyncFixture::SlowBlend()));
    REQUIRE(fixture.Frame(0.25) && fixture.Collect() && fixture.sources.Size() == 1);
    const AnimationCompositionSyncSource& source = fixture.sources[0];
    CHECK(source.group == fixture.N("Feet") && source.data == data.Get());
    CHECK(Near(source.weight, 1.0f - 0.25f / 4.0f, Tolerance));
    REQUIRE(source.ranges.Size() == 1);
    CHECK(Near(source.ranges[0].begin, 0.5f, Tolerance) &&
          Near(source.ranges[0].end, 0.75f, Tolerance));

    // 섹션을 넘으면 범위가 둘이다. 앞 프레임의 것은 남지 않는다.
    REQUIRE(fixture.Frame(0.5) && fixture.Collect() && fixture.sources.Size() == 1);
    REQUIRE(fixture.sources[0].ranges.Size() == 2);
    CHECK(Near(fixture.sources[0].ranges[0].begin, 0.75f, Tolerance) &&
          Near(fixture.sources[0].ranges[1].end, 1.25f, Tolerance));

    // 멈춘 재생은 이끌지 않는다.
    REQUIRE(fixture.player.SetPaused(handle, true));
    REQUIRE(fixture.Frame(0.25) && fixture.Collect());
    CHECK(fixture.sources.IsEmpty());
}

// 스스로 블렌드 아웃할 때도 같다. 시작한 프레임은 처음부터 간 만큼을 모두 준다.
TEST(CompositionPlayerSync_AutomaticBlendOut) {
    SyncFixture fixture;
    const MutableData data = fixture.MakeSynced();
    REQUIRE(fixture.ready && data);
    REQUIRE(!fixture.Play(data).IsNull());
    REQUIRE(fixture.Frame(1.5) && fixture.Collect());
    CHECK(fixture.sources.IsEmpty());
    // 끝나기 0.25초 전부터 블렌드 아웃한다.
    REQUIRE(fixture.Frame(0.375) && fixture.Collect() && fixture.sources.Size() == 1);
    CHECK(Near(fixture.sources[0].weight, 0.5f, Tolerance));
    float moved = 0.0f;
    for (const AnimationCompositionRange& range : fixture.sources[0].ranges) {
        moved += range.end - range.begin;
    }

    CHECK(Near(moved, 0.375f, Tolerance));
    CHECK(Near(fixture.sources[0].ranges.Last().end, 1.875f, Tolerance));
    // 끝난 재생은 이끌지 않는다.
    REQUIRE(fixture.Frame(0.5) && fixture.Collect());
    CHECK(fixture.sources.IsEmpty());
}

TEST(CompositionPlayerSync_NeedsMarkersAndKeepsTheOrder) {
    SyncFixture fixture;
    const MutableData first = fixture.MakeSynced("First");
    const MutableData plain = fixture.MakeSynced("Plain", false);
    const MutableData last = fixture.MakeSynced("Last");
    REQUIRE(fixture.ready && first && plain && last);
    for (const MutableData& data : {first, plain, last}) {
        REQUIRE(!fixture.Play(data).IsNull());
    }

    // 블렌드 인을 넘긴다.
    REQUIRE(fixture.Frame(0.5));
    REQUIRE(fixture.player.StopAll(SyncFixture::SlowBlend()));
    REQUIRE(fixture.Frame(0.25) && fixture.Collect());
    REQUIRE(fixture.sources.Size() == 2);
    CHECK(fixture.sources[0].data == first.Get() && fixture.sources[1].data == last.Get());

    NFailAllocator failing(fixture.allocator);
    Array<AnimationCompositionSyncSource> out(failing);
    failing.FailOnAttempt(1);
    CHECK(fixture.player.CollectSyncSources(out).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
}

// 프레임이 끝난 뒤에 옮긴 재생은 지금 위치를 준다.
TEST(CompositionPlayerSync_GivesTheMovedPosition) {
    SyncFixture fixture;
    const MutableData data = fixture.MakeSynced();
    REQUIRE(fixture.ready && data);
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(!handle.IsNull());
    // 스스로 블렌드 아웃하는 중이라 옮길 수 있다.
    REQUIRE(fixture.Frame(1.875) && fixture.Collect() && fixture.sources.Size() == 1);
    CHECK(Near(fixture.sources[0].position, 1.875f, Tolerance));
    REQUIRE(fixture.player.SetPosition(handle, 1.8125f, false) && fixture.Collect());
    REQUIRE(fixture.sources.Size() == 1);
    CHECK(Near(fixture.sources[0].position, 1.8125f, Tolerance) &&
          Near(fixture.sources[0].ranges.Last().end, 1.875f, Tolerance));
}

// 다 빠진 재생은 끝나기 전에도 이끌지 않는다.
TEST(CompositionPlayerSync_InvisibleDoesNotLead) {
    SyncFixture fixture;
    const MutableData data = fixture.MakeSynced();
    REQUIRE(fixture.ready && data);
    // 가중이 0일 때 끊는다.
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.player.Stop(handle, SyncFixture::SlowBlend()));
    REQUIRE(fixture.Frame(0.25) && fixture.Collect());
    CHECK(fixture.sources.IsEmpty());
}

// 시작하지 못한 프레임에는 앞 프레임의 범위를 다시 주지 않는다.
TEST(CompositionPlayerSync_AFailedFrameForgetsTheRanges) {
    SyncFixture fixture;
    const MutableData data = fixture.MakeSynced();
    REQUIRE(fixture.ready && data);
    NFailAllocator failing(fixture.allocator);
    AnimationCompositionPlayer target(failing);
    const auto frame = [&](double delta) noexcept {
        if (!target.BeginFrame(delta, AnimationCompositionRootMotionScope::ActiveOnly)) {
            return false;
        }

        AnimationCompositionEvent event;
        while (target.NextImmediateEvent(event)) {
        }

        const bool isEnded = target.EndFrame(ClipEventFilterContext{}, fixture.random).IsOk();
        AnimationCompositionNotice notice;
        while (target.NextNotice(notice)) {
        }

        return isEnded;
    };
    const AnimationCompositionHandle handle = fixture.Play(data, {}, &target);
    REQUIRE(frame(0.5) && target.Stop(handle, SyncFixture::SlowBlend()) && frame(0.25));
    REQUIRE(target.CollectSyncSources(fixture.sources) && fixture.sources.Size() == 1);
    // 재생을 늘려 통지의 자리가 모자라게 한다.
    AnimationCompositionPlaySettings together;
    together.stopOthersInGroup = false;
    for (uint32 count = 0; count < 16; ++count) {
        REQUIRE(!fixture.Play(data, together, &target).IsNull());
    }

    failing.FailFromAttempt(1);
    REQUIRE(!target.BeginFrame(0.25, AnimationCompositionRootMotionScope::ActiveOnly));
    failing.DisableFailure();
    REQUIRE(target.CollectSyncSources(fixture.sources));
    CHECK(fixture.sources.IsEmpty());
}

} // namespace composition_player_sync_tests_file
} // namespace rocks::test
