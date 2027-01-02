#include "VirtualShadowRendererBench.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 바뀐 상자가 버릴 페이지를 고르는 시험이다(Docs/Design/VirtualShadows 9.3절·9.4절). 페이지를
// 실제로 버리는 규칙은 CPU 기준 구현으로 보고, GPU가 기준 구현과 같은지는 Sandbox의 자기 시험이
// 본다.
using namespace rocks;

namespace virtual_shadow_invalidation_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

constexpr uint64 SunKey = 100;
constexpr uint32 SunSlot = 3;
constexpr bool BothWays[] = {true, false};

RenderLightDesc Sun(bool hasMask) noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.6, -0.8);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    // 해가 크면 화소 하나가 읽는 곳이 넓어 받는 곳 mask를 쓰지 않는다.
    light.sourceRadius = hasMask ? 0.0f : 1.0f;
    return light;
}

RenderLightDesc Lamp(const Vec3d& position) noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Point;
    light.position = position;
    light.attenuationRadius = 800.0;
    return light;
}

// 점광원 둘과 해 하나의 맵이다. 해는 화면 칸 SunSlot이 읽는다.
struct Lights {
    explicit Lights(Allocator& allocator, bool hasMask = true, int32 firstLevel = 8,
                    int32 lastLevel = 16) noexcept
        : maps(allocator), entries(allocator) {
        VirtualShadowSettings settings = PlainVirtualShadowSettings();
        settings.firstClipmapLevel = firstLevel;
        settings.lastClipmapLevel = lastLevel;
        maps.Begin(settings);
        ready = maps.AddLocalLight(1, Lamp(Vec3d(0.0, 0.0, 0.0)), 0.0, 10.0).IsOk() &&
                maps.AddLocalLight(2, Lamp(Vec3d(900.0, 0.0, 0.0)), 2.0, 10.0).IsOk() &&
                maps.AddClipmap(SunKey, 0, 1, Sun(hasMask), Vec3d(100.0, 200.0, 0.0)).IsOk() &&
                maps.Finish().IsOk();
        for (uint32 light = 0; ready && light < 3; ++light) {
            ready = entries
                        .TryPushBack({maps.FirstMap(light), maps.MapCount(light),
                                      light == 2 ? SunSlot : NoVirtualShadowViewSlot})
                        .IsOk();
        }
    }

    VirtualShadowMapList maps;
    Array<VirtualShadowInvalidationLight> entries;
    bool ready = false;
};

VirtualShadowChange RandomChange(RandomStream& random) noexcept {
    VirtualShadowChange change;
    change.center = Vec3d(random.NextFloatInRange(-3000.0f, 3000.0f),
                          random.NextFloatInRange(-3000.0f, 3000.0f),
                          random.NextFloatInRange(-3000.0f, 3000.0f));
    change.extent =
        Vec3(random.NextFloatInRange(0.0f, 300.0f), random.NextFloatInRange(0.0f, 300.0f),
             random.NextFloatInRange(0.0f, 300.0f));
    change.views = random.NextUInt32Below(16);
    change.localLights = random.NextBool();
    change.touchesStatic = random.NextBool();
    change.unbounded = random.NextUInt32Below(20) == 0;
    return change;
}

VirtualShadowPageMark One(uint32 map, uint32 mip, uint32 x, uint32 y, bool detail) noexcept {
    return {map, mip, detail, x, y, x, y};
}

const VirtualShadowPageReference::Page* FindPage(const VirtualShadowPageReference& pages,
                                                 uint32 map, uint32 mip, uint32 x,
                                                 uint32 y) noexcept {
    for (const VirtualShadowPageReference::Page& page : pages.Pages()) {
        if (page.used && page.map == map && page.mip == mip && page.x == x && page.y == y) {
            return &page;
        }
    }

    return nullptr;
}

} // namespace

