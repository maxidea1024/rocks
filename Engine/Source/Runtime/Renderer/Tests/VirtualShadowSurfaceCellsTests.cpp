#include "TerrainDrawBench.h"
#include "VirtualShadowRendererBench.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowSurfaceCells.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 반투명이 읽을 받는 곳 mask의 칸을 켜는 시험이다(Docs/Design/VirtualShadows 10.10절): 상자 안의
// 표면이 읽는 칸을 놓치지 않는가, 필요 없는 칸을 많이 켜지 않는가, 렌더러가 어느 물체의 상자를
// 넣는가.
using namespace rocks;

namespace virtual_shadow_surface_cells_tests_file {

using namespace rocks::render;

namespace {

constexpr uint64 SunKey = 7;
constexpr uint32 MapCells = 1024;

RenderLightDesc TiltedSun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.36, 0.48, 0.8);
    light.tangent = Vec3d(0.8, -0.6, 0.0);
    return light;
}

RenderView RandomView(RandomStream& random) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.cameraLocation =
        Vec3d(random.NextFloatInRange(-9000.0f, 9000.0f),
              random.NextFloatInRange(-9000.0f, 9000.0f), random.NextFloatInRange(0.0f, 500.0f));
    desc.renderSize = IntVec2(320, 180);
    desc.bufferSize = desc.renderSize;
    if (random.NextUInt32Below(3) == 0) {
        desc.projection = ViewProjection::Orthographic;
        desc.orthoWidth = random.NextFloatInRange(300.0f, 4000.0f);
    } else {
        desc.horizontalFov = random.NextFloatInRange(0.5f, 2.0f);
        desc.nearPlane = 10.0;
    }

    return MakeRenderView(desc).Value();
}

bool Holds(Span<const VirtualShadowCellMark> marks, uint32 map, int64 x, int64 y) noexcept {
    for (const VirtualShadowCellMark& mark : marks) {
        if (mark.map == map && x >= mark.firstX && x <= mark.lastX && y >= mark.firstY &&
            y <= mark.lastY) {
            return true;
        }
    }

    return false;
}

// 화면 하나의 방향광 맵이다. 치우침은 렌더러가 정하는 것과 같은 범위의 값이다.
struct SunMaps {
    SunMaps(Allocator& allocator, const RenderView& view, double bias,
            const RenderLightDesc& sun = TiltedSun()) noexcept
        : maps(allocator), screen(VirtualShadowScreenOf(view, settings)) {
        maps.Begin(settings);
        const auto added = maps.AddClipmap(SunKey, 0, 1, sun, view.cameraLocation);
        if (added) {
            maps.SetDetailBias(added.Value(), bias);
            ready = maps.Finish().IsOk();
        }
    }

    VirtualShadowSettings settings = PlainVirtualShadowSettings();
    VirtualShadowMapList maps;
    VirtualShadowScreen screen;
    bool ready = false;
};

} // namespace

