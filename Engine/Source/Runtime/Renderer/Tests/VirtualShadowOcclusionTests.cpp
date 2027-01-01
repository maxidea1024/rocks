#include "VirtualShadowTestSettings.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowHzbReference.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowOcclusionReference.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <TestSupport/Test.h>

// 막는 물체 가림의 규칙(Docs/Design/VirtualShadows 11장)의 시험이다. CPU 기준 구현들로 페이지의
// 상태가 맞는지, 가림을 켠 그림이 끈 것과 texel마다 같은지 본다. GPU가 기준 구현과 같은지는
// Sandbox의 자기 시험이 본다.
using namespace rocks;

namespace virtual_shadow_occlusion_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

using Page = VirtualShadowPageReference::Page;

constexpr uint32 PageTexelCount = VirtualShadowPageTexels * VirtualShadowPageTexels;

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.6, -0.8);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    return light;
}

RenderLightDesc Spot(const Vec3d& position) noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Spot;
    light.position = position;
    light.direction = Vec3d(0.6, 0.0, 0.8);
    light.tangent = Vec3d(0.0, 1.0, 0.0);
    light.attenuationRadius = 2000.0;
    light.cosOuterCone = 0.76f;
    light.invCosConeDifference = 1.0f;
    return light;
}

uint32 CellOf(const VirtualShadowMap& map, uint32 mip, uint32 x, uint32 y) noexcept {
    return map.table + VirtualShadowMipOffset(map.firstMip, mip) +
           y * (VirtualShadowMapPages >> mip) + x;
}

// 표의 칸이 가리키는 풀의 페이지 번호다.
uint32 PageOf(uint32 entry, uint32 poolPages) noexcept {
    return ((entry >> VirtualShadowTablePageYShift) & VirtualShadowTablePageMask) *
               VirtualShadowPoolRowPages(poolPages) +
           ((entry >> VirtualShadowTablePageXShift) & VirtualShadowTablePageMask);
}

uint32 HzbBits(const Page& page) noexcept {
    return (page.hzbReady ? VirtualShadowHzbReady : 0u) |
           (page.hzbPrevious ? VirtualShadowHzbPrevious : 0u) |
           (page.hzbChanged ? VirtualShadowHzbChanged : 0u);
}

// ---- 상태 ----

// 광원 하나의 페이지 하나를 프레임마다 요청한다.
struct StateBench {
    static constexpr uint32 PoolPages = 64;
    static constexpr VirtualShadowPageMark Mark{0, 4, true, 2, 3, 2, 3};

    StateBench() noexcept : maps(allocator), pages(allocator, PoolPages), built(allocator) {
    }

    // 실행 하나다. 요청한 페이지의 번호를 준다.
    uint32 Run(bool redrawAll = false, bool resetHzb = false, bool requests = true,
               uint32 maxPageAge = 1000) noexcept {
        ++frame;
        maps.Begin(PlainVirtualShadowSettings());
        if (!maps.AddLocalLight(1, Spot(lamp), 0.0, 10.0) || !maps.Finish()) {
            return NumericLimits<uint32>::Max();
        }

        runs.BeginFrame(1, maxPageAge);
        VirtualShadowPageRun run{&maps, 0,
                                 Span<const VirtualShadowPageMark>(&Mark, requests ? 1 : 0),
                                 runs.Next(), frame};
        run.redrawAll = redrawAll;
        run.resetHzb = resetHzb;
        if (!pages.Run(run)) {
            return NumericLimits<uint32>::Max();
        }

        return PageOf(pages.Table()[CellOf(maps.Maps()[0], Mark.mip, Mark.firstX, Mark.firstY)],
                      PoolPages);
    }

    // 고른 페이지의 수를 준다.
    usize Build(bool last) noexcept {
        built.Clear();
        return pages.BuildHzbPages(maps.Maps(), last, built) ? built.Size()
                                                             : NumericLimits<usize>::Max();
    }

    uint32 Bits(uint32 page) const noexcept {
        return HzbBits(pages.Pages()[page]);
    }

    SystemAllocator allocator;
    VirtualShadowMapList maps;
    VirtualShadowPageReference pages;
    VirtualShadowRunCounter runs;
    Array<VirtualShadowPageReference::HzbPage> built;
    Vec3d lamp{10.0, 20.0, 300.0};
    uint32 frame = 0;
};

