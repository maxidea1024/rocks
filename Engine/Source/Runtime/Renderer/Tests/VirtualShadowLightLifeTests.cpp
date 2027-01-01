#include "VirtualShadowRendererBench.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowSceneState.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 광원의 수명 시험이다(Docs/Design/VirtualShadows 9.5절): 움직임, 정적 층을 쓰는가, 화면을 벗어난
// 광원이 페이지를 남기고 그동안의 변화를 받는가, 표의 예산.
using namespace rocks;

namespace virtual_shadow_light_life_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

constexpr uint64 LampKey = 1;
constexpr uint64 SunKey = 100;
constexpr uint64 ViewKey = 7;
constexpr bool BothWays[] = {false, true};
// 전구가 화면을 벗어나 있는 프레임 수다. 마지막 것은 하나가 많다.
constexpr uint32 AwayFrames[] = {1, VirtualShadowIdleLightFrames, VirtualShadowIdleLightFrames + 1};

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.6, -0.8);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    return light;
}

RenderLightDesc Lamp(double x) noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Point;
    light.position = Vec3d(x, 0.0, 0.0);
    light.attenuationRadius = 800.0;
    return light;
}

VirtualShadowSettings SmallSettings() noexcept {
    VirtualShadowSettings settings = PlainVirtualShadowSettings();
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    return settings;
}

bool Near(double a, double b) noexcept {
    return math::Abs(a - b) < 1.0e-9;
}

// 이번에 더하지 않은 광원을 모두 lights의 값으로 남긴다. 남긴 수를 주고, 실패하면 99다.
uint32 KeepMissing(VirtualShadowMapList& maps, const RenderLightDesc& light) noexcept {
    SystemAllocator allocator;
    Array<VirtualShadowMissingLight> missing(allocator);
    if (!maps.FindMissing(missing)) {
        return 99;
    }

    uint32 kept = 0;
    for (const VirtualShadowMissingLight& entry : missing) {
        auto one = maps.KeepIdle(entry, light);
        if (!one) {
            return 99;
        }

        kept += one.Value() ? 1u : 0u;
    }

    return kept;
}

// 지난 맵이 모두 이번 맵 first부터의 번호로 이어지는가다.
bool RemapsTo(const VirtualShadowMapList& maps, uint32 old, uint32 first, uint32 count) noexcept {
    for (uint32 map = 0; map < count; ++map) {
        if (maps.Remaps()[old + map].map != first + map) {
            return false;
        }
    }

    return true;
}

} // namespace

// 새 광원은 0에서 시작하고, 바뀐 프레임에 1이 되어 열 프레임에 걸쳐 0으로 준다.
TEST(VirtualShadowLightLife_MovementFadesAfterTheLastChange) {
    SystemAllocator allocator;
    for (const bool directional : BothWays) {
        VirtualShadowMapList maps(allocator);
        const auto frame = [&](const RenderLightDesc& light) noexcept -> double {
            maps.Begin(SmallSettings());
            const double movement = maps.Movement(LampKey, directional ? ViewKey : 0, light);
            const bool added = directional
                                   ? maps.AddClipmap(LampKey, 0, ViewKey, light, Vec3d()).IsOk()
                                   : maps.AddLocalLight(LampKey, light, 2.0, 10.0).IsOk();
            return added && maps.Finish() ? movement : -1.0;
        };
        const RenderLightDesc before = directional ? Sun() : Lamp(0.0);
        RenderLightDesc after = directional ? Sun() : Lamp(5.0);
        if (directional) {
            after.direction = Vec3d(0.0, 0.8, -0.6);
        }

        CHECK(frame(before) == 0.0);
        CHECK(frame(before) == 0.0);
        CHECK(frame(after) == 1.0);
        for (uint32 still = 1; still <= VirtualShadowMovementFrames + 2; ++still) {
            const double expected = 1.0 - 0.1 * math::Min(still, 10u);
            CHECK(Near(frame(after), expected));
        }

        // 계속 바뀌면 1이다. 조명 채널도 바뀐 것이다.
        CHECK(frame(before) == 1.0 && frame(after) == 1.0);
        after.lightingChannels ^= 2u;
        CHECK(frame(after) == 1.0 && Near(frame(after), 0.9));
        // 그림자에 닿지 않는 값은 바뀐 것이 아니다.
        after.color = Vec3d(0.5, 0.25, 0.125);
        CHECK(Near(frame(after), 0.8));
    }
}