// 상자 안의 임의의 점이 읽는 단계의 칸은 켜져 있다. 점은 법선 쪽으로 민 자리에서 읽고, 단계는 밀기
// 전의 거리로 고른다.
TEST(VirtualShadowSurfaceCells_HoldEveryPointOfTheBoxes) {
    SystemAllocator allocator;
    RandomStream random(17);
    uint32 seen = 0;
    uint32 levels = 0;
    uint32 orthographicReads = 0;
    for (uint32 round = 0; round < 150; ++round) {
        const RenderView view = RandomView(random);
        const bool orthographic = view.projection == ViewProjection::Orthographic;
        const double bias = random.NextFloatInRange(orthographic ? -6.0f : 0.0f, 3.0f);
        SunMaps sun(allocator, view, bias);
        REQUIRE(sun.ready);
        VirtualShadowSurfaceBox boxes[6];
        for (VirtualShadowSurfaceBox& box : boxes) {
            const double spread = platform::PlatformMath::Pow(
                2.0, static_cast<double>(random.NextFloatInRange(4.0f, 15.0f)));
            const auto within = [&random](double scale) noexcept {
                return random.NextFloatInRange(-1.0f, 1.0f) * scale;
            };
            box.center =
                view.cameraLocation + Vec3d(within(spread), within(spread), within(spread));
            box.extent = Vec3d(math::Abs(within(spread)), math::Abs(within(spread)),
                               random.NextUInt32Below(3) == 0 ? 0.0 : math::Abs(within(spread)));
        }

        Array<VirtualShadowCellMark> cells(allocator);
        REQUIRE(AppendVirtualShadowSurfaceCells(sun.maps, 0, sun.screen,
                                                Span<const VirtualShadowSurfaceBox>(boxes), cells));
        const Span<const VirtualShadowMap> maps = sun.maps.Maps();
        for (const VirtualShadowSurfaceBox& box : boxes) {
            for (uint32 sample = 0; sample < 40; ++sample) {
                Vec3d point =
                    box.center + Vec3d(box.extent.x * random.NextFloatInRange(-1.0f, 1.0f),
                                       box.extent.y * random.NextFloatInRange(-1.0f, 1.0f),
                                       box.extent.z * random.NextFloatInRange(-1.0f, 1.0f));
                Vec3d normal = Vec3d(random.NextFloatInRange(-1.0f, 1.0f),
                                     random.NextFloatInRange(-1.0f, 1.0f),
                                     random.NextFloatInRange(-1.0f, 1.0f))
                                   .NormalizedOr(Vec3d(0.0, 0.0, 1.0));
                if (sample < 8) {
                    // 맵에서 가장 바깥인 꼭짓점을 바깥으로 민다. 상자의 칸만 켜면 이 점이 빠진다.
                    normal = sample % 2 == 0 ? maps[0].projection.axisX : maps[0].projection.axisY;
                    normal = normal * (sample % 4 < 2 ? 1.0 : -1.0);
                    point = box.center + Vec3d(normal.x < 0.0 ? -box.extent.x : box.extent.x,
                                               normal.y < 0.0 ? -box.extent.y : box.extent.y,
                                               normal.z < 0.0 ? -box.extent.z : box.extent.z);
                }

                const double distance = (point - view.cameraLocation).Length();
                const double range = platform::PlatformMath::Log2(math::Max(distance, 1.0e-9));
                const int32 wanted =
                    orthographic ? math::Max(math::FloorToInt32(bias), math::FloorToInt32(range))
                                 : math::FloorToInt32(range + bias);
                const int32 number =
                    math::Clamp(wanted - maps[0].level, 0, static_cast<int32>(maps[0].stepsLeft));
                const VirtualShadowMap& map = maps[static_cast<usize>(number)];
                if (!CullsByVirtualShadowMask(map)) {
                    continue;
                }

                const double push =
                    math::Max(sun.screen.normalBias * (orthographic ? 1.0 : distance), 0.02);
                const Vec2d texel = VirtualShadowTexelOf(
                    VirtualShadowClipOf(map.projection, point + normal * push));
                CHECK(Holds(cells.View(), static_cast<uint32>(number),
                            math::FloorToInt64(texel.x / 16.0),
                            math::FloorToInt64(texel.y / 16.0)));
                ++seen;
                levels |= 1u << number;
                orthographicReads += orthographic ? 1u : 0u;
            }
        }

        // 표시는 맵 안에 있고, 맵마다 정해진 수를 넘지 않는다.
        uint32 counts[32] = {};
        for (const VirtualShadowCellMark& mark : cells) {
            CHECK(mark.firstX <= mark.lastX && mark.lastX < MapCells);
            CHECK(mark.firstY <= mark.lastY && mark.lastY < MapCells);
            CHECK(CullsByVirtualShadowMask(maps[mark.map]));
            ++counts[mark.map];
        }

        for (const uint32 count : counts) {
            CHECK(count <= 256);
        }
    }

    CHECK(seen > 10000 && orthographicReads > 1000);
    CHECK(math::Max(levels, 0xFFu) == levels);
}