TEST(VirtualShadowOcclusion_PageStates) {
    constexpr uint32 Ready = VirtualShadowHzbReady;
    constexpr uint32 Previous = VirtualShadowHzbPrevious;
    constexpr uint32 Changed = VirtualShadowHzbChanged;
    StateBench bench;
    const uint32 page = bench.Run();
    REQUIRE(page < StateBench::PoolPages);
    // 새 페이지는 아무것도 믿지 않는다. 그린 것이 없으면 만들지도 않는다.
    CHECK(bench.Bits(page) == 0 && bench.Build(false) == 0 && bench.Bits(page) == 0);
    bench.pages.MarkPolyteDrawn(page, true, true);
    CHECK(bench.Bits(page) == Changed);
    REQUIRE(bench.Build(false) == 1);
    CHECK(bench.built[0].page == page && bench.built[0].staticLayer && bench.Bits(page) == Ready);

    // 유효한 페이지는 그대로다. 원본이 아닌 층의 Polyte와 보통 메시는 HZB를 바꾸지 않는다.
    REQUIRE(bench.Run() == page);
    bench.pages.MarkPolyteDrawn(page, false, true);
    bench.pages.MarkDrawn(page, true);
    CHECK(bench.Bits(page) == Ready && bench.Build(true) == 0 && bench.Bits(page) == Ready);

    // 다시 그리는 페이지는 지난 것을 짐작에만 쓴다. 두 단계가 모두 그리면 두 번 만든다.
    REQUIRE(bench.Run(true) == page);
    CHECK(bench.Bits(page) == Previous);
    bench.pages.MarkPolyteDrawn(page, true, true);
    CHECK(bench.Bits(page) == (Previous | Changed) && bench.Build(false) == 1);
    CHECK(bench.Bits(page) == Ready);
    bench.pages.MarkPolyteDrawn(page, true, true);
    CHECK(bench.Bits(page) == (Ready | Changed) && bench.Build(true) == 1);
    CHECK(bench.Bits(page) == Ready);

    // 뒤 단계만 그렸다.
    REQUIRE(bench.Run(true) == page);
    CHECK(bench.Build(false) == 0 && bench.Bits(page) == Previous);
    bench.pages.MarkPolyteDrawn(page, true, true);
    CHECK(bench.Build(true) == 1 && bench.Bits(page) == Ready);

    // 다시 그릴 Polyte가 없으면 마지막 고르기가 지난 것을 버린다.
    REQUIRE(bench.Run(true) == page);
    CHECK(bench.Build(false) == 0 && bench.Bits(page) == Previous);
    CHECK(bench.Build(true) == 0 && bench.Bits(page) == 0);
    REQUIRE(bench.Run(true) == page);
    CHECK(bench.Bits(page) == 0);

    // 만들지 못한 채 다시 지운 페이지에는 지난 것이 없다.
    bench.pages.MarkPolyteDrawn(page, true, true);
    REQUIRE(bench.Run(true) == page);
    CHECK(bench.Bits(page) == 0);

    // 성긴 Polyte가 그려져 있던 층의 것은 짐작에도 쓰지 않는다. 다른 층의 표시는 상관없다.
    const auto redrawPending = [&](bool staticLayer) noexcept {
        bench.pages.MarkPolyteDrawn(page, true, true);
        const bool ready = bench.Build(true) == 1 && bench.Bits(page) == Ready;
        bench.pages.MarkLodPending(page, staticLayer, 1);
        return ready && bench.Run(true) == page ? bench.Bits(page) : NumericLimits<uint32>::Max();
    };
    CHECK(redrawPending(true) == 0);
    CHECK(redrawPending(false) == Previous);

    // 텍스처를 새로 만들면 유효한 페이지의 것도 믿지 않는다.
    bench.pages.MarkPolyteDrawn(page, true, true);
    REQUIRE(bench.Build(true) == 1 && bench.Run(false, true) == page);
    CHECK(bench.Bits(page) == 0 && bench.pages.Pages()[page].staticValid);

    // 놓았다가 다시 준 페이지에 지난 주인의 것이 남지 않는다.
    bench.pages.MarkPolyteDrawn(page, true, true);
    REQUIRE(bench.Build(true) == 1 && bench.Bits(page) == Ready);
    for (uint32 count = 0; count < 3; ++count) {
        (void)bench.Run(false, false, false, 1);
    }

    CHECK(!bench.pages.Pages()[page].used && bench.Bits(page) == 0);
    const uint32 again = bench.Run();
    REQUIRE(again < StateBench::PoolPages);
    CHECK(bench.Bits(again) == 0);
}

// 정적 층을 쓰지 않는 맵은 동적 층으로 만든다.
TEST(VirtualShadowOcclusion_MovingLightsUseTheDynamicLayer) {
    StateBench bench;
    uint32 page = 0;
    for (uint32 count = 0; count <= VirtualShadowUncachedChanges + 1; ++count) {
        bench.lamp.x += 5.0;
        page = bench.Run();
        REQUIRE(page < StateBench::PoolPages);
    }

    REQUIRE(!bench.maps.Maps()[0].usesStaticLayer);
    CHECK(bench.Bits(page) == 0);
    bench.pages.MarkPolyteDrawn(page, false, false);
    REQUIRE(bench.Build(true) == 1);
    CHECK(bench.built[0].page == page && !bench.built[0].staticLayer &&
          bench.Bits(page) == VirtualShadowHzbReady);
}

// 앞 화면이 거친 페이지로 그린 것을 뒤 화면이 화소로 요청하면 같은 프레임에 두 번 지운다.
TEST(VirtualShadowOcclusion_TwoViewsClearAPageTwice) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 64);
    VirtualShadowRunCounter runs;
    Array<VirtualShadowPageReference::HzbPage> built(allocator);
    maps.Begin(PlainVirtualShadowSettings());
    REQUIRE(maps.AddLocalLight(1, Spot(Vec3d()), 0.0, 10.0));
    REQUIRE(maps.Finish());
    runs.BeginFrame(2, 1000);
    VirtualShadowPageMark mark{0, 7, false, 0, 0, 0, 0};
    const Span<const VirtualShadowPageMark> marks(&mark, 1);
    REQUIRE(pages.Run({&maps, 0, marks, runs.Next(), 1}));
    const uint32 page = PageOf(pages.Table()[CellOf(maps.Maps()[0], 7, 0, 0)], 64);
    pages.MarkPolyteDrawn(page, true, true);
    REQUIRE(pages.BuildHzbPages(maps.Maps(), true, built));
    CHECK(built.Size() == 1 && HzbBits(pages.Pages()[page]) == VirtualShadowHzbReady);
    mark.detail = true;
    REQUIRE(pages.Run({&maps, 1, marks, runs.Next(), 1}));
    CHECK(PageOf(pages.Table()[CellOf(maps.Maps()[0], 7, 0, 0)], 64) == page);
    CHECK(HzbBits(pages.Pages()[page]) == VirtualShadowHzbPrevious);
    pages.MarkPolyteDrawn(page, true, true);
    REQUIRE(pages.BuildHzbPages(maps.Maps(), true, built));
    CHECK(built.Size() == 2 && HzbBits(pages.Pages()[page]) == VirtualShadowHzbReady);
}

// ---- HZB ----