// 상자와 광원의 짝은 광원마다, 맵마다 하나씩 견준 답과 같다. 정적 층에 닿는 것이 앞에 온다.
TEST(VirtualShadowInvalidation_MatchesAFullSearch) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Lights lights(allocator);
    REQUIRE(lights.ready);
    RandomStream random(31);
    Array<VirtualShadowChange> changes(allocator);
    for (uint32 count = 0; count < 2000; ++count) {
        REQUIRE(changes.TryPushBack(RandomChange(random)));
    }

    Array<VirtualShadowInvalidation> expected(allocator);
    for (const bool touchesStatic : BothWays) {
        for (const VirtualShadowInvalidationLight& light : lights.entries) {
            for (const VirtualShadowChange& change : changes) {
                const bool applies = light.viewSlot == NoVirtualShadowViewSlot
                                         ? change.localLights
                                         : (change.views & 1u << SunSlot) != 0;
                if (change.touchesStatic != touchesStatic || !applies) {
                    continue;
                }

                uint32 wanted = 0;
                for (uint32 number = 0; number < light.mapCount; ++number) {
                    const Span<const VirtualShadowMap> map =
                        lights.maps.Maps().Slice(light.firstMap + number, 1);
                    const double radius =
                        Vec3d(change.extent.x, change.extent.y, change.extent.z).Length();
                    const bool touches = change.unbounded ||
                                         VirtualShadowMapsTouching(map, change.center, radius) != 0;
                    // mask로 거르는 맵에서 화소가 읽는 동적 층은 늘 다시 그린다. 마지막 단계는
                    // 거르지 않는다.
                    const bool isKept =
                        map[0].mask == VirtualShadowNone || touchesStatic || map[0].stepsLeft == 0;
                    wanted |= touches && isKept ? 1u << number : 0u;
                }

                if (wanted != 0) {
                    REQUIRE(expected.TryPushBack({change.center, change.extent, light.firstMap,
                                                  wanted, touchesStatic, change.unbounded}));
                }
            }
        }
    }

    Array<VirtualShadowInvalidation> found(allocator);
    Array<uint32> deferred(allocator);
    REQUIRE(AppendVirtualShadowInvalidations(lights.maps.Maps(), lights.entries.View(),
                                             changes.View(), scheduler, found, deferred));
    REQUIRE(found.Size() == expected.Size() && found.Size() > 1000);
    uint32 wrong = 0;
    for (usize index = 0; index < found.Size(); ++index) {
        wrong += found[index] == expected[index] ? 0u : 1u;
    }

    CHECK(wrong == 0);
    // 바뀐 것이 없으면 더하지 않는다.
    REQUIRE(AppendVirtualShadowInvalidations(lights.maps.Maps(), lights.entries.View(), {},
                                             scheduler, found, deferred));
    CHECK(found.Size() == expected.Size() && deferred.IsEmpty());
}

// 동적 층만 닿는 상자는 mask를 쓰는 해에서 거친 페이지가 있는 단계에만 간다. mask가 없으면 모두다.
TEST(VirtualShadowInvalidation_MovingBoxesSkipMaskedLevels) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    VirtualShadowChange change;
    change.localLights = false;
    change.unbounded = true;
    for (const bool hasMask : BothWays) {
        Lights lights(allocator, hasMask);
        REQUIRE(lights.ready);
        const Span<const VirtualShadowMap> maps = lights.maps.Maps();
        REQUIRE((maps[lights.entries[2].firstMap].mask != VirtualShadowNone) == hasMask);
        for (const bool touchesStatic : BothWays) {
            change.touchesStatic = touchesStatic;
            Array<VirtualShadowInvalidation> found(allocator);
            Array<uint32> deferred(allocator);
            REQUIRE(AppendVirtualShadowInvalidations(maps, lights.entries.View(),
                                                     Span<const VirtualShadowChange>(&change, 1),
                                                     scheduler, found, deferred));
            REQUIRE(found.Size() == 1);
            // 단계 8–16의 아홉 맵 가운데 거친 페이지는 15와 16에 있다.
            CHECK(found[0].maps == (hasMask && !touchesStatic ? 0x180u : 0x1ffu));
            CHECK(found[0].wholeMaps && found[0].touchesStatic == touchesStatic);
        }
    }
}

