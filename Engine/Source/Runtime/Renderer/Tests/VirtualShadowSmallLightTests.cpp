#include "VirtualShadowRendererBench.h"
#include "VirtualShadowTestSettings.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowPoolPressure.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 화면에서 아주 작은 지역 광원이 물체의 변화를 미루는 시험이다(Docs/Design/VirtualShadows 13.4절).
using namespace rocks;

namespace virtual_shadow_small_light_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

constexpr uint64 SunKey = 100;
// 마지막 mip만 읽는 광원과 가까운 광원의 가장 또렷한 mip이다.
constexpr double SmallMip = 9.0;
constexpr double NearMip = 2.0;
constexpr uint32 AllLightsAtOnce = VirtualShadowMaxSmallLightUpdates;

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

// 한 프레임에 보이는 전구 하나다.
struct Shown {
    uint64 key = 0;
    double mip = SmallMip;
    double x = 0.0;
    double poolBias = 0.0;
};

VirtualShadowSettings SettingsOf(uint32 updates, bool cache = true) noexcept {
    VirtualShadowSettings settings = PlainVirtualShadowSettings();
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    settings.maxSmallLightUpdates = updates;
    settings.cache = cache;
    return settings;
}

// 전구들로 한 프레임을 만든다. 보이지 않게 된 전구는 원점에 그대로 있는 것으로 남긴다.
Result<void> Frame(VirtualShadowMapList& maps, Span<const Shown> lamps,
                   const VirtualShadowSettings& settings) noexcept {
    maps.Begin(settings);
    for (const Shown& lamp : lamps) {
        if (auto added = maps.AddLocalLight(lamp.key, Lamp(lamp.x), lamp.mip, 10.0, lamp.poolBias);
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    SystemAllocator allocator;
    Array<VirtualShadowMissingLight> missing(allocator);
    if (auto found = maps.FindMissing(missing); !found) {
        return found;
    }

    for (const VirtualShadowMissingLight& light : missing) {
        if (auto kept = maps.KeepIdle(light, Lamp(0.0)); !kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    return maps.Finish();
}

bool Runs(VirtualShadowMapList& maps, const Shown& lamp, uint32 updates = 1,
          bool cache = true) noexcept {
    return Frame(maps, Span<const Shown>(&lamp, 1), SettingsOf(updates, cache)).IsOk();
}

// 새로 그리는 광원의 bit다. 그런 광원은 얼지 않은 것이어야 한다.
uint32 RedrawsOf(const VirtualShadowMapList& maps) noexcept {
    uint32 bits = 0;
    for (uint32 light = 0; light < maps.LightCount(); ++light) {
        CHECK(!maps.Redraws(light) || !maps.IsFrozen(light));
        bits |= maps.Redraws(light) ? 1u << light : 0u;
    }

    return bits;
}

// 작은 전구 둘(x가 0과 900)을 한 번 이상 본 목록이다. 상자 At(400)은 둘에 닿는다.
struct TwoLamps {
    explicit TwoLamps(Allocator& allocator) noexcept
        : maps(allocator), entries(allocator), found(allocator), deferred(allocator),
          scheduler(allocator) {
        const Shown lamps[] = {{1}, {2, SmallMip, 900.0}};
        ready = Frame(maps, Span<const Shown>(lamps), SettingsOf(1)).IsOk() &&
                Frame(maps, Span<const Shown>(lamps), SettingsOf(1)).IsOk();
        for (uint32 light = 0; ready && light < 2; ++light) {
            ready = maps.IsFrozen(light) &&
                    entries.TryPushBack({maps.FirstMap(light), maps.MapCount(light)}).IsOk();
        }
    }

    bool Collect(Span<const VirtualShadowChange> changes) noexcept {
        found.Clear();
        deferred.Clear();
        return AppendVirtualShadowInvalidations(maps.Maps(), entries.View(), changes, scheduler,
                                                found, deferred)
            .IsOk();
    }

    // 이 광원을 가리키는 무효화의 수다. wholeOnly면 두 층을 통째로 버리는 것만 센다.
    uint32 CountOf(uint32 light, bool wholeOnly = false) const noexcept {
        uint32 count = 0;
        for (const VirtualShadowInvalidation& entry : found) {
            const bool whole = entry.wholeMaps && entry.touchesStatic && entry.maps == 0x3fu;
            count += entry.firstMap == entries[light].firstMap && (whole || !wholeOnly) ? 1u : 0u;
        }

        return count;
    }

    VirtualShadowMapList maps;
    Array<VirtualShadowInvalidationLight> entries;
    Array<VirtualShadowInvalidation> found;
    Array<uint32> deferred;
    WorkerScheduler scheduler;
    bool ready = false;
};

VirtualShadowChange BoxAt(double x, bool touchesStatic, bool fillsHole) noexcept {
    VirtualShadowChange change;
    change.center = Vec3d(x, 0.0, 0.0);
    change.extent = Vec3(10.0f, 10.0f, 10.0f);
    change.touchesStatic = touchesStatic;
    change.fillsHole = fillsHole;
    return change;
}

} // namespace

// 지난 프레임에도 작았고, 바뀌지 않았고, 캐시를 켠 광원만 미룬다. 맵의 플래그도 같다.
TEST(VirtualShadowSmallLights_FreezeFromTheSecondFrame) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    // 미루면 1, 아니면 0, 실패면 2다.
    const auto frozen = [&](const Shown& lamp, bool cache = true) noexcept -> uint32 {
        if (!Runs(maps, lamp, 1, cache) || maps.LightCount() != 1) {
            return 2;
        }

        for (const VirtualShadowMap& map : maps.Maps()) {
            uint32 words[VirtualShadowMapWords];
            EncodeVirtualShadowMap(map, VirtualShadowScreen{}, words);
            CHECK(map.frozen == maps.IsFrozen(0));
            CHECK(((words[VirtualShadowMapFlags] & VirtualShadowMapFrozen) != 0) == map.frozen);
        }

        // 밀린 것이 없으므로 새로 그릴 것도 없다.
        CHECK(!maps.Redraws(0));
        return maps.IsFrozen(0) ? 1 : 0;
    };
    const Shown small{1};
    const Shown moved{1, SmallMip, 5.0};
    const Shown near{1, NearMip};
    CHECK(frozen(small) == 0);
    CHECK(frozen(small) == 1 && frozen(small) == 1);
    // 광원이 옮긴 프레임에는 미루지 않는다. 멈추면 다시 미룬다.
    CHECK(frozen(moved) == 0);
    CHECK(frozen(moved) == 1);
    CHECK(frozen(small) == 0 && frozen(small) == 1);
    // 가까워지면 바로 풀리고, 멀어지면 한 프레임 뒤에 다시 미룬다.
    CHECK(frozen(near) == 0 && frozen(near) == 0);
    CHECK(frozen(small) == 0 && frozen(small) == 1);
    // 마지막 mip보다 하나 또렷한 mip을 읽으면 작은 광원이 아니다.
    CHECK(frozen({1, 6.4}) == 0 && frozen({1, 6.4}) == 0);
    CHECK(frozen(small) == 0 && frozen(small) == 1);
    // 캐시를 끄면 미루지 않는다.
    CHECK(frozen(small, false) == 0 && frozen(small, false) == 0);
    CHECK(frozen(small) == 1);

    // 쉬지 않고 움직이던 광원은 정적 층을 쓰는 프레임이 한 번 있어야 한다.
    for (uint32 step = 1; step <= VirtualShadowUncachedChanges; ++step) {
        CHECK(frozen({1, SmallMip, 5.0 * step}) == 0);
    }

    const Shown rested{1, SmallMip, 5.0 * VirtualShadowUncachedChanges};
    CHECK(!maps.Maps()[0].usesStaticLayer);
    CHECK(frozen(rested) == 0 && maps.Maps()[0].usesStaticLayer);
    CHECK(frozen(rested) == 1);
}

// 방향광은 미루지 않는다.
TEST(VirtualShadowSmallLights_SunsNeverWait) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    for (uint32 frame = 0; frame < 4; ++frame) {
        maps.Begin(SettingsOf(1));
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()) && maps.Finish());
        CHECK(!maps.IsFrozen(0) && !maps.Redraws(0) && !maps.Maps()[0].frozen);
        maps.Defer(0);
    }
}