TEST(VirtualShadowOcclusion_HzbKeepsTheFurthestDepth) {
    SystemAllocator allocator;
    VirtualShadowHzbReference hzb(allocator);
    Array<float> depths(allocator);
    REQUIRE(hzb.Resize(3) && depths.TryResize(PageTexelCount));
    for (float& depth : depths) {
        depth = 0.75f;
    }

    // texel 하나만 멀다. 그것을 덮는 칸만 먼 깊이를 갖는다.
    depths[37 * VirtualShadowPageTexels + 101] = 0.25f;
    hzb.Build(1, depths.View());
    for (uint32 mip = 0; mip < VirtualShadowHzbMips; ++mip) {
        const uint32 side = VirtualShadowHzbPageTexels >> mip;
        uint32 wrong = 0;
        for (uint32 y = 0; y < side; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                const bool far = x == 101u >> (mip + 1) && y == 37u >> (mip + 1);
                wrong += hzb.At(1, mip, x, y) != (far ? 0.25f : 0.75f) ? 1u : 0u;
                wrong += hzb.At(0, mip, x, y) != 0.0f || hzb.At(2, mip, x, y) != 0.0f ? 1u : 0u;
            }
        }

        CHECK(wrong == 0);
    }
}

// 이번에 그리지 않는 페이지는 답에 끼지 않는다. 그 페이지에는 어차피 그려지는 것이 없다.
TEST(VirtualShadowOcclusion_IgnoresPagesThatAreNotDrawn) {
    constexpr uint32 PoolPages = 64;
    constexpr uint32 FirstX = 2;
    constexpr uint32 LastX = 4;
    constexpr uint32 Row = 3;
    constexpr uint32 Mip = 3;
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, PoolPages);
    VirtualShadowHzbReference hzb(allocator);
    VirtualShadowRunCounter runs;
    Array<VirtualShadowPageReference::HzbPage> built(allocator);
    Array<float> depths(allocator);
    Array<uint32> table(allocator);
    maps.Begin(PlainVirtualShadowSettings());
    REQUIRE(maps.AddLocalLight(1, Spot(Vec3d()), 0.0, 10.0));
    REQUIRE(maps.Finish());
    runs.BeginFrame(1, 1000);
    const VirtualShadowPageMark mark{0, Mip, true, FirstX, Row, LastX, Row};
    REQUIRE(pages.Run({&maps, 0, Span<const VirtualShadowPageMark>(&mark, 1), runs.Next(), 1}));
    REQUIRE(hzb.Resize(PoolPages) && depths.TryResize(PageTexelCount));
    for (float& depth : depths) {
        depth = 0.5f;
    }

    const VirtualShadowMap& map = maps.Maps()[0];
    for (const uint32 entry : pages.Table()) {
        REQUIRE(table.TryPushBack(entry));
    }

    // 가운데 페이지에는 HZB가 없다.
    for (uint32 x = FirstX; x <= LastX; x += 2) {
        const uint32 page = PageOf(table[CellOf(map, Mip, x, Row)], PoolPages);
        pages.MarkPolyteDrawn(page, true, true);
        hzb.Build(page, depths.View());
    }

    REQUIRE(pages.BuildHzbPages(maps.Maps(), true, built) && built.Size() == 2);
    VirtualShadowOcclusionInputs inputs;
    inputs.maps = maps.Maps();
    inputs.table = table.View();
    inputs.flags = pages.Flags();
    inputs.pages = pages.Pages();
    inputs.hzb = &hzb;
    VirtualShadowOcclusionBox box;
    box.mip = Mip;
    box.low[0] = FirstX * double{VirtualShadowPageTexels} + 20.0;
    box.high[0] = LastX * double{VirtualShadowPageTexels} + 90.0;
    box.low[1] = Row * double{VirtualShadowPageTexels} + 30.0;
    box.high[1] = box.low[1] + 40.0;
    box.depth = 0.25;
    box.toStatic = true;
    box.afterHzb = true;
    CHECK(FindVirtualShadowOcclusion(inputs, box) == VirtualShadowOcclusion::Visible);
    // 정적 층은 두고 동적 층만 다시 그리는 페이지다.
    table[CellOf(map, Mip, FirstX + 1, Row)] &= ~VirtualShadowTableDrawStatic;
    CHECK(FindVirtualShadowOcclusion(inputs, box) == VirtualShadowOcclusion::Hidden);
    box.toStatic = false;
    CHECK(FindVirtualShadowOcclusion(inputs, box) == VirtualShadowOcclusion::Visible);
    // 막는 것과 같은 깊이이거나 앞이면 보인다.
    box.toStatic = true;
    box.depth = 0.5;
    CHECK(FindVirtualShadowOcclusion(inputs, box) == VirtualShadowOcclusion::Visible);
}

// ---- 그림이 같다 ----

// 맵의 축에 맞춘, 빛에 수직인 직사각형이다. 가려지는 경우가 많고 정확한 답을 손으로 구할 수 있다.
struct Plate {
    Vec3d center;
    // 맵의 가로세로 축으로 잰 반폭(cm)이다.
    double half[2] = {};
    bool isStatic = true;
    bool polyte = true;
    bool alive = true;
};

struct Counts {
    uint32 hiddenPolyte = 0;
    uint32 hiddenMeshes = 0;
    // 미룬 것과, 그 가운데 뒤에서 그린 것이다.
    uint32 deferred = 0;
    uint32 deferredDrawn = 0;
    uint32 drawn = 0;
    uint32 wrongTexels = 0;
    uint32 comparedPages = 0;
};

// 한 쪽의 풀과 페이지 관리다.
struct Side {
    Side(Allocator& allocator, uint32 poolPages) noexcept
        : pages(allocator, poolPages), hzb(allocator), depths(allocator), built(allocator) {
    }

    float* Layer(uint32 page, bool staticLayer) noexcept {
        return depths.Data() + (usize{page} * 2 + (staticLayer ? 1 : 0)) * PageTexelCount;
    }

    VirtualShadowPageReference pages;
    VirtualShadowHzbReference hzb;
    Array<float> depths;
    Array<VirtualShadowPageReference::HzbPage> built;
};

// 광원 하나와 판들의 장면이다. 가림을 켠 쪽과 끈 쪽을 함께 그린다.
class PlateScene {
public:
    static constexpr uint32 PoolPages = 96;