// 상자가 너무 많으면 광원마다 맵 전체를 버린다. 동적 층만 닿는 것이 많으면 정적 층은 그대로 둔다.
TEST(VirtualShadowInvalidation_OverflowInvalidatesWholeMaps) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Lights lights(allocator);
    REQUIRE(lights.ready);
    Array<VirtualShadowChange> changes(allocator);
    VirtualShadowChange change;
    change.center = Vec3d(400.0, 0.0, 0.0);
    change.extent = Vec3(10.0f, 10.0f, 10.0f);
    change.views = 0;
    // 상자마다 점광원 둘에 닿는다.
    for (uint32 count = 0; count < VirtualShadowMaxInvalidations / 2; ++count) {
        change.touchesStatic = count < 5;
        REQUIRE(changes.TryPushBack(change));
    }

    Array<uint32> deferred(allocator);
    const auto collect = [&](Array<VirtualShadowInvalidation>& out) noexcept {
        out.Clear();
        return AppendVirtualShadowInvalidations(lights.maps.Maps(), lights.entries.View(),
                                                changes.View(), scheduler, out, deferred);
    };
    Array<VirtualShadowInvalidation> found(allocator);
    REQUIRE(collect(found));
    CHECK(found.Size() == VirtualShadowMaxInvalidations);
    CHECK(found[9].touchesStatic && !found[10].touchesStatic && !found[10].wholeMaps);

    // 하나만 더 있어도 동적 층은 맵 전체를 버린다. 정적 층에 닿는 열은 그대로다.
    REQUIRE(changes.TryPushBack(change));
    REQUIRE(collect(found));
    REQUIRE(found.Size() == 10 + 3);
    for (usize index = 0; index < found.Size(); ++index) {
        CHECK(found[index].touchesStatic == (index < 10) &&
              found[index].wholeMaps == (index >= 10));
    }

    CHECK(found[10].maps == 0x3fu && found[11].maps == 0x3fu && found[12].maps == 0x180u);

    // 정적 층에 닿는 것이 넘치면 두 층을 모두 버린다. 앞에 있던 것은 남는다.
    for (VirtualShadowChange& each : changes) {
        each.touchesStatic = true;
    }

    REQUIRE(AppendVirtualShadowInvalidations(lights.maps.Maps(), lights.entries.View(),
                                             changes.View(), scheduler, found, deferred));
    REQUIRE(found.Size() == 13 + 3 && deferred.IsEmpty());
    for (usize index = 13; index < found.Size(); ++index) {
        CHECK(found[index].touchesStatic && found[index].wholeMaps);
    }

    CHECK(found[13].maps == 0x3fu && found[15].maps == 0x1ffu);
}

TEST(VirtualShadowInvalidation_SurvivesFailedAllocations) {
    SystemAllocator system;
    WorkerScheduler scheduler(system);
    Lights lights(system);
    REQUIRE(lights.ready);
    RandomStream random(5);
    VirtualShadowChange changes[8];
    for (VirtualShadowChange& change : changes) {
        change = RandomChange(random);
        change.localLights = true;
        change.unbounded = true;
    }

    for (uint64 attempt = 1;; ++attempt) {
        test::NFailAllocator failing(system);
        failing.FailOnAttempt(attempt);
        Array<VirtualShadowInvalidation> found(failing);
        Array<uint32> deferred(failing);
        const auto added = AppendVirtualShadowInvalidations(
            lights.maps.Maps(), lights.entries.View(), changes, scheduler, found, deferred);
        if (failing.Attempts() < attempt) {
            CHECK(added && attempt > 3);
            break;
        }

        CHECK(!added && added.Error() == ErrorCode::OutOfMemory);
    }
}