// 미룬 것이 있는 광원은 오래 밀린 것부터, 같으면 번호의 차례로 상한만큼 새로 그린다.
TEST(VirtualShadowSmallLights_DeferredLightsTakeTurns) {
    SystemAllocator allocator;
    const Shown lamps[] = {{1}, {2}, {3}, {4}, {5}};
    // 상한마다 프레임별로 새로 그리는 광원이다. 밀린 차례는 3, 1, 그리고 함께 밀린 2와 4다.
    struct Turn {
        uint32 updates = 0;
        uint32 lights[5] = {};
    };
    constexpr Turn Turns[] = {{0, {0, 0, 0, 0, 0}},
                              {1, {0b01000, 0b00010, 0b00100, 0b10000, 0}},
                              {3, {0b01110, 0b10000, 0, 0, 0}},
                              {4, {0b11110, 0, 0, 0, 0}},
                              {AllLightsAtOnce, {0b11110, 0, 0, 0, 0}}};
    for (const Turn& turn : Turns) {
        VirtualShadowMapList maps(allocator);
        const auto frame = [&](uint32 updates) noexcept {
            return Frame(maps, Span<const Shown>(lamps), SettingsOf(updates)).IsOk();
        };
        REQUIRE(frame(0) && frame(0));
        maps.Defer(3);
        REQUIRE(frame(0));
        maps.Defer(1);
        REQUIRE(frame(0));
        // 이미 밀린 것은 처음 밀린 때를 지킨다.
        maps.Defer(4);
        maps.Defer(3);
        maps.Defer(2);
        uint32 waiting = 4;
        CHECK(maps.DeferredLights() == waiting);
        for (const uint32 expected : turn.lights) {
            REQUIRE(frame(turn.updates));
            CHECK(RedrawsOf(maps) == expected);
            waiting -= platform::PlatformMath::PopCount32(expected);
            CHECK(maps.DeferredLights() == waiting);
            // 차례가 아닌 광원은 모두 그대로 미룬다.
            for (uint32 light = 0; light < 5; ++light) {
                CHECK(maps.IsFrozen(light) == ((expected >> light & 1u) == 0));
            }
        }
    }
}

