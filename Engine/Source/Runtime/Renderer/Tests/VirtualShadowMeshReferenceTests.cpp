#include "VirtualShadowCandidates.h"
#include "VirtualShadowCasterBench.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowMeshInputs.h>
#include <Renderer/VirtualShadowMeshReference.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/VirtualShadowMeshLayout.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 보통 메시를 페이지에 나눠 놓는 기준 구현과, CS에 올리는 입력의
// 시험이다(Docs/Design/VirtualShadows 5.5·7.2절). GPU의 결과가 기준 구현과 같은지는 Sandbox의 자기
// 시험이 본다.
using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace virtual_shadow_mesh_reference_tests_file {

using renderer_test::DrawMaterialId;
using renderer_test::PlainInstanceFlags;
using test::NFailAllocator;
using virtual_shadow_test::CandidatesOf;
using virtual_shadow_test::CasterBench;

constexpr uint32 PoolPages = 8192;
constexpr uint32 PlainMesh = 1;
constexpr uint32 InstanceCount = 4;

struct ReferenceBench : CasterBench {
    ReferenceBench()
        : pages(scene.allocator, PoolPages), draws(scene.allocator), values(scene.allocator),
          marks(scene.allocator), cells(scene.allocator), items(scene.allocator) {
        runs.BeginFrame(1, 1000);
        ready = scene.ready && lights.ready;
        for (uint32 index = 0; index < InstanceCount; ++index) {
            // 뒤의 둘은 자주 움직이는 물체라 동적 층에 그린다.
            const uint32 flags = PlainInstanceFlags | (index < 2 ? 0u : RenderInstanceMovable);
            ready = ready && scene.Add(index, DrawMaterialId, flags, PlainMesh);
        }

        // 다음 프레임부터 움직이지 않는 물체로 친다.
        ready = ready && scene.Apply() && scene.Apply();
        ready =
            ready &&
            values.TryResize(usize{scene.gpu.WantedRows()} * GpuSceneInstanceFloat4Count).IsOk();
        for (uint32 row = 0; ready && row < InstanceCount; ++row) {
            PackGpuSceneEntry(scene.scene, row, scene.meshes, EntryOf(row));
        }
    }

    shader::ShaderFloat4* EntryOf(uint32 row) noexcept {
        return values.Data() + usize{scene.gpu.GpuRowOf(row)} * GpuSceneInstanceFloat4Count;
    }

    // 맵의 mip마다 물체가 닿을 수 있는 가운데의 페이지를 요청한다. 방향광의 맵에서는 물체가 y로
    // 늘어서므로 그쪽을 넓게 잡는다.
    bool MarkAll(bool detail) noexcept {
        marks.Clear();
        cells.Clear();
        for (uint32 number = 0; number < lights.maps.Maps().Size(); ++number) {
            const VirtualShadowMap& map = lights.maps.Maps()[number];
            const uint32 last = map.clipmap ? 0 : VirtualShadowMipCount - 1;
            for (uint32 mip = map.firstMip; mip <= last; ++mip) {
                const uint32 side = VirtualShadowMapPages >> mip;
                const auto low = [side](uint32 half) noexcept {
                    return side / 2 - math::Min(side / 2, half);
                };
                const auto high = [side](uint32 half) noexcept {
                    return math::Min(side / 2 + half, side - 1);
                };
                const uint32 wide = map.clipmap ? 30u : 5u;
                if (!marks.TryPushBack(
                        {number, mip, detail, low(5), low(wide), high(5), high(wide)})) {
                    return false;
                }

                // 요청한 페이지의 칸을 화소가 모두 읽는 것으로 한다.
                if (map.clipmap && !cells.TryPushBack({number, low(5) * 8, low(wide) * 8,
                                                       high(5) * 8 + 7, high(wide) * 8 + 7})) {
                    return false;
                }
            }
        }

        return true;
    }

    bool RunPages() noexcept {
        ++frame;
        runs.BeginFrame(1, 1000);
        VirtualShadowPageRun run{&lights.maps, 0, marks.View(), runs.Next(), frame};
        run.cells = cells.View();
        return pages.Run(run).IsOk() && pages.FailedRequests() == 0;
    }

    bool BuildDraws() noexcept {
        const uint32 rows[InstanceCount] = {0, 1, 2, 3};
        const Array<RenderViewResult> none(scene.allocator);
        const uint32 order[] = {lights.lamp, lights.sun};
        draws.Begin(Vec3d());
        for (const uint32 light : order) {
            if (!Collect(light, rows) ||
                !draws.AddLight(lights.maps, light, 0, none.View(), *casters)) {
                return false;
            }
        }

        return draws.Finish(scene.scene).IsOk();
    }

    VirtualShadowMeshReferenceInputs Inputs() const noexcept {
        VirtualShadowMeshReferenceInputs inputs;
        inputs.draws = draws.View();
        inputs.maps = lights.maps.Maps();
        inputs.table = pages.Table();
        inputs.flags = pages.Flags();
        inputs.scene = values.View();
        return inputs;
    }

    bool Build() noexcept {
        items.Clear();
        return BuildVirtualShadowMeshReference(Inputs(), items).IsOk();
    }

    uint32 TableAt(const VirtualShadowMap& map, uint32 mip, uint32 x, uint32 y) const noexcept {
        return pages.Table()[map.table + VirtualShadowMipOffset(map.firstMip, mip) +
                             y * (VirtualShadowMapPages >> mip) + x];
    }

    VirtualShadowRunCounter runs;
    VirtualShadowPageReference pages;
    VirtualShadowMeshDraws draws;
    Array<shader::ShaderFloat4> values;
    Array<VirtualShadowPageMark> marks;
    Array<VirtualShadowCellMark> cells;
    Array<VirtualShadowMeshReferenceItem> items;
    uint32 frame = 0;
    bool ready = false;
};

struct WindowPages {
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;
    uint32 layer = 0;
    uint32 mip = 0;
};

WindowPages PagesOf(uint32 word) noexcept {
    WindowPages window;
    window.x = word & VirtualShadowMeshWindowPageMask;
    window.y = word >> VirtualShadowMeshWindowPageYShift & VirtualShadowMeshWindowPageMask;
    window.width =
        (word >> VirtualShadowMeshWindowWidthShift & VirtualShadowMeshWindowSizeMask) + 1;
    window.height =
        (word >> VirtualShadowMeshWindowHeightShift & VirtualShadowMeshWindowSizeMask) + 1;
    window.layer = word >> VirtualShadowMeshWindowLayerShift & 1u;
    window.mip = word >> VirtualShadowMeshWindowMipShift & VirtualShadowMeshWindowMipMask;
    return window;
}

// 물체의 상자 안의 점이 떨어지는 페이지는, 그리는 페이지면 꼭 어느 창에 든다. 창은 그 층을 그리는
// 페이지에 딱 맞고, 창의 크기가 자리의 번호와 맞는다. 정점이 옮겨지는 물체는 상자가 최대 변위만큼
// 넓다.
TEST(VirtualShadowMeshReference_CoversEveryTouchedPage) {
    ReferenceBench bench;
    REQUIRE(bench.ready && bench.MarkAll(true) && bench.RunPages() && bench.BuildDraws());
    for (uint32 row = 0; row < InstanceCount; ++row) {
        bench.EntryOf(row)[GpuSceneBoundsPadFloat4].x = 40.0f * static_cast<float>(row);
    }

    REQUIRE(bench.Build() && !bench.items.IsEmpty());
    const Span<const VirtualShadowMap> maps = bench.lights.maps.Maps();
    uint32 certain = 0;
    uint32 sizes[VirtualShadowMeshWindowSizes] = {};
    for (const VirtualShadowMeshReferenceItem& item : bench.items) {
        const WindowPages window = PagesOf(item.window);
        const uint32 side = math::Max(window.width, window.height);
        const uint32 size = item.slot % VirtualShadowMeshWindowSizes;
        certain += item.certain ? 1u : 0u;
        ++sizes[size];
        CHECK(item.slot / VirtualShadowMeshWindowSizes < bench.draws.Draws().Size());
        CHECK(size == (side <= VirtualShadowSmallWindowPages    ? 0u
                       : side <= VirtualShadowMiddleWindowPages ? 1u
                                                                : 2u));
        REQUIRE(item.map < maps.Size());
        CHECK(window.x / VirtualShadowLargeWindowPages ==
              (window.x + window.width - 1) / VirtualShadowLargeWindowPages);
        // 네 변마다 그리는 페이지가 하나는 있다.
        bool edges[4] = {};
        const uint32 draw = window.layer == VirtualShadowPoolStaticLayer
                                ? VirtualShadowTableDrawStatic
                                : VirtualShadowTableDrawDynamic;
        for (uint32 y = 0; y < window.height; ++y) {
            for (uint32 x = 0; x < window.width; ++x) {
                const bool drawn =
                    (bench.TableAt(maps[item.map], window.mip, window.x + x, window.y + y) &
                     draw) != 0;
                edges[0] = edges[0] || (drawn && x == 0);
                edges[1] = edges[1] || (drawn && y == 0);
                edges[2] = edges[2] || (drawn && x + 1 == window.width);
                edges[3] = edges[3] || (drawn && y + 1 == window.height);
            }
        }

        CHECK(edges[0] && edges[1] && edges[2] && edges[3]);
    }

    // 갈리는 항목은 드물고, 작은 창과 큰 창이 모두 나온다.
    CHECK(certain * 10 > bench.items.Size() * 8);
    CHECK(sizes[0] != 0 && sizes[1] != 0);

    RandomStream random(411);
    uint32 touched = 0;
    const auto candidates = CandidatesOf(bench.draws, bench.scene.allocator);
    REQUIRE(!candidates.IsEmpty());
    for (const VirtualShadowMeshCandidate& candidate : candidates) {
        const uint32 gpuRow = candidate.row & polyte_layout::PolyteRowMask;
        const VirtualShadowMeshLight& light = bench.draws.Lights()[candidate.light];
        const shader::ShaderFloat4* const entry =
            &bench.values[usize{gpuRow} * GpuSceneInstanceFloat4Count];
        const shader::ShaderFloat4& position = entry[GpuSceneCurrentPositionFloat4];
        const shader::ShaderFloat4& extent = entry[GpuSceneBoundsExtentFloat4];
        const float pad = entry[GpuSceneBoundsPadFloat4].x;
        const shader::ShaderFloat4& center = entry[GpuSceneBoundsCenterFloat4];
        const uint32 layer = (candidate.row & polyte_layout::PolyteDrawsStatic) != 0
                                 ? VirtualShadowPoolStaticLayer
                                 : VirtualShadowPoolDynamicLayer;
        for (uint32 sample = 0; sample < 64; ++sample) {
            // 회전도 배율도 없는 물체다. 위치의 나머지는 행렬 열의 w에 있다.
            const Vec3d point(position.x + entry[GpuSceneCurrentMatrixFloat4].w + center.x +
                                  (extent.x + pad) * random.NextFloatInRange(-1.0f, 1.0f),
                              position.y + entry[GpuSceneCurrentMatrixFloat4 + 1].w + center.y +
                                  (extent.y + pad) * random.NextFloatInRange(-1.0f, 1.0f),
                              position.z + entry[GpuSceneCurrentMatrixFloat4 + 2].w + center.z +
                                  (extent.z + pad) * random.NextFloatInRange(-1.0f, 1.0f));
            for (uint32 bit = 0; bit < 32; ++bit) {
                const uint32 number = light.firstMap + bit;
                if ((candidate.maps >> bit & 1u) == 0) {
                    continue;
                }

                const VirtualShadowMap& map = maps[number];
                const Vec4d clip = VirtualShadowClipOf(map.projection, point);
                if (!map.clipmap && clip.w <= map.projection.nearZ) {
                    continue;
                }

                const Vec2d texel = VirtualShadowTexelOf(clip);
                const uint32 last = map.clipmap ? 0 : VirtualShadowMipCount - 1;
                for (uint32 mip = map.firstMip; mip <= last; ++mip) {
                    const double pageTexels = static_cast<double>(VirtualShadowPageTexels << mip);
                    const int64 x = math::FloorToInt64(texel.x / pageTexels);
                    const int64 y = math::FloorToInt64(texel.y / pageTexels);
                    const int64 side = VirtualShadowMapPages >> mip;
                    if (x < 0 || y < 0 || x >= side || y >= side ||
                        (bench.TableAt(map, mip, static_cast<uint32>(x), static_cast<uint32>(y)) &
                         VirtualShadowTableDrawStatic) == 0) {
                        continue;
                    }

                    ++touched;
                    for (const uint32 draw :
                         bench.draws.DrawLists().Slice(candidate.firstDraw, candidate.drawCount)) {
                        bool found = false;
                        for (const VirtualShadowMeshReferenceItem& item : bench.items) {
                            const WindowPages window = PagesOf(item.window);
                            found =
                                found ||
                                (item.slot / VirtualShadowMeshWindowSizes == draw &&
                                 item.row == gpuRow && item.map == number && window.mip == mip &&
                                 window.layer == layer && x >= window.x && y >= window.y &&
                                 x < window.x + window.width && y < window.y + window.height);
                        }

                        CHECK(found);
                    }
                }
            }
        }
    }

    CHECK(touched > 1000);
}

// 층이 맞는 페이지에는 그 층의 물체를 다시 그리지 않는다. 받는 곳만 그리는 방향광의 페이지는
// 동적 층을 프레임마다 다시 그린다.
TEST(VirtualShadowMeshReference_SkipsCachedPages) {
    ReferenceBench bench;
    REQUIRE(bench.ready && bench.MarkAll(true) && bench.RunPages() && bench.BuildDraws());
    const auto countIn = [&bench](uint32 layer, bool clipmap) noexcept {
        uint32 count = 0;
        for (const VirtualShadowMeshReferenceItem& item : bench.items) {
            count += PagesOf(item.window).layer == layer &&
                             bench.lights.maps.Maps()[item.map].clipmap == clipmap
                         ? 1u
                         : 0u;
        }

        return count;
    };
    REQUIRE(bench.Build());
    // 마지막 단계는 mask로 거르지 않으므로 동적 층도 남긴다.
    uint32 moving = 0;
    uint32 kept = 0;
    for (const VirtualShadowMeshReferenceItem& item : bench.items) {
        const VirtualShadowMap& map = bench.lights.maps.Maps()[item.map];
        if (map.clipmap && PagesOf(item.window).layer == VirtualShadowPoolDynamicLayer) {
            ++(CullsByVirtualShadowMask(map) ? moving : kept);
        }
    }

    CHECK(kept != 0);
    CHECK(moving != 0 && countIn(VirtualShadowPoolDynamicLayer, false) != 0);
    CHECK(countIn(VirtualShadowPoolStaticLayer, true) != 0);
    CHECK(countIn(VirtualShadowPoolStaticLayer, false) != 0);
    // 다음 프레임이다. 맵이 그대로라 페이지가 남는다.
    REQUIRE(bench.lights.Build() && bench.RunPages() && bench.BuildDraws() && bench.Build());
    CHECK(bench.items.Size() == moving && countIn(VirtualShadowPoolDynamicLayer, true) == moving);
}

// 받는 곳 mask로 거르는 맵의 동적 층에는, 읽는 표면들보다 광원에 가까운 데가 있는 물체만 그린다.
// 정적 층, 마지막 단계, 지역 광원은 깊이로 거르지 않는다(10.10절).
TEST(VirtualShadowMeshReference_SkipsCastersBehindTheReadSurfaces) {
    ReferenceBench bench;
    REQUIRE(bench.ready && bench.MarkAll(true) && bench.RunPages() && bench.BuildDraws() &&
            bench.Build());
    Array<VirtualShadowMap> maps(bench.scene.allocator);
    REQUIRE(maps.TryAppend(bench.lights.maps.Maps()));
    const auto masked = [&]() noexcept {
        uint32 count = 0;
        for (const VirtualShadowMeshReferenceItem& item : bench.items) {
            count += CullsByVirtualShadowMask(maps[item.map]) &&
                             PagesOf(item.window).layer == VirtualShadowPoolDynamicLayer
                         ? 1u
                         : 0u;
        }

        return count;
    };
    const usize all = bench.items.Size();
    const uint32 dynamic = masked();
    REQUIRE(dynamic != 0 && dynamic < all);
    // 물체는 모두 빛에 수직으로 늘어서 있어 가장 가까운 깊이가 같다.
    const BoxSphereBounds<double>& bounds = bench.scene.scene.WorldBounds(2);
    const auto buildWith = [&](double shift) noexcept {
        for (VirtualShadowMap& map : maps) {
            double nearest = 0.0;
            for (uint32 corner = 0; corner < 8; ++corner) {
                const Vec3d& extent = bounds.boxExtent;
                const Vec3d point = bounds.origin + Vec3d((corner & 1) != 0 ? extent.x : -extent.x,
                                                          (corner & 2) != 0 ? extent.y : -extent.y,
                                                          (corner & 4) != 0 ? extent.z : -extent.z);
                nearest = math::Max(nearest, VirtualShadowClipOf(map.projection, point).z);
            }

            map.dynamicDepthEnd = map.clipmap ? nearest + shift : 0.0;
        }

        VirtualShadowMeshReferenceInputs inputs = bench.Inputs();
        inputs.maps = maps.View();
        bench.items.Clear();
        return BuildVirtualShadowMeshReference(inputs, bench.items).IsOk();
    };
    REQUIRE(buildWith(-1.0e-3));
    CHECK(bench.items.Size() == all && masked() == dynamic);
    REQUIRE(buildWith(1.0e-3));
    CHECK(bench.items.Size() == all - dynamic && masked() == 0);
}

// 받는 곳 mask로 거르는 맵의 동적 층에는 켜진 칸에 닿는 물체만 그린다. 정적 층, 마지막 단계, 지역
// 광원은 mask를 보지 않는다(10.10절).
TEST(VirtualShadowMeshReference_CullsByTheReceiverMask) {
    ReferenceBench bench;
    REQUIRE(bench.ready && bench.MarkAll(true) && bench.RunPages() && bench.BuildDraws() &&
            bench.Build());
    const Span<const VirtualShadowMap> maps = bench.lights.maps.Maps();
    const auto isMasked = [&maps](const VirtualShadowMeshReferenceItem& item) noexcept {
        return CullsByVirtualShadowMask(maps[item.map]) &&
               PagesOf(item.window).layer == VirtualShadowPoolDynamicLayer;
    };
    Array<VirtualShadowMeshReferenceItem> all(bench.scene.allocator);
    REQUIRE(all.TryAppend(bench.items.View()));
    Array<uint32> flags(bench.scene.allocator);
    REQUIRE(flags.TryAppend(bench.pages.Flags()));
    VirtualShadowMeshReferenceInputs inputs = bench.Inputs();
    inputs.flags = flags.View();
    // 칸 하나만 켠 것을 견준다. cell이 음수면 하나도 켜지 않는다.
    const auto buildWith = [&](const VirtualShadowMap& map, int32 cellX, int32 cellY) noexcept {
        for (const VirtualShadowMap& other : maps) {
            const usize words = VirtualShadowClipmapCells().mask * 2;
            for (usize word = 0; other.clipmap && word < words; ++word) {
                flags[other.mask + word] = 0;
            }
        }

        uint32 place = map.mask;
        for (uint32 level = 0; cellX >= 0 && level < VirtualShadowMipCount; ++level) {
            const uint32 side = VirtualShadowMapPages >> level;
            const uint32 x = static_cast<uint32>(cellX) >> level;
            const uint32 y = static_cast<uint32>(cellY) >> level;
            const uint32 bit = y % 8 * 8 + x % 8;
            flags[place + (y / 8 * side + x / 8) * 2 + bit / 32] |= 1u << (bit % 32);
            place += side * side * 2;
        }

        bench.items.Clear();
        return BuildVirtualShadowMeshReference(inputs, bench.items).IsOk();
    };
    uint32 masked = 0;
    for (const VirtualShadowMeshReferenceItem& item : all) {
        masked += isMasked(item) ? 1u : 0u;
    }

    CHECK(masked != 0 && masked != all.Size());
    REQUIRE(buildWith(maps[bench.lights.maps.FirstMap(bench.lights.sun)], -1, 0));
    CHECK(bench.items.Size() == all.Size() - masked);
    for (const VirtualShadowMeshReferenceItem& item : bench.items) {
        CHECK(!isMasked(item));
    }

    // 물체의 가운데가 떨어지는 칸을 켜면 그 물체가 돌아온다. 먼 칸이면 돌아오지 않는다.
    uint32 returned = 0;
    for (uint32 row = 2; row < InstanceCount; ++row) {
        const Vec3d center = bench.scene.scene.WorldBounds(row).origin;
        const uint32 gpuRow = bench.scene.gpu.GpuRowOf(row);
        for (uint32 number = 0; number < maps.Size(); ++number) {
            const VirtualShadowMap& map = maps[number];
            const auto countOf = [&](Span<const VirtualShadowMeshReferenceItem> items) noexcept {
                uint32 count = 0;
                for (const VirtualShadowMeshReferenceItem& item : items) {
                    count += item.row == gpuRow && item.map == number && isMasked(item) ? 1u : 0u;
                }

                return count;
            };
            if (!CullsByVirtualShadowMask(map) || countOf(all.View()) == 0) {
                continue;
            }

            const Vec2d texel = VirtualShadowTexelOf(VirtualShadowClipOf(map.projection, center));
            const int32 cellX = math::FloorToInt32(texel.x / VirtualShadowMaskCellTexels);
            const int32 cellY = math::FloorToInt32(texel.y / VirtualShadowMaskCellTexels);
            REQUIRE(buildWith(map, cellX, cellY));
            CHECK(countOf(bench.items.View()) == countOf(all.View()));
            returned += countOf(bench.items.View());
            // 맵 폭의 1/4이면 어느 물체의 상자도 닿지 않는다.
            REQUIRE(buildWith(map, (cellX + 256) % 1024, cellY));
            CHECK(countOf(bench.items.View()) == 0);
        }
    }

    CHECK(returned != 0);
}

// 쉬지 않고 바뀌는 광원의 맵에서는 멈춘 물체도 읽는 층에 그리고, 정적 층에는 아무것도 없다. 덮는
// 자리는 그대로다.
TEST(VirtualShadowMeshReference_UncachedMapsDrawOneLayer) {
    ReferenceBench cached;
    REQUIRE(cached.ready && cached.MarkAll(true) && cached.RunPages() && cached.BuildDraws() &&
            cached.Build());
    ReferenceBench bench;
    REQUIRE(bench.ready);
    for (uint32 change = 0; change < VirtualShadowUncachedChanges; ++change) {
        REQUIRE(bench.lights.Build(true));
    }

    REQUIRE(bench.MarkAll(true) && bench.RunPages() && bench.BuildDraws() && bench.Build());
    const auto countAt = [](const ReferenceBench& from, uint32 mip) noexcept {
        uint32 count = 0;
        for (const VirtualShadowMeshReferenceItem& item : from.items) {
            count += PagesOf(item.window).mip == mip ? 1u : 0u;
        }

        return count;
    };
    for (const VirtualShadowMeshReferenceItem& item : bench.items) {
        CHECK(PagesOf(item.window).layer == VirtualShadowPoolDynamicLayer);
    }

    for (const uint32 entry : bench.pages.Table()) {
        CHECK((entry & VirtualShadowTableDrawStatic) == 0);
    }

    // 성긴 mip에서는 texel 하나보다 작은 물체를 뺄 수 있다.
    CHECK(countAt(bench, 0) == countAt(cached, 0) && countAt(bench, 0) != 0);
    CHECK(countAt(bench, VirtualShadowMipCount - 1) <= countAt(cached, VirtualShadowMipCount - 1));
    for (const VirtualShadowPageReference::InitPage& page : bench.pages.InitPages()) {
        CHECK(page.mode == VirtualShadowInitDynamic);
    }

    CHECK(!bench.pages.InitPages().IsEmpty());
}

// 거친 페이지에서는 작은 물체를 뺀다. 화소가 읽는 페이지에서는 빼지 않는다.
TEST(VirtualShadowMeshReference_DropsSmallCastersOnCoarsePages) {
    ReferenceBench detailed;
    REQUIRE(detailed.ready && detailed.MarkAll(true) && detailed.RunPages() &&
            detailed.BuildDraws() && detailed.Build());
    ReferenceBench coarse;
    REQUIRE(coarse.ready && coarse.MarkAll(false) && coarse.RunPages() && coarse.BuildDraws() &&
            coarse.Build());
    const auto countAt = [](const ReferenceBench& bench, uint32 mip) noexcept {
        uint32 count = 0;
        for (const VirtualShadowMeshReferenceItem& item : bench.items) {
            count += PagesOf(item.window).mip == mip ? 1u : 0u;
        }

        return count;
    };
    // 전구의 가장 성긴 mip은 128 texel이라 움직이는 물체의 반지름이 문턱보다 작다. mip 0에서는
    // 모두 크다.
    CHECK(countAt(detailed, VirtualShadowMipCount - 1) >
          countAt(coarse, VirtualShadowMipCount - 1));
    CHECK(countAt(detailed, 0) == countAt(coarse, 0) && countAt(coarse, 0) != 0);
}

// 묶음의 그리기 거리 밖인 물체는 어느 페이지에도 없다. 광원에 카메라가 없으면 거리로 빼지 않는다.
TEST(VirtualShadowMeshReference_HonorsDrawDistance) {
    ReferenceBench bench;
    REQUIRE(bench.ready && bench.MarkAll(true) && bench.RunPages());
    const uint32 rows[InstanceCount] = {0, 1, 2, 3};
    Array<RenderViewResult> cameras(bench.scene.allocator);
    REQUIRE(cameras.TryEmplaceBack(bench.scene.allocator));
    // 끝 거리가 300 cm인 묶음이다. 물체는 200 cm 간격이다.
    shader::ShaderFloat4 groups[InstanceGroupFloat4Count] = {};
    groups[InstanceGroupDistanceFloat4].w = 300.0f * 300.0f;
    for (const uint32 row : rows) {
        bench.EntryOf(row)[GpuSceneBoundsExtentFloat4].w = 1.0f;
    }

    for (uint32 viewed = 0; viewed < 2; ++viewed) {
        bench.draws.Begin(Vec3d());
        REQUIRE(bench.Collect(bench.lights.sun, rows));
        REQUIRE(bench.draws.AddLight(bench.lights.maps, bench.lights.sun, 0,
                                     cameras.View().Left(viewed), *bench.casters));
        REQUIRE(bench.draws.Finish(bench.scene.scene));
        VirtualShadowMeshReferenceInputs inputs = bench.Inputs();
        inputs.instanceGroups = Span<const shader::ShaderFloat4>(groups);
        bench.items.Clear();
        REQUIRE(BuildVirtualShadowMeshReference(inputs, bench.items));
        bool seen[InstanceCount] = {};
        for (const VirtualShadowMeshReferenceItem& item : bench.items) {
            for (const uint32 row : rows) {
                seen[row] = seen[row] || bench.scene.gpu.GpuRowOf(row) == item.row;
            }
        }

        CHECK(seen[0] && seen[1]);
        CHECK(seen[2] == (viewed == 0));
    }
}

// WPO가 거리로 꺼지는 물체는 꺼지는 단계에서만 정적 층의 페이지에, 상자가 닿는 곳에만 그린다.
TEST(VirtualShadowMeshReference_WorldOffsetsStopPerMap) {
    ReferenceBench bench;
    REQUIRE(bench.ready && bench.MarkAll(true) && bench.RunPages() && bench.BuildDraws());
    // 단계 8–10의 문턱은 32, 64, 128 cm다. 마지막 단계에서만 꺼진다.
    constexpr float DisableDistance = 100.0f;
    bench.lights.maps.SetWorldOffsetShift(bench.lights.sun, VirtualShadowWorldOffsetShift(0.0, 3));
    for (uint32 row = 0; row < InstanceCount; ++row) {
        bench.EntryOf(row)[GpuSceneWorldOffsetFloat4].y = DisableDistance * DisableDistance;
    }

    Array<VirtualShadowMeshGroup> groups(bench.scene.allocator);
    // 단계마다, 상자로 고른 항목과 늘 보이는 물체의 항목 수다. 지역 광원은 마지막 칸이다.
    uint32 counts[2][4] = {};
    for (uint32 always = 0; always < 2; ++always) {
        groups.Clear();
        for (const VirtualShadowMeshGroup& group : bench.draws.View().groups) {
            VirtualShadowMeshGroup waving = group;
            waving.flags = polyte_layout::PolyteDrawsStatic | polyte_layout::PolyteDeforms |
                           polyte_layout::PolyteOffsetByDistance |
                           (always != 0 ? polyte_layout::PolyteAlwaysVisible : 0u);
            REQUIRE(groups.TryPushBack(waving));
        }

        VirtualShadowMeshReferenceInputs inputs = bench.Inputs();
        inputs.draws.groups = groups.View();
        bench.items.Clear();
        REQUIRE(BuildVirtualShadowMeshReference(inputs, bench.items));
        for (const VirtualShadowMeshReferenceItem& item : bench.items) {
            const VirtualShadowMap& map = bench.lights.maps.Maps()[item.map];
            const bool stops = map.clipmap && map.level == 10;
            CHECK(PagesOf(item.window).layer ==
                  (stops ? VirtualShadowPoolStaticLayer : VirtualShadowPoolDynamicLayer));
            ++counts[always][map.clipmap ? static_cast<uint32>(map.level - 8) : 3u];
        }
    }

    CHECK(counts[0][0] != 0 && counts[0][2] != 0 && counts[0][3] != 0);
    CHECK(counts[1][2] == counts[0][2]);
    CHECK(counts[1][0] > counts[0][0]);
}

TEST(VirtualShadowMeshReference_SurvivesFailedAllocations) {
    ReferenceBench bench;
    REQUIRE(bench.ready && bench.MarkAll(true) && bench.RunPages() && bench.BuildDraws() &&
            bench.Build());
    NFailAllocator allocator(bench.scene.allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 100 && !finished; ++attempt) {
        Array<VirtualShadowMeshReferenceItem> out(allocator);
        allocator.FailOnAttempt(attempt);
        const Result<void> status = BuildVirtualShadowMeshReference(bench.Inputs(), out);
        allocator.DisableFailure();
        finished = status.IsOk();
        failures += finished ? 0u : 1u;
        CHECK(finished || status.Error() == ErrorCode::OutOfMemory);
        CHECK(!finished || out.Size() == bench.items.Size());
    }

    CHECK(finished && failures != 0);
}

// 올리는 버퍼의 부분들이 겹치지 않고 이어지며, 셰이더의 배치로 읽힌다.
TEST(VirtualShadowMeshInputs_LayOutTheUpload) {
    ReferenceBench bench;
    REQUIRE(bench.ready);
    const uint32 rows[InstanceCount] = {0, 1, 2, 3};
    Array<RenderViewResult> cameras(bench.scene.allocator);
    REQUIRE(cameras.TryEmplaceBack(bench.scene.allocator));
    REQUIRE(cameras.TryEmplaceBack(bench.scene.allocator));
    cameras[0].view.cameraLocation = Vec3d(10.0, 20.0, 30.0);
    cameras[1].view.cameraLocation = Vec3d(41.0, 52.0, 63.0);
    bench.draws.Begin(Vec3d(1.0, 2.0, 3.0));
    REQUIRE(bench.Collect(bench.lights.lamp, rows));
    REQUIRE(bench.draws.AddLight(bench.lights.maps, bench.lights.lamp, 0, cameras.View(),
                                 *bench.casters));
    REQUIRE(bench.draws.Finish(bench.scene.scene));
    Array<VirtualShadowMeshTemplate> templates(bench.scene.allocator);
    for (uint32 draw = 0; draw < bench.draws.Draws().Size(); ++draw) {
        REQUIRE(templates.TryPushBack({36 + draw, 3 * draw, draw + 1}));
    }

    const VirtualShadowMeshPlaces places = PlaceVirtualShadowMeshInputs(bench.draws.View());
    const VirtualShadowMeshDrawView view = bench.draws.View();
    REQUIRE(!view.batches.IsEmpty() && !view.runs.IsEmpty() && !view.groups.IsEmpty());
    REQUIRE(places.runs == view.batches.Size());
    REQUIRE(places.groups ==
            places.runs + view.runs.Size() * (sizeof(InstanceRun) / sizeof(uint32)));
    REQUIRE(places.drawLists == places.groups + view.groups.Size() * VirtualShadowMeshGroupWords);
    REQUIRE(places.lights == places.drawLists + bench.draws.DrawLists().Size());
    REQUIRE(places.cameras == places.lights + VirtualShadowMeshLightWords);
    REQUIRE(places.templates == places.cameras + 2 * VirtualShadowMeshCameraWords);
    REQUIRE(places.words == places.templates + templates.Size() * VirtualShadowMeshTemplateWords);
    Array<uint32> words(bench.scene.allocator);
    REQUIRE(words.TryResize(places.words));
    EncodeVirtualShadowMeshInputs(bench.draws.View(), templates.View(), places,
                                  Span<uint32>(words.Data(), words.Size()));
    for (usize index = 0; index < view.batches.Size(); ++index) {
        CHECK(words[index] == view.batches[index]);
    }

    for (usize index = 0; index < view.runs.Size(); ++index) {
        const uint32* const word =
            &words[places.runs + index * (sizeof(InstanceRun) / sizeof(uint32))];
        const InstanceRun& run = view.runs[index];
        CHECK(word[0] >> InstanceRun::CountBits == run.FirstRow());
        CHECK((word[0] & InstanceRun::CountMask) == run.Count());
        CHECK(word[1] >> InstanceRun::PrefixBits == run.Payload());
        CHECK((word[1] & InstanceRun::PrefixMask) == run.Prefix() && word[2] == run.mask);
    }

    for (usize index = 0; index < view.groups.Size(); ++index) {
        const uint32* const word = &words[places.groups + index * VirtualShadowMeshGroupWords];
        const VirtualShadowMeshGroup& group = view.groups[index];
        CHECK(word[VirtualShadowMeshGroupFlags] == group.flags);
        CHECK(word[VirtualShadowMeshGroupLight] == group.light);
        CHECK(word[VirtualShadowMeshGroupFirstDraw] == group.firstDraw);
        CHECK(word[VirtualShadowMeshGroupDrawCount] == group.drawCount);
    }

    for (usize index = 0; index < bench.draws.DrawLists().Size(); ++index) {
        CHECK(words[places.drawLists + index] == bench.draws.DrawLists()[index]);
    }

    CHECK(words[places.lights] == bench.lights.maps.FirstMap(bench.lights.lamp));
    CHECK(words[places.lights + 1] == 0 && words[places.lights + 2] == 2);
    // 카메라 둘의 값이 빈 칸 없이 이어진다.
    const float offsets[] = {9.0f, 18.0f, 27.0f, 40.0f, 50.0f, 60.0f};
    for (uint32 index = 0; index < 2 * VirtualShadowMeshCameraWords; ++index) {
        CHECK(platform::BitCast<float>(words[places.cameras + index]) == offsets[index]);
    }

    for (uint32 draw = 0; draw < templates.Size(); ++draw) {
        const uint32* const word = &words[places.templates + draw * VirtualShadowMeshTemplateWords];
        CHECK(word[0] == 36 + draw && word[1] == 3 * draw && word[2] == draw + 1);
    }
}

// 항목의 용량은 장치의 버퍼 한도 셋과 상한을 모두 지킨다.
TEST(VirtualShadowMeshGpu_LimitsItemsToTheDevice) {
    graphics::DeviceLimits limits;
    limits.bufferBytes = 1ull << 31;
    limits.storageBufferBytes = 1ull << 31;
    limits.texelBufferElements = 1u << 27;
    CHECK(VirtualShadowMeshItemLimit(limits, 300) == VirtualShadowMeshMaxItems);
    // 형식이 있는 view의 한도다: 머리를 뺀 것을 항목마다 셋씩 나눈다.
    limits.texelBufferElements = 65536;
    CHECK(VirtualShadowMeshItemLimit(limits, 300) ==
          (65536 - 600) / VirtualShadowMeshInstanceWords);
    CHECK(VirtualShadowMeshItemLimit(limits, 32767) == 0);
    CHECK(VirtualShadowMeshItemLimit(limits, 32768) == 0);
    CHECK(VirtualShadowMeshItemLimit(limits, 40000) == 0);
    // 정렬하기 전의 항목은 word 넷이라 raw 버퍼의 한도에 먼저 닿는다.
    limits.texelBufferElements = 1u << 27;
    limits.storageBufferBytes = 1ull << 20;
    CHECK(VirtualShadowMeshItemLimit(limits, 3) == (1u << 18) / VirtualShadowMeshItemWords);
    CHECK(VirtualShadowMeshArgumentOffset(0) == VirtualShadowMeshDrawArguments * sizeof(uint32));
    CHECK(VirtualShadowMeshArgumentOffset(7) - VirtualShadowMeshArgumentOffset(6) ==
          VirtualShadowMeshDrawArgumentWords * sizeof(uint32));
}

} // namespace virtual_shadow_mesh_reference_tests_file