// 상자 안의 점이 떨어지는 페이지는 모두 버려진다. 넓히는 양도 두 texel을 넘지 않는다.
TEST(VirtualShadowInvalidatedPages_CoverEveryPointOfTheBox) {
    SystemAllocator allocator;
    Lights lights(allocator);
    REQUIRE(lights.ready);
    RandomStream random(77);
    const Vec3d camera(100.0, 200.0, 0.0);
    uint32 missed = 0;
    uint32 inside = 0;
    uint32 hidden = 0;
    for (uint32 count = 0; count < 4000; ++count) {
        const uint32 number =
            random.NextUInt32Below(static_cast<uint32>(lights.maps.Maps().Size()));
        const VirtualShadowMap& map = lights.maps.Maps()[number];
        const VirtualShadowChange change = RandomChange(random);
        VirtualShadowInvalidation box;
        box.center = change.center * 0.3;
        box.extent = change.extent;
        const uint32 mip =
            map.clipmap
                ? 0
                : map.firstMip + random.NextUInt32Below(VirtualShadowMipCount - map.firstMip);
        const VirtualShadowInvalidatedPages pages =
            VirtualShadowInvalidatedPagesOf(map, mip, box, camera);
        hidden += pages.any ? 0u : 1u;
        for (uint32 sample = 0; sample < 20; ++sample) {
            const Vec3d point =
                box.center + Vec3d(box.extent.x * random.NextFloatInRange(-1.0f, 1.0f),
                                   box.extent.y * random.NextFloatInRange(-1.0f, 1.0f),
                                   box.extent.z * random.NextFloatInRange(-1.0f, 1.0f));
            const auto clip = VirtualShadowClipOf(map.projection, point);
            if (clip.w <= 0.0 || (!map.clipmap && clip.w < map.projection.nearZ) ||
                (map.clipmap && clip.z < 0.0)) {
                continue;
            }

            const Vec2d texel = VirtualShadowTexelOf(clip);
            if (texel.x < 0.0 || texel.y < 0.0 || texel.x >= VirtualShadowMapTexels ||
                texel.y >= VirtualShadowMapTexels) {
                continue;
            }

            ++inside;
            const uint32 x = static_cast<uint32>(texel.x) / VirtualShadowPageTexels >> mip;
            const uint32 y = static_cast<uint32>(texel.y) / VirtualShadowPageTexels >> mip;
            missed += pages.any && x >= pages.firstX && x <= pages.lastX && y >= pages.firstY &&
                              y <= pages.lastY
                          ? 0u
                          : 1u;
        }
    }

    CHECK(missed == 0);
    CHECK(inside > 10000 && hidden > 100);

    // 맵 한가운데의 아주 작은 상자는 네 페이지만 덮는다. 맵 전체를 버리라면 모두다.
    const VirtualShadowMap& sun = lights.maps.Maps()[lights.entries[2].firstMap];
    VirtualShadowInvalidation small;
    small.center = sun.projection.origin;
    const VirtualShadowInvalidatedPages middle =
        VirtualShadowInvalidatedPagesOf(sun, 0, small, camera);
    CHECK(middle == (VirtualShadowInvalidatedPages{true, 63, 63, 64, 64}));
    small.wholeMaps = true;
    CHECK(VirtualShadowInvalidatedPagesOf(sun, 0, small, camera) ==
          (VirtualShadowInvalidatedPages{true, 0, 0, 127, 127}));
}

// 정적 층에 닿으면 두 층을, 아니면 동적 층만 다시 그린다. 닿지 않은 페이지는 그대로다.
TEST(VirtualShadowPages_InvalidationRedrawsTheTouchedPages) {
    SystemAllocator allocator;
    VirtualShadowPageReference pages(allocator, VirtualShadowMinPages);
    VirtualShadowRunCounter runs;
    VirtualShadowMapList maps(allocator);
    // 점광원의 첫 면(−X)이다. 물체는 가운데 네 페이지에 있다. 마지막 mip은 거친 페이지다.
    const uint32 last = VirtualShadowMipCount - 1;
    uint32 frame = 0;
    const auto run = [&](Span<const VirtualShadowInvalidation> boxes, bool requests) noexcept {
        maps.Begin({});
        if (!maps.AddLocalLight(1, Lamp(Vec3d()), 0.0, 10.0) || !maps.Finish()) {
            return false;
        }

        const VirtualShadowPageMark marks[] = {One(0, 0, 64, 64, true), One(0, 0, 5, 5, true),
                                               One(0, last, 0, 0, false)};
        runs.BeginFrame(1, 1000);
        return pages
            .Run({&maps, 0,
                  requests ? Span<const VirtualShadowPageMark>(marks)
                           : Span<const VirtualShadowPageMark>{},
                  runs.Next(), ++frame, boxes})
            .IsOk();
    };
    const auto draws = [&](uint32 mip, uint32 x, uint32 y) noexcept {
        const VirtualShadowMap& map = maps.Maps()[0];
        const uint32 cell = map.table + VirtualShadowMipOffset(map.firstMip, mip) +
                            y * (VirtualShadowMapPages >> mip) + x;
        return pages.Table()[cell] & (VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic);
    };
    constexpr uint32 Both = VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic;
    REQUIRE(run({}, true));
    CHECK(draws(0, 64, 64) == Both && draws(0, 5, 5) == Both && draws(last, 0, 0) == Both);
    REQUIRE(run({}, true));
    CHECK(draws(0, 64, 64) == 0 && draws(0, 5, 5) == 0 && draws(last, 0, 0) == 0);

    VirtualShadowInvalidation box;
    box.center = Vec3d(-100.0, 0.0, 0.0);
    box.extent = Vec3(1.0f, 1.0f, 1.0f);
    box.maps = 1;
    const Span<const VirtualShadowInvalidation> boxes(&box, 1);
    REQUIRE(run(boxes, true));
    // 거친 페이지는 동적 층만 바뀌면 그대로 쓴다.
    CHECK(draws(0, 64, 64) == VirtualShadowTableDrawDynamic && draws(0, 5, 5) == 0 &&
          draws(last, 0, 0) == 0);
    box.touchesStatic = true;
    REQUIRE(run(boxes, true));
    CHECK(draws(0, 64, 64) == Both && draws(0, 5, 5) == 0 && draws(last, 0, 0) == Both);
    REQUIRE(run({}, true));
    CHECK(draws(0, 64, 64) == 0);

    // 요청되지 않은 프레임에 버린 페이지는 다시 요청될 때 그린다.
    REQUIRE(run(boxes, false));
    REQUIRE(run({}, true));
    CHECK(draws(0, 64, 64) == Both && draws(0, 5, 5) == 0);
}