// 프레임마다 다시 밀려도 모든 광원에 차례가 고르게 온다.
TEST(VirtualShadowSmallLights_EveryLightGetsItsTurn) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const Shown lamps[] = {{1}, {2}, {3}, {4}, {5}};
    uint32 counts[5] = {};
    for (uint32 frame = 0; frame < 22; ++frame) {
        REQUIRE(Frame(maps, Span<const Shown>(lamps), SettingsOf(1)));
        for (uint32 light = 0; light < 5; ++light) {
            counts[light] += frame >= 2 && maps.Redraws(light) ? 1u : 0u;
            maps.Defer(light);
        }
    }

    for (const uint32 count : counts) {
        CHECK(count == 4);
    }
}

// 더는 미룰 수 없게 된 광원은 밀린 것이 있으면 상한과 상관없이 바로 한 번 새로 그린다.
TEST(VirtualShadowSmallLights_ThawedLightsRedrawAtOnce) {
    SystemAllocator allocator;
    // 가까워진다, 옮긴다, 캐시를 끈다.
    struct Thaw {
        Shown lamp;
        bool cache = true;
    };
    constexpr Thaw Thaws[] = {{{1, NearMip}}, {{1, SmallMip, 5.0}}, {{1}, false}};
    for (const Thaw& thaw : Thaws) {
        for (uint32 defers = 0; defers < 2; ++defers) {
            VirtualShadowMapList maps(allocator);
            REQUIRE(Runs(maps, {1}, 0) && Runs(maps, {1}, 0) && maps.IsFrozen(0));
            if (defers != 0) {
                maps.Defer(0);
            }

            REQUIRE(Runs(maps, {1}, 0));
            CHECK(maps.IsFrozen(0) && !maps.Redraws(0));
            REQUIRE(Runs(maps, thaw.lamp, 0, thaw.cache));
            CHECK(!maps.IsFrozen(0) && maps.Redraws(0) == (defers != 0));
            REQUIRE(Runs(maps, thaw.lamp, 0, thaw.cache));
            CHECK(!maps.Redraws(0));
        }
    }

    // 작지 않은 광원에는 밀린 것이 생기지 않는다.
    VirtualShadowMapList maps(allocator);
    REQUIRE(Runs(maps, {1, NearMip}) && Runs(maps, {1, NearMip}));
    maps.Defer(0);
    CHECK(maps.DeferredLights() == 0);
    REQUIRE(Runs(maps, {1, NearMip}));
    CHECK(!maps.Redraws(0));
}

// 풀이 차서 마지막 mip만 읽게 된 광원은 작은 광원이 아니다.
TEST(VirtualShadowSmallLights_PoolBiasDoesNotFreeze) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const Shown squeezed{1, 7.8, 0.0, 2.0};
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(Runs(maps, squeezed));
        CHECK(maps.Maps()[0].firstMip == VirtualShadowMipCount - 1);
        CHECK(!maps.IsFrozen(0) && !maps.Redraws(0));
        maps.Defer(0);
    }

    // 그 몫을 빼고도 마지막 mip이면 미룬다.
    const Shown small{1, 9.8, 0.0, 2.0};
    REQUIRE(Runs(maps, small) && Runs(maps, small));
    CHECK(maps.IsFrozen(0));
}