    PlateScene(Allocator& allocator, bool sun) noexcept
        : sun_(sun), maps_(allocator), culled_(allocator, PoolPages), full_(allocator, PoolPages),
          plates(allocator), changes_(allocator), deferred_(allocator) {
        opened = culled_.depths.TryResize(usize{PoolPages} * 2 * PageTexelCount) &&
                 full_.depths.TryResize(usize{PoolPages} * 2 * PageTexelCount) &&
                 culled_.hzb.Resize(PoolPages);
    }

    // 맵의 축으로 잰 자리에 판의 가운데를 놓는다. along은 광원(방향광은 맵의 가운데)에서 빛을 따라
    // 잰 거리다.
    Vec3d At(double x, double y, double along) const noexcept {
        const VirtualShadowProjection& projection = maps_.Maps()[0].projection;
        return anchor + projection.axisX * x + projection.axisY * y + projection.axisZ * along;
    }

    // 판이 바뀌었다고 적는다. 바뀌기 전과 뒤에 부른다.
    bool Touch(const Plate& plate) noexcept {
        const VirtualShadowProjection& projection = maps_.Maps()[0].projection;
        const Vec3d x = projection.axisX * plate.half[0];
        const Vec3d y = projection.axisY * plate.half[1];
        VirtualShadowInvalidation change;
        change.center = plate.center;
        change.extent = Vec3(static_cast<float>(math::Abs(x.x) + math::Abs(y.x) + 0.01),
                             static_cast<float>(math::Abs(x.y) + math::Abs(y.y) + 0.01),
                             static_cast<float>(math::Abs(x.z) + math::Abs(y.z) + 0.01));
        change.maps = (1u << maps_.Maps().Size()) - 1;
        change.touchesStatic = plate.isStatic;
        return changes_.TryPushBack(change).IsOk();
    }

    bool BuildMaps() noexcept {
        VirtualShadowSettings settings = PlainVirtualShadowSettings();
        settings.firstClipmapLevel = 8;
        settings.lastClipmapLevel = 10;
        maps_.Begin(settings);
        const bool added = sun_ ? maps_.AddClipmap(1, 0, 1, Sun(), camera).IsOk()
                                : maps_.AddLocalLight(1, Spot(lamp), 0.0, 10.0).IsOk();
        const bool done = added && maps_.Finish().IsOk();
        if (done && !anchored_) {
            anchor = maps_.Maps()[0].projection.origin;
            anchored_ = true;
        }

        return done;
    }

    // 프레임 하나를 두 쪽 모두 그리고 견준다. BuildMaps 뒤에 부른다.
    bool Draw(Span<const VirtualShadowPageMark> marks, Counts& counts) noexcept {
        ++frame_;
        runs_.BeginFrame(1, 1000);
        VirtualShadowPageRun run{&maps_, 0, marks, runs_.Next(), frame_};
        run.invalidations = changes_.View();
        run.camera = camera;
        const bool ran = culled_.pages.Run(run).IsOk() && full_.pages.Run(run).IsOk();
        changes_.Clear();
        if (!ran) {
            return false;
        }

        Clear(culled_);
        Clear(full_);
        for (const Plate& plate : plates) {
            Raster(full_, plate, marks, nullptr, false);
        }

        if (!DrawCulled(marks, counts)) {
            return false;
        }

        Merge(culled_);
        Merge(full_);
        Compare(marks, counts);
        return true;
    }

    Vec3d camera;
    Vec3d lamp;
    Vec3d anchor;
    bool opened = false;

private:
    bool sun_;
    bool anchored_ = false;
    VirtualShadowMapList maps_;
    VirtualShadowRunCounter runs_;
    Side culled_;
    Side full_;
    uint32 frame_ = 0;

public:
    Array<Plate> plates;

private:
    // 가림이 답한 것이다.
    struct Item {
        usize plate = 0;
        VirtualShadowPageMark mark;
    };

    // 래스터의 식으로 구한 판이다: 카메라에서 잰 float 위치에서 원점을 뺀다.
    struct Drawn {
        float low[2] = {};
        float high[2] = {};
        // 왼쪽 위의 깊이와, 오른쪽과 아래로 가며 달라지는 양이다.
        float depth = 0.0f;
        float across = 0.0f;
        float down = 0.0f;
    };