// 변하는 물체가 덮어도 거친 페이지는 낡은 채로 쓰고, 화소가 읽는 페이지는 바로 다시 그린다. 낡은
// 거친 페이지를 화소가 읽게 되면 그때 다시 그린다.
TEST(VirtualShadowPages_StaleCoarsePagesStay) {
    SystemAllocator allocator;
    VirtualShadowPageReference pages(allocator, VirtualShadowMinPages);
    VirtualShadowRunCounter runs;
    VirtualShadowMapList maps(allocator);
    constexpr uint32 LevelCount = 8;
    constexpr uint32 FrameCount = 13;
    uint32 redrawn[LevelCount] = {};
    uint32 detailed = 0;
    for (uint32 frame = 0; frame < FrameCount; ++frame) {
        VirtualShadowSettings settings = PlainVirtualShadowSettings();
        settings.firstClipmapLevel = 15;
        settings.lastClipmapLevel = 22;
        maps.Begin(settings);
        // mask를 쓰지 않아야 화소가 읽는 페이지의 동적 층도 남는다.
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(false), Vec3d()) && maps.Finish());
        REQUIRE(maps.Maps().Size() == LevelCount);
        const bool readsCoarse = frame == FrameCount - 1;
        VirtualShadowPageMark marks[LevelCount + 1];
        for (uint32 level = 0; level < LevelCount; ++level) {
            marks[level] = One(level, 0, 64, 64, readsCoarse);
        }

        marks[LevelCount] = One(6, 0, 30, 30, true);
        runs.BeginFrame(1, 1000);
        REQUIRE(pages.Run({&maps, 0, marks, runs.Next(), frame}));
        for (uint32 level = 0; frame != 0 && level < LevelCount; ++level) {
            const auto* page = FindPage(pages, level, 0, 64, 64);
            REQUIRE(page != nullptr);
            CHECK(page->dynamicValid && page->dynamicStale == !readsCoarse);
            redrawn[level] += page->dynamicStale ? 0u : 1u;
        }

        const auto* detail = FindPage(pages, 6, 0, 30, 30);
        REQUIRE(detail != nullptr);
        detailed += detail->dynamicStale ? 0u : 1u;
        // 이번 프레임의 물체가 모두를 덮었다.
        for (uint32 number = 0; number < pages.Pages().Size(); ++number) {
            if (pages.Pages()[number].used) {
                pages.MarkStale(number);
            }
        }
    }

    for (const uint32 count : redrawn) {
        CHECK(count == 1);
    }

    CHECK(detailed == FrameCount);
}

// 화면들이 함께 쓰는 지역 광원의 페이지는 프레임의 첫 실행만 다시 그린다.
TEST(VirtualShadowPages_SharedStalePagesAreRedrawnOnce) {
    SystemAllocator allocator;
    VirtualShadowPageReference pages(allocator, VirtualShadowMinPages);
    VirtualShadowRunCounter runs;
    VirtualShadowMapList maps(allocator);
    for (uint32 frame = 0; frame < 3; ++frame) {
        maps.Begin({});
        REQUIRE(maps.AddLocalLight(1, Lamp(Vec3d()), 0.0, 10.0) && maps.Finish());
        const VirtualShadowPageMark mark = One(0, 0, 64, 64, true);
        runs.BeginFrame(2, 1000);
        for (uint32 view = 0; view < 2; ++view) {
            REQUIRE(pages.Run(
                {&maps, view, Span<const VirtualShadowPageMark>(&mark, 1), runs.Next(), frame}));
            const auto* page = FindPage(pages, 0, 0, 64, 64);
            REQUIRE(page != nullptr);
            CHECK(page->dynamicStale == (view != 0));
            const VirtualShadowMap& map = maps.Maps()[0];
            const uint32 cell = map.table + VirtualShadowMipOffset(map.firstMip, 0) +
                                64 * VirtualShadowMapPages + 64;
            CHECK(((pages.Table()[cell] & VirtualShadowTableDrawDynamic) != 0) == (view == 0));
            // 첫 화면의 그리기가 다시 낡았다고 적는다.
            for (uint32 number = 0; number < pages.Pages().Size(); ++number) {
                if (pages.Pages()[number].used) {
                    pages.MarkStale(number);
                }
            }
        }
    }
}