// 화면마다의 방향광은 따로 센다.
TEST(VirtualShadowLightLife_ViewsCountSeparately) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    RenderLightDesc sun = Sun();
    maps.Begin(SmallSettings());
    REQUIRE(maps.AddClipmap(SunKey, 0, 1, sun, Vec3d()));
    REQUIRE(maps.Finish());
    sun.direction = Vec3d(0.0, 0.8, -0.6);
    maps.Begin(SmallSettings());
    CHECK(maps.Movement(SunKey, 1, sun) == 1.0 && maps.Movement(SunKey, 2, sun) == 0.0);
}

// 이어서 세 프레임째 바뀌는 광원은 정적 층을 쓰지 않는다. 바뀌지 않은 첫 프레임에 다시 쓰며
// 페이지를 버리고, 그다음부터 잇는다.
TEST(VirtualShadowLightLife_MovingLightsSkipTheStaticLayer) {
    SystemAllocator allocator;
    for (const bool directional : BothWays) {
        VirtualShadowMapList maps(allocator);
        double turn = 0.0;
        const auto frame = [&](bool moves) noexcept {
            turn += moves ? 0.01 : 0.0;
            RenderLightDesc light = directional ? Sun() : Lamp(turn);
            if (directional) {
                light.direction = Vec3d(0.0, math::Sin(turn), -math::Cos(turn));
            }

            maps.Begin(SmallSettings());
            REQUIRE(directional ? maps.AddClipmap(LampKey, 0, ViewKey, light, Vec3d()).IsOk()
                                : maps.AddLocalLight(LampKey, light, 2.0, 10.0).IsOk());
            REQUIRE(maps.Finish());
        };
        // 맵 자료의 플래그까지 같다.
        const auto isCached = [&]() noexcept {
            uint32 words[VirtualShadowMapWords];
            uint32 cached = 0;
            for (const VirtualShadowMap& map : maps.Maps()) {
                EncodeVirtualShadowMap(map, VirtualShadowScreen{}, words);
                cached +=
                    (words[VirtualShadowMapFlags] & VirtualShadowMapStaticLayer) != 0 ? 1u : 0u;
                CHECK(((words[VirtualShadowMapFlags] & VirtualShadowMapStaticLayer) != 0) ==
                      map.usesStaticLayer);
            }

            CHECK(cached == 0 || cached == maps.Maps().Size());
            return cached != 0;
        };
        const auto continues = [&]() noexcept {
            return RemapsTo(maps, 0, 0, static_cast<uint32>(maps.Maps().Size()));
        };
        frame(false);
        CHECK(isCached());
        frame(false);
        CHECK(isCached() && continues());
        // 두 프레임까지는 멈췄다 움직이는 광원과 구별하지 않는다.
        frame(true);
        CHECK(isCached() && !continues());
        frame(true);
        CHECK(isCached());
        frame(false);
        CHECK(isCached() && continues());
        frame(true);
        frame(true);
        frame(true);
        CHECK(!isCached() && !continues());
        frame(true);
        CHECK(!isCached());
        frame(false);
        CHECK(isCached() && !continues());
        frame(false);
        CHECK(isCached() && continues());
    }
}

// 방향광이 받는 곳 mask를 쓰기 시작하거나 그만두면 페이지를 잇지 않는다. 움직인 것은 아니다.
TEST(VirtualShadowLightLife_MaskUseDropsPages) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    RenderLightDesc sun = Sun();
    const auto frame = [&](float radius) noexcept {
        sun.sourceRadius = radius;
        maps.Begin(SmallSettings());
        const bool still = maps.Movement(SunKey, ViewKey, sun) == 0.0;
        CHECK(still);
        REQUIRE(maps.AddClipmap(SunKey, 0, ViewKey, sun, Vec3d()));
        REQUIRE(maps.Finish());
    };
    frame(0.0f);
    CHECK(maps.Maps()[0].mask != VirtualShadowNone);
    frame(1.0f);
    CHECK(maps.Maps()[0].mask == VirtualShadowNone);
    CHECK(maps.Remaps()[0].map == VirtualShadowNone);
    frame(1.0f);
    CHECK(RemapsTo(maps, 0, 0, 3));
    frame(0.0f);
    CHECK(maps.Remaps()[0].map == VirtualShadowNone);
}