    static Vec3 ToFloat(const Vec3d& value) noexcept {
        return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                    static_cast<float>(value.z));
    }

    Drawn Project(const VirtualShadowMap& map, uint32 mip, const Plate& plate) const noexcept {
        const VirtualShadowProjection& projection = map.projection;
        const Vec3 origin = ToFloat(projection.origin - camera);
        const Vec3 axes[3] = {ToFloat(projection.axisX), ToFloat(projection.axisY),
                              ToFloat(projection.axisZ)};
        const float texels = static_cast<float>(VirtualShadowMapTexels >> mip);
        float place[3][3] = {};
        const double signs[3][2] = {{-1.0, 1.0}, {1.0, 1.0}, {-1.0, -1.0}};
        for (uint32 corner = 0; corner < 3; ++corner) {
            const Vec3d world = plate.center +
                                projection.axisX * (plate.half[0] * signs[corner][0]) +
                                projection.axisY * (plate.half[1] * signs[corner][1]);
            const Vec3 local = ToFloat(world - camera) - origin;
            const float x = Dot(local, axes[0]);
            const float y = Dot(local, axes[1]);
            const float z = Dot(local, axes[2]);
            const float w = projection.orthographic ? 1.0f : z;
            const float scale = static_cast<float>(projection.scale);
            place[corner][0] = (x * scale / w * 0.5f + 0.5f) * texels;
            place[corner][1] = (0.5f - y * scale / w * 0.5f) * texels;
            place[corner][2] = projection.orthographic
                                   ? 0.5f - z / static_cast<float>(projection.depthRange) * 0.5f
                                   : static_cast<float>(projection.nearZ) / z;
        }

        Drawn out;
        out.low[0] = place[0][0];
        out.low[1] = place[0][1];
        out.high[0] = place[1][0];
        out.high[1] = place[2][1];
        out.depth = place[0][2];
        out.across = (place[1][2] - place[0][2]) / math::Max(out.high[0] - out.low[0], 1.0e-3f);
        out.down = (place[2][2] - place[0][2]) / math::Max(out.high[1] - out.low[1], 1.0e-3f);
        return out;
    }

    // culling의 식으로 구한 상자다: double에서 원점을 빼고 투영한다.
    VirtualShadowOcclusionBox BoxOf(const Plate& plate, const VirtualShadowPageMark& mark,
                                    bool toStatic, bool afterHzb) const noexcept {
        const VirtualShadowMap& map = maps_.Maps()[mark.map];
        const VirtualShadowProjection& projection = map.projection;
        VirtualShadowOcclusionBox box;
        box.map = mark.map;
        box.mip = mark.mip;
        box.toStatic = toStatic;
        box.afterHzb = afterHzb;
        for (uint32 corner = 0; corner < 4; ++corner) {
            const Vec3d world =
                plate.center +
                projection.axisX * ((corner & 1) != 0 ? plate.half[0] : -plate.half[0]) +
                projection.axisY * ((corner & 2) != 0 ? plate.half[1] : -plate.half[1]);
            const Vec4d clip = VirtualShadowClipOf(projection, world);
            const Vec2d texel = VirtualShadowTexelOf(clip);
            const double place[2] = {texel.x / (1u << mark.mip), texel.y / (1u << mark.mip)};
            for (uint32 axis = 0; axis < 2; ++axis) {
                box.low[axis] = corner == 0 ? place[axis] : math::Min(box.low[axis], place[axis]);
                box.high[axis] = corner == 0 ? place[axis] : math::Max(box.high[axis], place[axis]);
            }

            box.depth = math::Max(box.depth, clip.z / clip.w);
        }

        return box;
    }

    void Clear(Side& side) noexcept {
        for (const VirtualShadowPageReference::InitPage& init : side.pages.InitPages()) {
            float* const fixed = side.Layer(init.page, true);
            float* const moving = side.Layer(init.page, false);
            for (uint32 texel = 0; texel < PageTexelCount; ++texel) {
                fixed[texel] = init.mode == VirtualShadowInitBoth ? 0.0f : fixed[texel];
                moving[texel] = init.mode == VirtualShadowInitCopyStatic ? fixed[texel] : 0.0f;
            }
        }
    }

    void Merge(Side& side) noexcept {
        for (const VirtualShadowPageReference::InitPage& init : side.pages.InitPages()) {
            if (init.mode != VirtualShadowInitBoth || side.pages.Pages()[init.page].staticClean) {
                continue;
            }

            const float* const fixed = side.Layer(init.page, true);
            float* const moving = side.Layer(init.page, false);
            for (uint32 texel = 0; texel < PageTexelCount; ++texel) {
                moving[texel] = math::Max(moving[texel], fixed[texel]);
            }
        }
    }

    // 판을 marks의 mip마다 그린다. item이 있으면 그 mip만 그린다.
    void Raster(Side& side, const Plate& plate, Span<const VirtualShadowPageMark> marks,
                const Item* item, bool polyte) noexcept {
        if (!plate.alive) {
            return;
        }

        for (const VirtualShadowPageMark& mark : marks) {
            if (item != nullptr && !(item->mark == mark)) {
                continue;
            }

            const VirtualShadowMap& map = maps_.Maps()[mark.map];
            const bool toStatic = plate.isStatic && map.usesStaticLayer;
            const uint32 draws =
                toStatic ? VirtualShadowTableDrawStatic : VirtualShadowTableDrawDynamic;
            const VirtualShadowOcclusionBox box = BoxOf(plate, mark, toStatic, false);
            const Drawn drawn = Project(map, mark.mip, plate);
            for (uint32 y = mark.firstY; y <= mark.lastY; ++y) {
                for (uint32 x = mark.firstX; x <= mark.lastX; ++x) {
                    const uint32 entry = side.pages.Table()[CellOf(map, mark.mip, x, y)];
                    const double left = x * double{VirtualShadowPageTexels};
                    const double top = y * double{VirtualShadowPageTexels};
                    if ((entry & draws) == 0 || box.high[0] < left ||
                        box.low[0] >= left + VirtualShadowPageTexels || box.high[1] < top ||
                        box.low[1] >= top + VirtualShadowPageTexels) {
                        continue;
                    }

                    const uint32 page = PageOf(entry, PoolPages);
                    RasterPage(side.Layer(page, toStatic), x, y, drawn);
                    if (polyte) {
                        side.pages.MarkPolyteDrawn(page, toStatic, map.usesStaticLayer);
                    } else {
                        side.pages.MarkDrawn(page, toStatic);
                    }
                }
            }
        }
    }

    static void RasterPage(float* layer, uint32 pageX, uint32 pageY, const Drawn& drawn) noexcept {
        const auto first = [](float edge, uint32 page) noexcept {
            const float texel = edge - static_cast<float>(page * VirtualShadowPageTexels) - 0.5f;
            return static_cast<int32>(math::CeilToInt32(
                math::Clamp(texel, 0.0f, static_cast<float>(VirtualShadowPageTexels))));
        };
        const int32 left = first(drawn.low[0], pageX);
        const int32 right = first(drawn.high[0], pageX);
        const int32 top = first(drawn.low[1], pageY);
        const int32 bottom = first(drawn.high[1], pageY);
        for (int32 y = top; y < bottom; ++y) {
            for (int32 x = left; x < right; ++x) {
                const float centerX = static_cast<float>(pageX * VirtualShadowPageTexels) +
                                      static_cast<float>(x) + 0.5f;
                const float centerY = static_cast<float>(pageY * VirtualShadowPageTexels) +
                                      static_cast<float>(y) + 0.5f;
                const float depth = drawn.depth + drawn.across * (centerX - drawn.low[0]) +
                                    drawn.down * (centerY - drawn.low[1]);
                float& texel =
                    layer[static_cast<usize>(y) * VirtualShadowPageTexels + static_cast<usize>(x)];
                texel = math::Max(texel, depth);
            }
        }
    }

    VirtualShadowOcclusion Ask(const Plate& plate, const VirtualShadowPageMark& mark,
                               bool afterHzb) const noexcept {
        const VirtualShadowPageReference& pages = culled_.pages;
        VirtualShadowOcclusionInputs inputs;
        inputs.maps = maps_.Maps();
        inputs.table = pages.Table();
        inputs.flags = pages.Flags();
        inputs.pages = pages.Pages();
        inputs.hzb = &culled_.hzb;
        inputs.camera = camera;
        const bool toStatic = plate.isStatic && maps_.Maps()[mark.map].usesStaticLayer;
        return FindVirtualShadowOcclusion(inputs, BoxOf(plate, mark, toStatic, afterHzb));
    }

    bool BuildHzb(bool last) noexcept {
        culled_.built.Clear();
        if (!culled_.pages.BuildHzbPages(maps_.Maps(), last, culled_.built)) {
            return false;
        }

        for (const VirtualShadowPageReference::HzbPage& page : culled_.built) {
            culled_.hzb.Build(
                page.page,
                Span<const float>(culled_.Layer(page.page, page.staticLayer), PageTexelCount));
        }

        return true;
    }

    // 상자가 그릴 페이지에 닿는가다. 닿지 않는 것은 가림이 세지 않는다.
    bool Reaches(const Plate& plate, const VirtualShadowPageMark& mark) const noexcept {
        const VirtualShadowMap& map = maps_.Maps()[mark.map];
        const bool toStatic = plate.isStatic && map.usesStaticLayer;
        const uint32 draws =
            toStatic ? VirtualShadowTableDrawStatic : VirtualShadowTableDrawDynamic;
        const VirtualShadowOcclusionBox box = BoxOf(plate, mark, toStatic, false);
        for (uint32 y = mark.firstY; y <= mark.lastY; ++y) {
            for (uint32 x = mark.firstX; x <= mark.lastX; ++x) {
                const double left = x * double{VirtualShadowPageTexels};
                const double top = y * double{VirtualShadowPageTexels};
                if ((culled_.pages.Table()[CellOf(map, mark.mip, x, y)] & draws) != 0 &&
                    box.high[0] >= left && box.low[0] < left + VirtualShadowPageTexels &&
                    box.high[1] >= top && box.low[1] < top + VirtualShadowPageTexels) {
                    return true;
                }
            }
        }

        return false;
    }

    // 11.4절의 차례다.
    bool DrawCulled(Span<const VirtualShadowPageMark> marks, Counts& counts) noexcept {
        deferred_.Clear();
        for (usize number = 0; number < plates.Size(); ++number) {
            const Plate& plate = plates[number];
            for (const VirtualShadowPageMark& mark : marks) {
                if (!plate.alive || !plate.polyte || !Reaches(plate, mark)) {
                    continue;
                }

                const Item item{number, mark};
                const VirtualShadowOcclusion answer = Ask(plate, mark, false);
                if (answer == VirtualShadowOcclusion::Visible) {
                    Raster(culled_, plate, marks, &item, true);
                    ++counts.drawn;
                } else if (answer == VirtualShadowOcclusion::Hidden) {
                    ++counts.hiddenPolyte;
                } else if (!deferred_.TryPushBack(item)) {
                    return false;
                }
            }
        }

        if (!BuildHzb(false)) {
            return false;
        }

        for (const Item& item : deferred_) {
            const VirtualShadowOcclusion answer = Ask(plates[item.plate], item.mark, true);
            ++counts.deferred;
            CHECK(answer != VirtualShadowOcclusion::Deferred);
            if (answer == VirtualShadowOcclusion::Visible) {
                Raster(culled_, plates[item.plate], marks, &item, true);
                ++counts.deferredDrawn;
            }
        }

        if (!BuildHzb(true)) {
            return false;
        }

        for (usize number = 0; number < plates.Size(); ++number) {
            const Plate& plate = plates[number];
            for (const VirtualShadowPageMark& mark : marks) {
                if (!plate.alive || plate.polyte || !Reaches(plate, mark)) {
                    continue;
                }

                if (Ask(plate, mark, true) == VirtualShadowOcclusion::Visible) {
                    const Item item{number, mark};
                    Raster(culled_, plate, marks, &item, false);
                    ++counts.drawn;
                } else {
                    ++counts.hiddenMeshes;
                }
            }
        }

        return true;
    }

    void Compare(Span<const VirtualShadowPageMark> marks, Counts& counts) noexcept {
        constexpr uint32 Place = VirtualShadowTableHere | (1u << 20u) - 1u;
        for (const VirtualShadowPageMark& mark : marks) {
            const VirtualShadowMap& map = maps_.Maps()[mark.map];
            for (uint32 y = mark.firstY; y <= mark.lastY; ++y) {
                for (uint32 x = mark.firstX; x <= mark.lastX; ++x) {
                    const uint32 cell = CellOf(map, mark.mip, x, y);
                    const uint32 left = culled_.pages.Table()[cell];
                    const uint32 right = full_.pages.Table()[cell];
                    CHECK((left & Place) == (right & Place));
                    if ((left & VirtualShadowTableHere) == 0) {
                        continue;
                    }

                    ++counts.comparedPages;
                    const float* const one = culled_.Layer(PageOf(left, PoolPages), false);
                    const float* const two = full_.Layer(PageOf(right, PoolPages), false);
                    for (uint32 texel = 0; texel < PageTexelCount; ++texel) {
                        counts.wrongTexels += one[texel] != two[texel] ? 1u : 0u;
                    }
                }
            }
        }
    }

    Array<VirtualShadowInvalidation> changes_;
    Array<Item> deferred_;
};