// 화면을 벗어난 광원은 밀린 것이 없을 때만 맵을 남긴다. 남은 동안에는 바뀐 물체를 바로 받는다.
TEST(VirtualShadowSmallLights_OnlyCleanLightsStayIdle) {
    SystemAllocator allocator;
    const Shown lamp{1};
    for (uint32 defers = 0; defers < 2; ++defers) {
        VirtualShadowMapList maps(allocator);
        REQUIRE(Runs(maps, lamp) && Runs(maps, lamp) && maps.IsFrozen(0));
        CHECK(maps.Maps()[0].frozen);
        if (defers != 0) {
            maps.Defer(0);
        }

        for (uint32 away = 0; away < 2; ++away) {
            REQUIRE(Frame(maps, {}, SettingsOf(1)));
            REQUIRE(maps.LightCount() == (defers != 0 ? 0u : 1u));
            if (defers == 0) {
                CHECK(!maps.IsFrozen(0) && !maps.Redraws(0));
                CHECK(maps.Maps()[0].idle && !maps.Maps()[0].frozen);
                maps.Defer(0);
            }
        }

        // 돌아온 첫 프레임에는 쉬는 동안 낡은 페이지를 먼저 그린다.
        REQUIRE(Runs(maps, lamp));
        CHECK(!maps.IsFrozen(0) && !maps.Redraws(0));
        REQUIRE(Runs(maps, lamp));
        CHECK(maps.IsFrozen(0) && !maps.Redraws(0));
    }

    // 새로 그린 프레임 바로 뒤에 벗어나도 남은 표시가 없다.
    VirtualShadowMapList maps(allocator);
    REQUIRE(Runs(maps, lamp) && Runs(maps, lamp));
    maps.Defer(0);
    REQUIRE(Runs(maps, lamp) && maps.Redraws(0));
    REQUIRE(Frame(maps, {}, SettingsOf(1)) && maps.LightCount() == 1);
    CHECK(!maps.Redraws(0) && !maps.IsFrozen(0));
}

TEST(VirtualShadowSmallLights_SurviveFailedAllocations) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const Shown lamps[] = {{1}, {2}, {3}};
    bool finished = false;
    for (uint64 attempt = 1; attempt < 100 && !finished; ++attempt) {
        VirtualShadowMapList maps(allocator);
        REQUIRE(Frame(maps, Span<const Shown>(lamps), SettingsOf(1)));
        maps.Defer(0);
        maps.Defer(2);
        allocator.FailOnAttempt(attempt);
        const Result<void> status = Frame(maps, Span<const Shown>(lamps), SettingsOf(1));
        finished = allocator.Attempts() < attempt;
        CHECK(status.IsOk() || status.Error() == ErrorCode::OutOfMemory);
        CHECK(!finished || (status.IsOk() && RedrawsOf(maps) == 0b001));
        allocator.DisableFailure();
        // 실패한 뒤에는 모든 광원이 처음이다. 남은 밀린 표시가 없다.
        REQUIRE(Frame(maps, Span<const Shown>(lamps), SettingsOf(1)));
        CHECK(RedrawsOf(maps) == (status.IsOk() ? 0b100u : 0u));
        CHECK(maps.IsFrozen(0) == status.IsOk());
    }

    CHECK(finished);
}