// 작은 상자는 읽는 단계 하나에서 둘레의 칸 몇 개만 켠다. 읽지 않는 화면, 넓은 해, 상자가 없는
// 화면은 아무것도 켜지 않는다.
TEST(VirtualShadowSurfaceCells_StayCloseToSmallBoxes) {
    SystemAllocator allocator;
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1920, 1080);
    desc.bufferSize = desc.renderSize;
    const RenderView view = MakeRenderView(desc).Value();
    SunMaps sun(allocator, view, 0.0);
    REQUIRE(sun.ready);
    // 단계 9(512–1024 cm)의 가운데 거리다. texel은 0.25 cm다.
    const VirtualShadowSurfaceBox box{Vec3d(700.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)};
    const Span<const VirtualShadowSurfaceBox> one(&box, 1);
    Array<VirtualShadowCellMark> cells(allocator);
    REQUIRE(AppendVirtualShadowSurfaceCells(sun.maps, 0, sun.screen, one, cells));
    REQUIRE(!cells.IsEmpty());
    uint32 count = 0;
    for (const VirtualShadowCellMark& mark : cells) {
        CHECK(sun.maps.Maps()[mark.map].level == 9);
        count += (mark.lastX - mark.firstX + 1) * (mark.lastY - mark.firstY + 1);
    }

    CHECK(count <= 25);
    // 앞의 것 뒤에 더하기만 한다. 다른 화면의 맵에는 켜지 않는다.
    const usize before = cells.Size();
    REQUIRE(AppendVirtualShadowSurfaceCells(sun.maps, 1, sun.screen, one, cells));
    REQUIRE(AppendVirtualShadowSurfaceCells(sun.maps, 0, sun.screen, {}, cells));
    CHECK(cells.Size() == before);
    RenderLightDesc wide = TiltedSun();
    wide.sourceRadius = 0.1f;
    SunMaps unmasked(allocator, view, 0.0, wide);
    REQUIRE(unmasked.ready);
    REQUIRE(AppendVirtualShadowSurfaceCells(unmasked.maps, 0, unmasked.screen, one, cells));
    CHECK(cells.Size() == before);

    // 끝없이 큰 상자는 읽을 수 있는 자리(맵 폭의 절반 남짓)를 모두 켠다. 단계마다 표시 몇 개면
    // 된다.
    const VirtualShadowSurfaceBox endless{Vec3d(), Vec3d::Splat(1.0e15)};
    cells.Clear();
    REQUIRE(AppendVirtualShadowSurfaceCells(
        sun.maps, 0, sun.screen, Span<const VirtualShadowSurfaceBox>(&endless, 1), cells));
    uint32 masked = 0;
    for (const VirtualShadowMap& map : sun.maps.Maps()) {
        masked += CullsByVirtualShadowMask(map) ? 1u : 0u;
    }

    uint32 cellCount = 0;
    for (const VirtualShadowCellMark& mark : cells) {
        cellCount += (mark.lastX - mark.firstX + 1) * (mark.lastY - mark.firstY + 1);
    }

    CHECK(masked > 5 && cells.Size() <= masked * 16);
    CHECK(cellCount >= masked * 512 * 512 && cellCount <= masked * 560 * 560);
}

TEST(VirtualShadowSurfaceCells_ReportFailedAllocations) {
    SystemAllocator allocator;
    RandomStream random(3);
    const RenderView view = RandomView(random);
    SunMaps sun(allocator, view, 0.0);
    REQUIRE(sun.ready);
    const VirtualShadowSurfaceBox endless{Vec3d(), Vec3d::Splat(1.0e15)};
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 50 && !finished; ++attempt) {
        test::NFailAllocator failing(allocator);
        Array<VirtualShadowCellMark> cells(failing);
        failing.FailOnAttempt(attempt);
        const auto added = AppendVirtualShadowSurfaceCells(
            sun.maps, 0, sun.screen, Span<const VirtualShadowSurfaceBox>(&endless, 1), cells);
        finished = added.IsOk();
        failures += finished ? 0u : 1u;
        CHECK(finished || added.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished && failures != 0);
}