// 판들을 옮기고 지우고 더하고 카메라를 옮기며 여러 프레임을 그린다.
Counts RunPlates(bool sun, uint32 seed) noexcept {
    // 텍스처의 자리가 커서 힙에 둔다.
    SystemAllocator allocator;
    Counts counts;
    auto made = UniquePtr<PlateScene>::TryMake(allocator, allocator, sun);
    CHECK(made.IsOk() && made.Value()->opened);
    if (!made || !made.Value()->opened) {
        return counts;
    }

    PlateScene& scene = *made.Value();
    RandomStream random(seed);
    scene.lamp = Vec3d(400.0, -300.0, 900.0);
    // 방향광의 단계 셋은 256, 512, 1024 cm 둘레다. 지역 광원의 mip 4는 원뿔을 여덟 칸으로 나눈다.
    const VirtualShadowPageMark sunMarks[] = {
        {0, 0, true, 61, 61, 66, 65}, {1, 0, true, 62, 62, 65, 65}, {2, 0, false, 62, 62, 65, 65}};
    const VirtualShadowPageMark lampMarks[] = {{0, 4, true, 1, 1, 6, 5}, {0, 5, true, 0, 0, 3, 3}};
    const Span<const VirtualShadowPageMark> marks =
        sun ? Span<const VirtualShadowPageMark>(sunMarks)
            : Span<const VirtualShadowPageMark>(lampMarks);
    // 단계 8의 texel 하나는 1/8 cm이고 페이지 하나는 16 cm다.
    const double reach = sun ? 60.0 : 300.0;
    const auto place = [&](Plate& plate, bool big) noexcept {
        const double along = sun ? random.NextFloatInRange(-200.0f, 200.0f)
                                 : random.NextFloatInRange(300.0f, 900.0f);
        const double size = (big ? 0.5 : 0.08) * reach;
        plate.half[0] = size * random.NextFloatInRange(0.3f, 1.0f);
        plate.half[1] = size * random.NextFloatInRange(0.3f, 1.0f);
        plate.center = scene.At((random.NextFloat01() * 2.0 - 1.0) * reach,
                                (random.NextFloat01() * 2.0 - 1.0) * reach,
                                big ? along - (sun ? 200.0 : 200.0) : along);
    };
    constexpr uint32 PlateCount = 70;
    constexpr uint32 BigCount = 6;
    constexpr uint32 FrameCount = 40;
    CHECK(scene.BuildMaps());
    for (uint32 number = 0; number < PlateCount; ++number) {
        Plate plate;
        place(plate, number < BigCount);
        // 막는 것은 하나를 빼고 정적 Polyte다.
        plate.isStatic = number < BigCount - 1 || random.NextUInt32Below(3) != 0;
        plate.polyte = number < BigCount || random.NextUInt32Below(3) != 0;
        CHECK(scene.plates.TryPushBack(plate).IsOk());
    }

    for (uint32 frame = 0; frame < FrameCount; ++frame) {
        // 막는 것을 가끔 지우거나 되살리고, 움직이는 것은 매 프레임 옮긴다. 셋에 하나는 쉰다.
        for (uint32 number = 0; frame != 0 && number < PlateCount; ++number) {
            Plate& plate = scene.plates[number];
            const bool turns = number < BigCount && random.NextUInt32Below(8) == 0;
            const bool moves = plate.isStatic ? random.NextUInt32Below(60) == 0
                                              : frame % 3 != 0 && random.NextUInt32Below(2) == 0;
            if (!turns && !moves) {
                continue;
            }

            CHECK(!plate.alive || scene.Touch(plate));
            plate.alive = turns ? !plate.alive : plate.alive;
            if (moves) {
                place(plate, number < BigCount);
            }

            CHECK(!plate.alive || scene.Touch(plate));
        }

        // 단계의 원점은 페이지 몇 개만큼씩 옮겨진다.
        scene.camera = scene.camera + Vec3d(frame % 5 == 4 ? 7.0 : 0.3, 0.2, 0.0);
        CHECK(scene.BuildMaps() && scene.Draw(marks, counts));
    }

    return counts;
}