// 먼저 도는 화면이 지역 광원의 낡은 페이지를 거친 페이지로만 쓰면, 그것을 화소로 읽는 뒤의 화면이
// 같은 프레임에 다시 그린다.
TEST(VirtualShadowPages_TheReadingViewRedrawsSharedStalePages) {
    SystemAllocator allocator;
    VirtualShadowPageReference pages(allocator, VirtualShadowMinPages);
    VirtualShadowRunCounter runs;
    VirtualShadowMapList maps(allocator);
    const uint32 last = VirtualShadowMipCount - 1;
    uint32 redrawn = 0;
    for (uint32 frame = 1; frame < 6; ++frame) {
        maps.Begin({});
        REQUIRE(maps.AddLocalLight(1, Lamp(Vec3d()), 0.0, 10.0) && maps.Finish());
        runs.BeginFrame(2, 1000);
        for (uint32 view = 0; view < 2; ++view) {
            const VirtualShadowPageMark mark = One(0, last, 0, 0, view != 0);
            REQUIRE(pages.Run(
                {&maps, view, Span<const VirtualShadowPageMark>(&mark, 1), runs.Next(), frame}));
            const auto* page = FindPage(pages, 0, last, 0, 0);
            REQUIRE(page != nullptr);
            redrawn += frame > 1 && !page->dynamicStale ? 1u : 0u;
            CHECK(frame == 1 || page->dynamicStale == (view == 0));
        }

        for (uint32 number = 0; number < pages.Pages().Size(); ++number) {
            if (pages.Pages()[number].used) {
                pages.MarkStale(number);
            }
        }
    }

    CHECK(redrawn == 4);
}

// 렌더러는 움직인 물체의 상자를 닿는 광원마다 넘기고, 가만있는 프레임에는 넘기지 않는다.
TEST(VirtualShadowInvalidation_RendererPassesMovedInstances) {
    using namespace virtual_shadow_renderer_bench;
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    REQUIRE(bench.surface.ready && bench.Start());
    // 물체가 자리를 잡고 정적 층으로 옮겨 갈 때까지 지난다.
    for (uint32 frame = 0; frame < VirtualShadowStillUpdates + 4; ++frame) {
        REQUIRE(bench.Frame());
    }

    CHECK(bench.Virtual().Invalidations().IsEmpty());
    RenderInstanceTransform moved;
    moved.id = RenderInstanceId{SlotHandle{1, 1}};
    moved.localToWorld = Mat4d::Translation(Vec3d(1000.0, 60.0, 0.0));
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Frame(changes));
    const Span<const VirtualShadowInvalidation> found = bench.Virtual().Invalidations();
    const VirtualShadowMapList* maps = bench.Virtual().Maps();
    REQUIRE(maps != nullptr && !found.IsEmpty());
    bool covered[LightCount + 1] = {};
    for (const VirtualShadowInvalidation& entry : found) {
        CHECK(entry.maps != 0);
        for (uint32 view = 0; view < 2; ++view) {
            const uint32 sun = bench.Virtual().LightOf(SunRow, view);
            covered[view] = covered[view] || entry.firstMap == maps->FirstMap(sun);
        }

        covered[2] =
            covered[2] || entry.firstMap == maps->FirstMap(bench.Virtual().LightOf(SpotRow, 0));
        covered[3] =
            covered[3] || entry.firstMap == maps->FirstMap(bench.Virtual().LightOf(PointRow, 0));
    }

    CHECK(covered[0] && covered[1] && covered[2] && covered[3]);
    bench.settings.virtualShadows.enabled = false;
    bench.renderer.SetSystemSettings(bench.settings);
    REQUIRE(bench.Frame());
    CHECK(bench.Virtual().Invalidations().IsEmpty());
}

} // namespace virtual_shadow_invalidation_tests_file