// 화면을 벗어난 광원은 열 프레임 동안 목록의 끝에 남아 페이지를 잇는다.
TEST(VirtualShadowLightLife_IdleLightsKeepTheirPages) {
    SystemAllocator allocator;
    for (const uint32 away : AwayFrames) {
        VirtualShadowMapList maps(allocator);
        const auto begin = [&](bool lamp) noexcept -> uint32 {
            maps.Begin(SmallSettings());
            if (lamp && !maps.AddLocalLight(LampKey, Lamp(0.0), 2.0, 10.0)) {
                return NoVirtualShadow;
            }

            auto sun = maps.AddClipmap(SunKey, 0, ViewKey, Sun(), Vec3d());
            return sun ? sun.Value() : NoVirtualShadow;
        };
        REQUIRE(begin(true) == 1);
        REQUIRE(maps.Finish());
        const uint32 lampMip = maps.Maps()[0].firstMip;
        for (uint32 frame = 1; frame <= away; ++frame) {
            const bool stays = frame <= VirtualShadowIdleLightFrames;
            REQUIRE(begin(false) == 0);
            CHECK(KeepMissing(maps, Lamp(0.0)) == (stays ? 1u : 0u));
            REQUIRE(maps.Finish());
            CHECK(maps.LightCount() == (stays ? 2u : 1u) && maps.FirstMap(0) == 0);
            // 해가 먼저다. 첫 프레임에는 전구가 앞에서 뒤로 옮겨 간다.
            const uint32 lampMap = frame == 1 ? 0u : 3u;
            CHECK(RemapsTo(maps, frame == 1 ? 6u : 0u, 0, 3));
            if (!stays) {
                CHECK(maps.Remaps()[lampMap].map == VirtualShadowNone);
                continue;
            }

            CHECK(RemapsTo(maps, lampMap, 3, 6));
            CHECK(maps.FirstMap(1) == 3 && maps.MapCount(1) == 6 && maps.ViewKey(1) == 0 &&
                  maps.ViewKey(0) == ViewKey);
            for (uint32 face = 0; face < 6; ++face) {
                const VirtualShadowMap& map = maps.Maps()[3 + face];
                CHECK(map.idle && map.usesStaticLayer && map.firstMip == lampMip);
                CHECK(map.projection.origin == Lamp(0.0).position && map.radius == 800.0);
            }

            CHECK(!maps.Maps()[0].idle);
        }

        // 돌아오면 쉬는 동안 남아 있던 페이지를 잇는다.
        REQUIRE(begin(true) == 1);
        CHECK(KeepMissing(maps, Lamp(0.0)) == 0);
        REQUIRE(maps.Finish());
        CHECK(maps.LightCount() == 2 && !maps.Maps()[0].idle);
        CHECK(RemapsTo(maps, 0, 6, 3));
        const bool kept = away <= VirtualShadowIdleLightFrames;
        CHECK(!kept || RemapsTo(maps, 3, 0, 6));
        CHECK(maps.Remaps().Size() == (kept ? 9u : 3u));
    }
}

// 쉬는 방향광은 지난 단계를 그대로 두고, 돌아온 화면이 옮겨 가 있으면 그때 옮긴다. 첫 프레임에는
// 지난 표에서 읽을 것이 없다.
TEST(VirtualShadowLightLife_IdleClipmapsWaitForTheView) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const Vec3d camera(500.0, 300.0, 170.0);
    const auto frame = [&](bool second, const Vec3d& eye) noexcept {
        maps.Begin(SmallSettings());
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()));
        if (second) {
            REQUIRE(maps.AddClipmap(SunKey, 1, 2, Sun(), eye));
        }

        CHECK(KeepMissing(maps, Sun()) <= 1);
        REQUIRE(maps.Finish());
    };
    frame(true, camera);
    const Vec3d origin = maps.Maps()[3].projection.origin;
    frame(false, camera);
    frame(false, camera);
    REQUIRE(maps.LightCount() == 2 && maps.ViewKey(1) == 2);
    for (uint32 step = 0; step < 3; ++step) {
        const VirtualShadowMap& map = maps.Maps()[3 + step];
        CHECK(map.idle && map.clipmap && map.view == VirtualShadowAllViews &&
              map.level == 8 + static_cast<int32>(step) && map.stepsLeft == 2 - step);
    }

    CHECK(maps.Maps()[3].projection.origin == origin && RemapsTo(maps, 3, 3, 3));
    frame(true, camera + Vec3d(1024.0, 0.0, 0.0));
    CHECK(RemapsTo(maps, 3, 3, 3) && maps.Remaps()[3].shift == IntVec2(0, 64));
    CHECK(maps.Maps()[3].view == 1 && !maps.Maps()[3].idle);
    CHECK(!maps.Previous(0).IsNone() && maps.Previous(1).IsNone());
    frame(true, camera);
    CHECK(!maps.Previous(1).IsNone());
}