TEST(VirtualShadowOcclusion_SunImageIsTheSame) {
    const Counts counts = RunPlates(true, 11);
    CHECK(counts.wrongTexels == 0 && counts.comparedPages > 1500);
    CHECK(counts.hiddenPolyte > 100 && counts.hiddenMeshes > 100);
    CHECK(counts.deferred > 50 && counts.deferredDrawn > 5 && counts.drawn > 500);
}

TEST(VirtualShadowOcclusion_SpotImageIsTheSame) {
    const Counts counts = RunPlates(false, 23);
    CHECK(counts.wrongTexels == 0 && counts.comparedPages > 1500);
    // 정적 층은 바뀐 곳만 다시 그리므로 유효한 HZB로 거르는 것은 움직이는 판뿐이다.
    CHECK(counts.hiddenPolyte > 40 && counts.hiddenMeshes > 30);
    CHECK(counts.deferred > 50 && counts.deferredDrawn > 5 && counts.drawn > 300);
}

// 광원이 카메라에서 100 m, 막는 판이 광원에서 1 m다. 카메라에서 잰 float로 그린 자리는 상자와
// 어긋난다. 막는 판과 같은 면의 판과, 막는 판의 가장자리에 맞닿은 판이 빠지지 않아야 한다.
TEST(VirtualShadowOcclusion_FarLampsKeepCoplanarPlates) {
    SystemAllocator allocator;
    auto made = UniquePtr<PlateScene>::TryMake(allocator, allocator, false);
    REQUIRE(made.IsOk() && made.Value()->opened);
    PlateScene& scene = *made.Value();
    RandomStream random(77);
    const VirtualShadowPageMark marks[] = {{0, 4, true, 1, 1, 6, 6}};
    Counts counts;
    for (uint32 round = 0; round < 12; ++round) {
        scene.lamp = Vec3d(6000.0 + round * 13.37, 8000.0 - round * 7.11, 21.3);
        scene.anchor = scene.lamp;
        REQUIRE(scene.BuildMaps());
        scene.plates.Clear();
        Plate wall;
        wall.half[0] = 30.0;
        wall.half[1] = 22.0;
        wall.center = scene.At(0.0, 0.0, 100.0 + round * 0.317);
        REQUIRE(scene.plates.TryPushBack(wall));
        for (uint32 number = 0; number < 60; ++number) {
            Plate plate;
            plate.half[0] = 0.3 + random.NextFloat01() * 4.0;
            plate.half[1] = 0.3 + random.NextFloat01() * 4.0;
            plate.polyte = number % 2 == 0;
            const double free[2] = {(random.NextFloat01() - 0.5) * 50.0,
                                    (random.NextFloat01() - 0.5) * 36.0};
            // 셋 가운데 하나씩: 같은 면, 뒤에서 가장자리에 맞닿음, 확실히 뒤.
            const uint32 kind = number % 3;
            const double along = 100.0 + round * 0.317 + (kind == 0 ? 0.0 : kind == 1 ? 0.5 : 3.0);
            const double grown = along / (100.0 + round * 0.317);
            plate.center = scene.At(kind == 1 ? wall.half[0] * grown + plate.half[0] : free[0],
                                    free[1], along);
            REQUIRE(scene.plates.TryPushBack(plate));
        }

        // 광원의 자리가 바뀌면 페이지를 모두 새로 받는다. 같은 자리에서 한 번 더 그려 지난 HZB도
        // 쓴다.
        for (uint32 repeat = 0; repeat < 2; ++repeat) {
            for (const Plate& plate : scene.plates) {
                REQUIRE(scene.Touch(plate));
            }

            REQUIRE(scene.BuildMaps() &&
                    scene.Draw(Span<const VirtualShadowPageMark>(marks), counts));
        }
    }

    CHECK(counts.wrongTexels == 0 && counts.comparedPages > 800);
    CHECK(counts.hiddenPolyte + counts.hiddenMeshes + counts.deferred > 200);
}