// 미루는 광원은 빠진 물체를 채우는 상자만 받고, 나머지가 닿으면 밀렸다고 알린다.
TEST(VirtualShadowSmallLights_OnlyHolesInvalidateFrozenLights) {
    SystemAllocator allocator;
    TwoLamps lamps(allocator);
    REQUIRE(lamps.ready);
    lamps.entries[0].frozen = true;
    for (uint32 layer = 0; layer < 2; ++layer) {
        const bool touchesStatic = layer != 0;
        const VirtualShadowChange plain = BoxAt(400.0, touchesStatic, false);
        const VirtualShadowChange hole = BoxAt(400.0, touchesStatic, true);
        REQUIRE(lamps.Collect(Span<const VirtualShadowChange>(&plain, 1)));
        CHECK(lamps.found.Size() == 1 && lamps.CountOf(1) == 1);
        CHECK(lamps.deferred.Size() == 1 && lamps.deferred[0] == 0);

        REQUIRE(lamps.Collect(Span<const VirtualShadowChange>(&hole, 1)));
        CHECK(lamps.found.Size() == 2 && lamps.CountOf(0) == 1 && lamps.CountOf(1) == 1);
        CHECK(lamps.found[0].touchesStatic == touchesStatic && !lamps.found[0].wholeMaps);
        CHECK(lamps.deferred.IsEmpty());

        // 둘이 함께 있으면 하나는 버리고 하나는 미룬다.
        const VirtualShadowChange both[] = {plain, hole, plain};
        REQUIRE(lamps.Collect(Span<const VirtualShadowChange>(both)));
        CHECK(lamps.CountOf(0) == 1 && lamps.CountOf(1) == 3);
        CHECK(lamps.deferred.Size() == 1);

        // 닿지 않는 상자로는 아무 일도 없다. 두 번째 전구에만 닿는다.
        const VirtualShadowChange far = BoxAt(1500.0, touchesStatic, false);
        REQUIRE(lamps.Collect(Span<const VirtualShadowChange>(&far, 1)));
        CHECK(lamps.found.Size() == 1 && lamps.deferred.IsEmpty());
    }

    // 부르는 쪽이 넣어 둔 번호는 그대로 둔다.
    lamps.entries[1].frozen = true;
    const VirtualShadowChange plain = BoxAt(400.0, true, false);
    REQUIRE(lamps.Collect({}));
    REQUIRE(lamps.deferred.TryPushBack(9));
    REQUIRE(AppendVirtualShadowInvalidations(lamps.maps.Maps(), lamps.entries.View(),
                                             Span<const VirtualShadowChange>(&plain, 1),
                                             lamps.scheduler, lamps.found, lamps.deferred));
    REQUIRE(lamps.deferred.Size() == 3 && lamps.found.IsEmpty());
    CHECK(lamps.deferred[0] == 9 && lamps.deferred[1] == 0 && lamps.deferred[2] == 1);
}

// 차례가 온 광원은 맵 전체를 한 번 버리고, 상자를 따로 받지 않는다. 바뀐 물체가 없어도 버린다.
TEST(VirtualShadowSmallLights_TurnsInvalidateWholeMaps) {
    SystemAllocator allocator;
    TwoLamps lamps(allocator);
    REQUIRE(lamps.ready);
    lamps.entries[1].redraws = true;
    REQUIRE(lamps.Collect({}));
    CHECK(lamps.found.Size() == 1 && lamps.CountOf(1, true) == 1);
    const VirtualShadowChange boxes[] = {BoxAt(400.0, true, false), BoxAt(400.0, false, true)};
    REQUIRE(lamps.Collect(Span<const VirtualShadowChange>(boxes)));
    CHECK(lamps.CountOf(0) == 2 && lamps.CountOf(1) == 1 && lamps.CountOf(1, true) == 1);
    CHECK(lamps.deferred.IsEmpty());
}

// 상자가 너무 많을 때: 정적 층에 닿는 것이 넘치면 모두 버리되, 미루는 광원은 빠진 물체가 있을 때만
// 버린다. 동적 층만 닿는 것이 넘쳐도 미루는 광원의 빠진 물체는 남는다.
TEST(VirtualShadowSmallLights_OverflowKeepsTheHoles) {
    SystemAllocator allocator;
    TwoLamps lamps(allocator);
    REQUIRE(lamps.ready);
    // 첫 전구에는 상자의 구가 닿지 않고 둘째에만 닿는 상자들이다.
    Array<VirtualShadowChange> changes(allocator);
    for (uint32 count = 0; count <= VirtualShadowMaxInvalidations; ++count) {
        REQUIRE(changes.TryPushBack(BoxAt(1500.0, true, false)));
    }

    // 어느 광원이 넘치게 했는지 모르므로 미루는 광원은 모두 밀린 것으로 본다.
    lamps.entries[0].frozen = true;
    REQUIRE(lamps.Collect(changes.View()));
    CHECK(lamps.found.Size() == 1 && lamps.CountOf(1, true) == 1);
    CHECK(lamps.deferred.Size() == 1 && lamps.deferred[0] == 0);
    changes[7].fillsHole = true;
    REQUIRE(lamps.Collect(changes.View()));
    CHECK(lamps.found.Size() == 2 && lamps.CountOf(0, true) == 1 && lamps.CountOf(1, true) == 1);
    CHECK(lamps.deferred.IsEmpty());

    // 차례가 온 광원도 한 번만 버린다.
    lamps.entries[0].frozen = false;
    lamps.entries[0].redraws = true;
    REQUIRE(lamps.Collect(changes.View()));
    CHECK(lamps.found.Size() == 2 && lamps.CountOf(0, true) == 1 && lamps.CountOf(1, true) == 1);

    // 미루던 것도 처음부터 다시 센다. 넘치기 전에 밀렸다고 적은 광원이 두 번 나오지 않는다.
    lamps.entries[0].redraws = false;
    lamps.entries[0].frozen = true;
    changes[7].fillsHole = false;
    changes[0] = BoxAt(400.0, true, false);
    REQUIRE(changes.TryPushBack(BoxAt(1500.0, true, false)));
    REQUIRE(lamps.Collect(changes.View()));
    CHECK(lamps.deferred.Size() == 1 && lamps.found.Size() == 1);

    // 동적 층만 닿는 것이 넘친다.
    for (VirtualShadowChange& change : changes) {
        change.touchesStatic = false;
    }

    changes.Last() = BoxAt(400.0, false, true);
    REQUIRE(lamps.Collect(changes.View()));
    CHECK(lamps.CountOf(0) == 1 && lamps.CountOf(0, true) == 0 && lamps.CountOf(1) == 1);
    CHECK(lamps.deferred.Size() == 1);
    for (const VirtualShadowInvalidation& entry : lamps.found) {
        CHECK(entry.wholeMaps == (entry.firstMap == lamps.entries[1].firstMap));
        CHECK(!entry.touchesStatic);
    }

    lamps.entries[0].frozen = false;
    lamps.entries[0].redraws = true;
    REQUIRE(lamps.Collect(changes.View()));
    CHECK(lamps.CountOf(0) == 1 && lamps.CountOf(0, true) == 1 && lamps.CountOf(1) == 1);
}