// 쉬는 동안 바뀐 광원, 종류가 바뀐 광원, 쉬지 않고 움직이던 광원은 남기지 않는다.
TEST(VirtualShadowLightLife_ChangedLightsAreNotKept) {
    SystemAllocator allocator;
    const auto start = [&](VirtualShadowMapList& maps, uint32 moves) noexcept {
        for (uint32 frame = 0; frame <= moves; ++frame) {
            maps.Begin(SmallSettings());
            REQUIRE(maps.AddLocalLight(LampKey, Lamp(frame), 2.0, 10.0));
            REQUIRE(maps.Finish());
        }

        maps.Begin(SmallSettings());
    };
    RenderLightDesc spot = Lamp(0.0);
    spot.kind = RenderLightKind::Spot;
    RenderLightDesc wide = Lamp(0.0);
    wide.attenuationRadius = 900.0;
    RenderLightDesc channels = Lamp(0.0);
    channels.lightingChannels ^= 2u;
    const RenderLightDesc changed[] = {Lamp(1.0), spot, wide, channels, Sun()};
    for (const RenderLightDesc& light : changed) {
        VirtualShadowMapList maps(allocator);
        start(maps, 0);
        CHECK(KeepMissing(maps, light) == 0);
        REQUIRE(maps.Finish());
        CHECK(maps.LightCount() == 0 && maps.Remaps()[0].map == VirtualShadowNone);
    }

    // 쉬지 않고 이어서 그리는 광원도 같다. 반경 밖의 물체는 옛 페이지에 없다.
    const RenderLightDesc drawn[] = {Lamp(1.0), wide, channels};
    for (const RenderLightDesc& light : drawn) {
        VirtualShadowMapList maps(allocator);
        start(maps, 0);
        REQUIRE(maps.AddLocalLight(LampKey, light, 2.0, 10.0));
        REQUIRE(maps.Finish());
        CHECK(maps.Remaps()[0].map == VirtualShadowNone);
    }

    VirtualShadowMapList moving(allocator);
    start(moving, VirtualShadowUncachedChanges);
    CHECK(KeepMissing(moving, Lamp(VirtualShadowUncachedChanges)) == 0);
    VirtualShadowMapList slower(allocator);
    start(slower, VirtualShadowUncachedChanges - 1);
    CHECK(KeepMissing(slower, Lamp(VirtualShadowUncachedChanges - 1)) == 1);
    REQUIRE(slower.Finish());
    // Finish 뒤에는 남길 수 없다.
    CHECK(slower.KeepIdle({LampKey, 0, 0}, Lamp(0.0)).Error() == ErrorCode::InvalidArgument);
}