// 광원이 카메라에서 몇 km 떨어져 래스터의 자리가 texel 몇 개씩 어긋난다. 막는 판의 가장자리 바로
// 안쪽까지 뻗은 판은 그 밖의 texel을 칠할 수 있으므로, 읽는 사각형의 여유가 없으면 빠진다.
TEST(VirtualShadowOcclusion_DistantLampsKeepPlatesAtTheEdge) {
    SystemAllocator allocator;
    auto made = UniquePtr<PlateScene>::TryMake(allocator, allocator, false);
    REQUIRE(made.IsOk() && made.Value()->opened);
    PlateScene& scene = *made.Value();
    RandomStream random(131);
    // 맵의 가운데 페이지들이다. 가장 자세한 mip이라야 어긋남이 texel보다 크다.
    const VirtualShadowPageMark marks[] = {{0, 0, true, 61, 61, 66, 66}};
    constexpr double WallAlong = 50.0;
    Counts counts;
    for (uint32 round = 0; round < 16; ++round) {
        const double away = 150000.0 + round * 17003.7;
        scene.lamp = Vec3d(away * 0.61, -away * 0.72, away * 0.33);
        scene.anchor = scene.lamp;
        REQUIRE(scene.BuildMaps());
        scene.plates.Clear();
        Plate wall;
        wall.half[0] = 1.31 + round * 0.007;
        wall.half[1] = 1.23 + round * 0.011;
        wall.center = scene.At(0.0, 0.0, WallAlong);
        REQUIRE(scene.plates.TryPushBack(wall));
        for (uint32 number = 0; number < 64; ++number) {
            Plate plate;
            // texel 몇 개짜리라 HZB의 가장 자세한 mip을 읽는다. 성긴 mip에서는 어긋남이 반올림에
            // 묻힌다.
            plate.half[0] = 0.008 + random.NextFloat01() * 0.016;
            plate.half[1] = 0.008 + random.NextFloat01() * 0.016;
            plate.polyte = number % 8 < 4;
            // 네 가장자리에 번갈아 댄다. 광원에서 보아 막는 판의 가장자리와 거의 같은 자리에서
            // 끝난다.
            const uint32 axis = number & 1;
            const double side = (number & 2) != 0 ? 1.0 : -1.0;
            const double along = WallAlong + 5.0 + random.NextFloat01();
            const double grown = along / WallAlong;
            const double inset = random.NextFloat01() * 0.02;
            double place[2] = {(random.NextFloat01() - 0.5) * 1.4,
                               (random.NextFloat01() - 0.5) * 1.4};
            place[axis] = side * (wall.half[axis] * grown - plate.half[axis] - inset);
            plate.center = scene.At(place[0], place[1], along);
            REQUIRE(scene.plates.TryPushBack(plate));
        }

        for (uint32 number = 0; number < 24; ++number) {
            // 확실히 가려지는 판이다. 여유가 지나치지 않은지를 버린 수로 본다.
            Plate plate;
            plate.half[0] = 0.1;
            plate.half[1] = 0.1;
            plate.polyte = number % 2 == 0;
            plate.center = scene.At((random.NextFloat01() - 0.5) * 1.6,
                                    (random.NextFloat01() - 0.5) * 1.6, WallAlong + 6.0);
            REQUIRE(scene.plates.TryPushBack(plate));
        }

        for (uint32 repeat = 0; repeat < 2; ++repeat) {
            for (const Plate& plate : scene.plates) {
                REQUIRE(scene.Touch(plate));
            }

            REQUIRE(scene.BuildMaps() &&
                    scene.Draw(Span<const VirtualShadowPageMark>(marks), counts));
        }
    }

    CHECK(counts.wrongTexels == 0 && counts.comparedPages > 800);
    CHECK(counts.hiddenPolyte + counts.hiddenMeshes + counts.deferred > 400);
}

} // namespace

} // namespace virtual_shadow_occlusion_tests_file