// 미루는 맵의 페이지: 낡음을 보지 않고, 한 층이라도 버리면 두 층을 함께 다시 그린다. 자리는
// 그대로다.
TEST(VirtualShadowSmallLights_FrozenPagesKeepBothLayers) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    // 이만한 풀이면 더 자세한 Polyte를 기다리는지를 프레임마다 모두 본다.
    VirtualShadowPageReference pages(allocator, VirtualShadowLodMinPages);
    VirtualShadowRunCounter runs;
    constexpr uint32 LastMip = VirtualShadowMipCount - 1;
    const VirtualShadowPageMark mark{0, LastMip, true, 0, 0, 0, 0};
    constexpr uint32 Both = VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic;
    uint32 number = 0;
    uint32 revision = 1;
    uint32 place = 0;
    // 그리는 층의 bit를 준다. invalid가 있으면 맵 전체에서 그 층을 버린다.
    const auto frame = [&](const Shown& lamp,
                           const VirtualShadowInvalidation* invalid = nullptr) noexcept -> uint32 {
        ++number;
        if (!Runs(maps, lamp)) {
            return NumericLimits<uint32>::Max();
        }

        runs.BeginFrame(1, 1000);
        VirtualShadowPageRun run{&maps, 0, Span<const VirtualShadowPageMark>(&mark, 1), runs.Next(),
                                 number};
        run.invalidateOnLodDelta = true;
        run.polyteRevision = revision;
        run.invalidations =
            Span<const VirtualShadowInvalidation>(invalid, invalid != nullptr ? 1u : 0u);
        if (!pages.Run(run)) {
            return NumericLimits<uint32>::Max();
        }

        const VirtualShadowMap& map = maps.Maps()[0];
        const uint32 entry =
            pages.Table()[map.table + VirtualShadowMipOffset(map.firstMip, LastMip)];
        CHECK((entry & VirtualShadowTableHere) != 0);
        // 풀의 한 줄이 여덟 페이지다.
        place = ((entry >> VirtualShadowTablePageYShift) & VirtualShadowTablePageMask) *
                    VirtualShadowPoolRowPages(VirtualShadowLodMinPages) +
                ((entry >> VirtualShadowTablePageXShift) & VirtualShadowTablePageMask);
        return entry & Both;
    };
    VirtualShadowInvalidation whole;
    whole.firstMap = 0;
    whole.maps = 0x3f;
    whole.wholeMaps = true;
    const Shown small{1};
    const Shown near{1, NearMip};
    CHECK(frame(small) == Both);
    CHECK(frame(small) == 0 && maps.IsFrozen(0));
    const uint32 first = place;

    // 늘 변하는 물체가 낡았다고 적어도 그대로 쓴다. 풀리면 동적 층을 다시 그린다.
    pages.MarkStale(place);
    CHECK(frame(small) == 0 && frame(small) == 0);
    CHECK(frame(near) == VirtualShadowTableDrawDynamic && place == first);
    CHECK(frame(small) == 0 && frame(small) == 0 && maps.IsFrozen(0));

    // 한 층만 버려도 둘 다 그린다. 미루지 않는 맵이면 동적 층만 그린다.
    for (uint32 layer = 0; layer < 2; ++layer) {
        whole.touchesStatic = layer != 0;
        CHECK(frame(small, &whole) == Both && maps.IsFrozen(0) && place == first);
        CHECK(frame(small) == 0);
    }

    whole.touchesStatic = false;
    CHECK(frame(near) == 0);
    CHECK(frame(near, &whole) == VirtualShadowTableDrawDynamic);
    CHECK(frame(small) == 0 && frame(small) == 0 && maps.IsFrozen(0));

    // 더 자세한 Polyte가 올라왔을 때도 같다.
    for (uint32 layer = 0; layer < 2; ++layer) {
        pages.MarkLodPending(place, layer != 0, revision);
        CHECK(frame(small) == 0);
        ++revision;
        CHECK(frame(small) == Both && pages.RefinedLayers() == 1 && place == first);
        CHECK(frame(small) == 0);
    }

    // 낡은 채로 미뤄지던 페이지를 두 층 모두 다시 그리면 낡음도 사라진다.
    pages.MarkStale(place);
    whole.touchesStatic = true;
    CHECK(frame(small, &whole) == Both);
    CHECK(frame(near) == 0);
}