// 표가 상한을 넘으면 오래 쉰 광원부터 놓고, 보이는 광원은 쉬는 광원이 다 빠진 뒤에야 성기게 한다.
TEST(VirtualShadowLightLife_IdleLightsLeaveTheTableFirst) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const uint64 lampBytes = 6 * VirtualShadowLocalCells(0).Bytes();
    const uint32 fits = static_cast<uint32>(VirtualShadowTableBudgetBytes / lampBytes);
    REQUIRE(fits > 8);
    const auto frame = [&](uint32 first, uint32 count) noexcept {
        maps.Begin(SmallSettings());
        for (uint32 lamp = first; lamp < first + count; ++lamp) {
            REQUIRE(maps.AddLocalLight(lamp + 1, Lamp(0.0), 0.0, 10.0 + lamp));
        }

        REQUIRE(KeepMissing(maps, Lamp(0.0)) != 99);
        REQUIRE(maps.Finish());
    };
    // 넷이 먼저 쉬고(0–3), 그다음 넷이 쉰다(4–7).
    frame(0, 8);
    frame(4, 4);
    CHECK(maps.LightCount() == 8);
    // 하나가 모자란 자리다. 오래 쉰 넷 가운데 하나만 빠지고 보이는 것은 그대로다.
    frame(8, fits - 7);
    CHECK(maps.LightCount() == fits && maps.LoweredLights() == 0);
    // 지난 목록: 4–7(번호 0–3), 0–3(번호 4–7)이다.
    for (uint32 old = 0; old < 8; ++old) {
        CHECK((maps.Remaps()[old * 6].map != VirtualShadowNone) == (old != 7));
    }

    // 자리가 하나뿐이면 가장 늦게 쉰 것만 남는다.
    frame(100, fits - 1);
    CHECK(maps.LightCount() == fits && maps.LoweredLights() == 0);
    // 보이는 것만으로 넘치면 모두 빠지고 성기게 한다.
    frame(200, fits + 2);
    CHECK(maps.LightCount() == fits + 2 && maps.LoweredLights() != 0);
    for (const VirtualShadowMap& map : maps.Maps()) {
        CHECK(!map.idle);
    }
}

// 광원이 화면을 벗어난 동안 바뀐 물체의 페이지는 돌아온 프레임에 다시 그리고, 나머지는 그대로 쓴다.
TEST(VirtualShadowLightLife_IdlePagesReceiveInvalidations) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, VirtualShadowMinPages);
    VirtualShadowRunCounter runs;
    Array<VirtualShadowInvalidation> boxes(allocator);
    const auto frame = [&](bool visible, Span<const VirtualShadowChange> changes) noexcept {
        maps.Begin(SmallSettings());
        if (visible) {
            REQUIRE(maps.AddLocalLight(LampKey, Lamp(0.0), 0.0, 10.0));
        }

        REQUIRE(maps.AddClipmap(SunKey, 0, ViewKey, Sun(), Vec3d()));
        CHECK(KeepMissing(maps, Lamp(0.0)) == (visible ? 0u : 1u));
        REQUIRE(maps.Finish());
        Array<VirtualShadowInvalidationLight> lights(allocator);
        for (uint32 light = 0; light < maps.LightCount(); ++light) {
            REQUIRE(lights.TryPushBack({maps.FirstMap(light), maps.MapCount(light),
                                        maps.ViewKey(light) != 0 ? 0 : NoVirtualShadowViewSlot}));
        }

        boxes.Clear();
        Array<uint32> deferred(allocator);
        REQUIRE(AppendVirtualShadowInvalidations(maps.Maps(), lights.View(), changes, scheduler,
                                                 boxes, deferred));
        CHECK(deferred.IsEmpty());
        const VirtualShadowPageMark marks[] = {{0, 0, true, 64, 64, 64, 64},
                                               {0, 0, true, 5, 5, 5, 5}};
        runs.BeginFrame(1, 1000);
        REQUIRE(pages.Run({&maps, 0,
                           visible ? Span<const VirtualShadowPageMark>(marks)
                                   : Span<const VirtualShadowPageMark>{},
                           runs.Next(), 1, boxes.View()}));
    };
    const auto draws = [&](uint32 x, uint32 y) noexcept {
        const uint32 cell = maps.Maps()[0].table + y * VirtualShadowMapPages + x;
        return pages.Table()[cell] & (VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic);
    };
    constexpr uint32 Both = VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic;
    frame(true, {});
    CHECK(draws(64, 64) == Both && draws(5, 5) == Both);
    frame(false, {});
    // 문이 열린다. 첫 면(−X)의 가운데다.
    VirtualShadowChange door;
    door.center = Vec3d(-100.0, 0.0, 0.0);
    door.extent = Vec3(1.0f, 1.0f, 1.0f);
    door.touchesStatic = true;
    frame(false, Span<const VirtualShadowChange>(&door, 1));
    frame(false, {});
    frame(true, {});
    CHECK(pages.NewRequests() == 0);
    CHECK(draws(64, 64) == Both && draws(5, 5) == 0);
}