namespace {

using virtual_shadow_renderer_bench::Bench;

renderer_test::TestMaterialOptions LitTranslucent() noexcept {
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    return options;
}

Span<const VirtualShadowCellMark> CellsOf(const Bench& bench) noexcept {
    return bench.Virtual().ViewCount() == 1 ? bench.Virtual().View(0).cells.View()
                                            : Span<const VirtualShadowCellMark>();
}

} // namespace

// 렌더러는 빛을 받는 반투명의 상자만 넣는다.
TEST(VirtualShadowSurfaceCells_RendererAddsLitTranslucency) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions unlit = LitTranslucent();
    unlit.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
    renderer_test::TestMaterialOptions opaque = LitTranslucent();
    opaque.blendMode = BlendMode::Opaque;
    const renderer_test::TestMaterialOptions choices[] = {LitTranslucent(), unlit, opaque};
    for (usize choice = 0; choice < 3; ++choice) {
        Bench bench(allocator, choices[choice]);
        REQUIRE(bench.surface.ready && bench.Start());
        REQUIRE(bench.Virtual().ViewCount() == 1);
        CHECK(CellsOf(bench).IsEmpty() == (choice != 0));
        if (choice == 0) {
            // 다음 프레임에도 쌓이지 않는다.
            const usize before = CellsOf(bench).Size();
            REQUIRE(bench.Frame());
            CHECK(CellsOf(bench).Size() == before);
        }
    }

    // 주 화면에 그리지 않는 물체는 읽지 않는다.
    Bench hidden(allocator, LitTranslucent());
    for (uint32& flags : hidden.flags) {
        flags = RenderInstanceNoMainPass;
    }

    REQUIRE(hidden.surface.ready && hidden.Start());
    CHECK(CellsOf(hidden).IsEmpty());
}

// 최대 변위가 없는 WPO는 상자 밖에도 표면을 둘 수 있다. 읽을 수 있는 자리를 모두 켠다.
TEST(VirtualShadowSurfaceCells_UnboundedOffsetsReachEverywhere) {
    SystemAllocator allocator;
    const auto countOf = [&allocator](float maxOffset) noexcept -> uint32 {
        renderer_test::TestMaterialOptions options = LitTranslucent();
        options.usesWpo = true;
        options.maxWorldPositionOffset = maxOffset;
        Bench bench(allocator, options);
        if (!bench.surface.ready || !bench.Start()) {
            return 0;
        }

        uint32 count = 0;
        for (const VirtualShadowCellMark& mark : CellsOf(bench)) {
            count += (mark.lastX - mark.firstX + 1) * (mark.lastY - mark.firstY + 1);
        }

        return count;
    };
    const uint32 bounded = countOf(10.0f);
    const uint32 unbounded = countOf(0.0f);
    CHECK(bounded != 0 && unbounded >= 5u * 512 * 512 && bounded * 4 < unbounded);
}

// 지형의 반투명 머티리얼도 넣는다. 지형은 메시의 행이 아니라 따로 있는 표에서 온다.
TEST(VirtualShadowSurfaceCells_TerrainCounts) {
    SystemAllocator allocator;
    for (uint32 lit = 0; lit < 2; ++lit) {
        renderer_test::TestMaterialOptions options = LitTranslucent();
        options.shadingModels = lit != 0 ? options.shadingModels : 1u;
        Bench bench(allocator, options);
        for (uint32& flags : bench.flags) {
            flags = RenderInstanceNoMainPass;
        }

        RenderTerrainAdd terrain{terrain_draw_bench::Terrain(0),
                                 terrain_draw_bench::TerrainAt(1000.0)};
        terrain.desc.materials =
            Span<const RenderMaterialId>(&virtual_shadow_renderer_bench::Surface, 1);
        SceneChangeList changes;
        changes.terrainAdds = Span<const RenderTerrainAdd>(&terrain, 1);
        REQUIRE(bench.surface.ready && bench.Start(changes));
        CHECK(CellsOf(bench).IsEmpty() == (lit == 0));
    }
}

} // namespace virtual_shadow_surface_cells_tests_file