namespace {

using virtual_shadow_renderer_bench::Bench;
using virtual_shadow_renderer_bench::PointRow;
using virtual_shadow_renderer_bench::Scene;
using virtual_shadow_renderer_bench::SpotRow;

// 가운데 물체에 닿는 작은 점광원을 둔 장면이다. 나머지 둘은 그 광원에 닿지 않는다.
void PlaceSmallLamp(Bench& bench) noexcept {
    RenderLightDesc& lamp = bench.lights[PointRow];
    lamp.position = Vec3d(1000.0, 0.0, 100.0);
    lamp.attenuationRadius = 150.0;
    // 마지막 mip만 읽을 만큼 멀고, 그림자가 옅어져 사라질 만큼 멀지는 않다.
    bench.views[0].cameraLocation = Vec3d(-600.0, 0.0, 0.0);
    bench.lights[SpotRow].castShadows = false;
}

// 이 광원을 가리키는 무효화의 수다. whole에는 두 층을 통째로 버리는 것의 수를 준다.
uint32 CountInvalidations(const Bench& bench, uint32 light, uint32& whole) noexcept {
    uint32 count = 0;
    whole = 0;
    for (const VirtualShadowInvalidation& entry : bench.Virtual().Invalidations()) {
        if (entry.firstMap == bench.Virtual().Maps()->FirstMap(light)) {
            ++count;
            whole += entry.wholeMaps && entry.touchesStatic ? 1u : 0u;
        }
    }

    return count;
}

} // namespace

// 렌더러: 작은 점광원에 닿는 물체가 움직이면 그 프레임에는 버리지 않고 다음 프레임에 한 번 새로
// 그린다. 닿지 않는 물체는 아무 일도 없다.
TEST(VirtualShadowSmallLights_RendererDefersMovedObjects) {
    SystemAllocator allocator;
    Bench bench(allocator);
    PlaceSmallLamp(bench);
    REQUIRE(bench.surface.ready && bench.Start() && bench.Frame() && bench.Frame());
    REQUIRE(bench.Virtual().Maps() != nullptr && bench.ReadsVirtual(0, PointRow));
    const VirtualShadowMapList& maps = *bench.Virtual().Maps();
    const auto lamp = [&]() noexcept { return bench.Virtual().LightOf(PointRow, 0); };
    REQUIRE(maps.IsFrozen(lamp()));
    const auto stats = [&bench]() noexcept { return bench.Virtual().LightStats(); };
    CHECK(stats().smallLights == 1 && stats().deferredLights == 0);
    const auto move = [&](uint32 row, double y) noexcept {
        RenderInstanceTransform moved;
        moved.id = RenderInstanceId{SlotHandle{row, 1}};
        moved.localToWorld = Mat4d::Translation(Vec3d(1000.0, y, 0.0));
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        return bench.Frame(changes);
    };
    uint32 whole = 0;
    REQUIRE(move(1, 5.0));
    CHECK(!bench.Virtual().Invalidations().IsEmpty());
    CHECK(CountInvalidations(bench, lamp(), whole) == 0 && maps.IsFrozen(lamp()));
    CHECK(stats().smallLights == 1 && stats().deferredLights == 1);
    REQUIRE(bench.Frame());
    CHECK(CountInvalidations(bench, lamp(), whole) == 1 && whole == 1);
    CHECK(stats().deferredLights == 0);
    CHECK(maps.Redraws(lamp()) && !maps.IsFrozen(lamp()));
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Invalidations().IsEmpty() && maps.IsFrozen(lamp()));

    REQUIRE(move(0, -310.0) && maps.IsFrozen(lamp()));
    REQUIRE(bench.Frame());
    CHECK(maps.IsFrozen(lamp()) && !maps.Redraws(lamp()));

    // 상한이 0이면 미룬 채로 둔다.
    bench.settings.virtualShadows.maxSmallLightUpdates = 0;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(move(1, 0.0) && bench.Frame() && bench.Frame());
    CHECK(maps.IsFrozen(lamp()) && CountInvalidations(bench, lamp(), whole) == 0);

    // 그리지 못한 물체는 미루지 않는다. 밀린 것은 여전히 남는다.
    RendererVirtualShadows& shadows = bench.renderer.VirtualShadows();
    Array<uint32> draws(allocator);
    for (uint32 draw = 0; draw < shadows.View(0).draws.Draws().Size(); ++draw) {
        REQUIRE(draws.TryPushBack(draw));
    }

    REQUIRE(shadows.ReportUndrawnMeshes(0, draws.View()));
    REQUIRE(bench.Frame());
    CHECK(CountInvalidations(bench, lamp(), whole) == 1 && whole == 0);
    CHECK(maps.IsFrozen(lamp()));
    bench.settings.virtualShadows.maxSmallLightUpdates = 1;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(maps.Redraws(lamp()));
}