// 어느 할당이 실패해도 OutOfMemory이고 다음 프레임부터 다시 쓴다.
TEST(VirtualShadowLightLife_SurvivesFailedAllocations) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    bool finished = false;
    for (uint64 attempt = 1; attempt < 100 && !finished; ++attempt) {
        VirtualShadowMapList maps(allocator);
        const auto frame = [&](bool visible) noexcept -> Result<void> {
            maps.Begin(SmallSettings());
            Array<VirtualShadowMissingLight> missing(allocator);
            Result<uint32> added = Result<uint32>::Success(0);
            for (uint32 lamp = 0; visible && added && lamp < 5; ++lamp) {
                added = maps.AddLocalLight(lamp + 1, Lamp(0.0), 3.0, 10.0);
            }

            if (added) {
                added =
                    maps.AddClipmap(SunKey, visible ? 0u : 1u, visible ? 1u : 2u, Sun(), Vec3d());
            }

            Result<void> status =
                added ? maps.FindMissing(missing) : Result<void>::Failure(added.Error());
            for (const VirtualShadowMissingLight& light : missing) {
                if (!status) {
                    break;
                }

                auto kept = maps.KeepIdle(light, light.viewKey != 0 ? Sun() : Lamp(0.0));
                status = kept ? Result<void>::Success() : Result<void>::Failure(kept.Error());
            }

            return status ? maps.Finish() : Move(status);
        };
        REQUIRE(frame(true));
        allocator.FailOnAttempt(attempt);
        const Result<void> status = frame(false);
        finished = allocator.Attempts() < attempt;
        CHECK(status.IsOk() || status.Error() == ErrorCode::OutOfMemory);
        CHECK(!finished || (status.IsOk() && maps.LightCount() == 7));
        allocator.DisableFailure();
        REQUIRE(frame(true));
        CHECK(status.IsOk() || maps.Remaps().IsEmpty());
        CHECK(maps.LightCount() == (status.IsOk() ? 7u : 6u));
    }

    CHECK(finished);
}

// 렌더러: 카메라가 돌아서 보이지 않는 전구는 맵을 남기고, 요청과 그릴 것은 갖지 않고, 그동안 옮긴
// 물체를 받는다.
TEST(VirtualShadowLightLife_RendererKeepsLightsOutOfView) {
    using namespace virtual_shadow_renderer_bench;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start());
    REQUIRE(bench.Virtual().Maps() != nullptr);
    const VirtualShadowMapList& maps = *bench.Virtual().Maps();
    CHECK(maps.LightCount() == LightCount);
    const uint32 spot = maps.FirstMap(bench.Virtual().LightOf(SpotRow, 0));
    const VirtualShadowProjection seen = maps.Maps()[spot].projection;
    // 광원들에서 먼 곳에서 반대쪽을 본다.
    const Vec3d home = bench.views[0].cameraLocation;
    bench.views[0].cameraLocation = Vec3d(-9000.0, 0.0, 0.0);
    bench.views[0].cameraRotation = Rotator<double>(0.0, 180.0, 0.0);
    RenderInstanceTransform moved;
    moved.id = RenderInstanceId{SlotHandle{1, 1}};
    moved.localToWorld = Mat4d::Translation(Vec3d(1000.0, 60.0, 0.0));
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Frame(changes));
    CHECK(bench.Virtual().LightOf(SpotRow, 0) == NoVirtualShadow &&
          bench.Virtual().LightOf(PointRow, 0) == NoVirtualShadow &&
          bench.Virtual().LightOf(SunRow, 0) == 0);
    REQUIRE(maps.LightCount() == LightCount);
    uint32 idle = NoVirtualShadow;
    for (uint32 light = 1; light < maps.LightCount(); ++light) {
        const VirtualShadowMap& map = maps.Maps()[maps.FirstMap(light)];
        CHECK(map.idle && !map.clipmap);
        idle = maps.MapCount(light) == 1 ? light : idle;
    }

    REQUIRE(idle != NoVirtualShadow);
    CHECK(maps.Remaps()[spot].map == maps.FirstMap(idle));
    CHECK(maps.Maps()[maps.FirstMap(idle)].projection.origin == seen.origin);
    bool invalidated = false;
    for (const VirtualShadowInvalidation& entry : bench.Virtual().Invalidations()) {
        invalidated = invalidated || entry.firstMap == maps.FirstMap(idle);
    }

    CHECK(invalidated);
    for (const VirtualShadowPageMark& mark : bench.Virtual().View(0).marks) {
        CHECK(!maps.Maps()[mark.map].idle);
    }

    // 돌아오면 같은 맵을 잇는다.
    const uint32 idleMap = maps.FirstMap(idle);
    bench.views[0].cameraLocation = home;
    bench.views[0].cameraRotation = Rotator<double>();
    REQUIRE(bench.Frame());
    REQUIRE(bench.ReadsVirtual(0, SpotRow));
    CHECK(maps.Remaps()[idleMap].map == maps.FirstMap(bench.Virtual().LightOf(SpotRow, 0)));

    // 지운 광원은 바로 없어진다.
    const RenderLightId removed{SlotHandle{SpotRow, 1}};
    SceneChangeList removal;
    removal.lightRemoves = Span<const RenderLightId>(&removed, 1);
    REQUIRE(bench.Frame(removal));
    CHECK(maps.LightCount() == LightCount - 1);
}