// 렌더러: 늘 변하는 물체 곁의 작은 광원들은 프레임마다 하나씩 돌아가며 새로 그린다.
TEST(VirtualShadowSmallLights_RendererTakesTurnsForDeformingObjects) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.usesWpo = true;
    options.maxWorldPositionOffset = 5.0f;
    Bench bench(allocator, options);
    PlaceSmallLamp(bench);
    // 둘째 물체 곁에 같은 전구를 하나 더 둔다.
    bench.lights[SpotRow] = bench.lights[PointRow];
    bench.lights[SpotRow].position.y = 300.0;
    REQUIRE(bench.surface.ready && bench.Start() && bench.Frame());
    REQUIRE(bench.ReadsVirtual(0, SpotRow) && bench.ReadsVirtual(0, PointRow));
    const VirtualShadowMapList& maps = *bench.Virtual().Maps();
    uint32 last = NoVirtualShadow;
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(bench.Frame());
        const uint32 rows[] = {SpotRow, PointRow};
        uint32 redrawn = NoVirtualShadow;
        for (const uint32 row : rows) {
            const uint32 light = bench.Virtual().LightOf(row, 0);
            CHECK(maps.IsFrozen(light) != maps.Redraws(light));
            if (maps.Redraws(light)) {
                CHECK(redrawn == NoVirtualShadow);
                redrawn = row;
            }
        }

        CHECK(redrawn != NoVirtualShadow && redrawn != last);
        last = redrawn;
    }
}

// 렌더러: 풀이 차서 마지막 mip만 읽게 된 광원의 변화는 미루지 않는다.
TEST(VirtualShadowSmallLights_RendererIgnoresThePoolBias) {
    SystemAllocator allocator;
    Bench bench(allocator);
    PlaceSmallLamp(bench);
    bench.lights[PointRow].attenuationRadius = 300.0;
    REQUIRE(bench.surface.ready && bench.Start() && bench.Frame());
    RendererVirtualShadows& shadows = bench.renderer.VirtualShadows();
    const auto mip = [&]() noexcept {
        return shadows.Maps()
            ->Maps()[shadows.Maps()->FirstMap(shadows.LightOf(PointRow, 0))]
            .firstMip;
    };
    REQUIRE(mip() < VirtualShadowMipCount - 1);
    VirtualShadowPageStats stats;
    stats.frame = 1;
    stats.poolPages = shadows.Settings().maxPages;
    stats.usedPages = stats.poolPages;
    stats.failedRequests = stats.poolPages * 100;
    shadows.ReportPages(Scene, stats);
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(bench.Frame());
        CHECK(shadows.PoolBias() == VirtualShadowMaxPoolBias && mip() == VirtualShadowMipCount - 1);
        CHECK(!shadows.Maps()->IsFrozen(shadows.LightOf(PointRow, 0)));
    }
}

} // namespace virtual_shadow_small_light_tests_file