// 렌더러: 화면 하나가 쉬어도 그 화면의 해는 열 프레임 동안 남고, 그 화면의 칸으로 바뀐 물체를
// 받는다.
TEST(VirtualShadowLightLife_RendererKeepsTheSunOfAnIdleView) {
    using namespace virtual_shadow_renderer_bench;
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    REQUIRE(bench.surface.ready && bench.Start());
    REQUIRE(bench.Virtual().Maps() != nullptr);
    const VirtualShadowMapList& maps = *bench.Virtual().Maps();
    CHECK(maps.LightCount() == LightCount + 1);
    bench.viewCount = 1;
    for (uint32 frame = 1; frame <= VirtualShadowIdleLightFrames + 1; ++frame) {
        RenderInstanceTransform moved;
        moved.id = RenderInstanceId{SlotHandle{1, 1}};
        moved.localToWorld = Mat4d::Translation(Vec3d(1000.0, 5.0 * frame, 0.0));
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        REQUIRE(bench.Frame(changes));
        if (frame > VirtualShadowIdleLightFrames) {
            CHECK(maps.LightCount() == LightCount);
            break;
        }

        REQUIRE(maps.LightCount() == LightCount + 1);
        const uint32 first = maps.FirstMap(LightCount);
        CHECK(maps.Maps()[first].idle && maps.Maps()[first].clipmap);
        bool invalidated = false;
        for (const VirtualShadowInvalidation& entry : bench.Virtual().Invalidations()) {
            invalidated = invalidated || entry.firstMap == first;
        }

        CHECK(invalidated);
    }
}

// 렌더러: 움직이는 전구는 성긴 mip을 읽고, 멈추면 열 프레임에 걸쳐 돌아온다.
TEST(VirtualShadowLightLife_RendererUsesTheMovement) {
    using namespace virtual_shadow_renderer_bench;
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.settings.virtualShadows.localBias = {0.5f, 2.5f};
    bench.settings.virtualShadows.directionalBias = {0.0f, 3.0f};
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.surface.ready && bench.Start());
    const auto biasOf = [&](uint32 row) noexcept {
        const VirtualShadowMapList& maps = *bench.Virtual().Maps();
        return maps.Maps()[maps.FirstMap(bench.Virtual().LightOf(row, 0))].detailBias;
    };
    const double sunBias = biasOf(SunRow);
    CHECK(Near(biasOf(SpotRow), 0.5));
    for (uint32 frame = 0; frame <= VirtualShadowMovementFrames; ++frame) {
        RenderLightUpdate updates[2];
        updates[0].id = RenderLightId{SlotHandle{SpotRow, 1}};
        updates[0].desc = bench.lights[SpotRow];
        updates[0].desc.position.x += 5.0;
        updates[1].id = RenderLightId{SlotHandle{SunRow, 1}};
        updates[1].desc = bench.lights[SunRow];
        updates[1].desc.direction = Vec3d(0.0, 0.6, 0.8);
        SceneChangeList changes;
        changes.lightUpdates = Span<const RenderLightUpdate>(updates, frame == 0 ? 2 : 0);
        REQUIRE(bench.Frame(changes));
        CHECK(Near(biasOf(SpotRow), 0.5 + 2.0 * (1.0 - 0.1 * frame)));
        CHECK(frame != 0 || biasOf(SunRow) > sunBias + 1.0);
        CHECK(Near(biasOf(PointRow), 0.5));
    }

    CHECK(Near(biasOf(SunRow), sunBias));
}

} // namespace virtual_shadow_light_life_tests_file
