#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageReference.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 가상 그림자의 맵 목록과 페이지 관리의 시험이다(Docs/Design/VirtualShadows 7.2절 "할당", "이어
// 붙이기"). 페이지 관리는 CPU 기준 구현이 규칙을 지키는지 본다. GPU가 기준 구현과 같은지는
// Sandbox의 자기 시험이 본다.
using namespace rocks;

namespace virtual_shadow_page_tests_file {

using namespace rocks::render;
using namespace rocks::render::virtual_shadow_layout;

namespace {

constexpr uint64 SunKey = 100;

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.6, -0.8);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    return light;
}

RenderLightDesc Lamp(const Vec3d& position) noexcept {
    RenderLightDesc light;
    light.kind = RenderLightKind::Point;
    light.position = position;
    light.attenuationRadius = 800.0;
    return light;
}

// 단계가 적은 설정이다. 표가 작아 임의 시험을 빨리 돌린다.
VirtualShadowSettings SmallSettings() noexcept {
    VirtualShadowSettings settings;
    settings.firstClipmapLevel = 8;
    settings.lastClipmapLevel = 10;
    return settings;
}

uint32 CellOf(const VirtualShadowMap& map, uint32 mip, uint32 x, uint32 y) noexcept {
    return map.table + VirtualShadowMipOffset(map.firstMip, mip) +
           y * (VirtualShadowMapPages >> mip) + x;
}

// 표의 칸이 가리키는 풀의 페이지 번호다.
uint32 PageOf(uint32 entry, uint32 row) noexcept {
    return ((entry >> VirtualShadowTablePageYShift) & VirtualShadowTablePageMask) * row +
           ((entry >> VirtualShadowTablePageXShift) & VirtualShadowTablePageMask);
}

VirtualShadowPageMark One(uint32 map, uint32 mip, uint32 x, uint32 y, bool detail) noexcept {
    return {map, mip, detail, x, y, x, y};
}

// 표, 기록, 차례가 서로 맞는지 본다. 틀린 수를 돌려준다.
uint32 CountBrokenPages(const VirtualShadowPageReference& pages,
                        const VirtualShadowMapList& maps) noexcept {
    uint32 broken = 0;
    const uint32 row = VirtualShadowPoolRowPages(static_cast<uint32>(pages.Pages().Size()));
    // 한 페이지는 표의 한 칸에만 "여기 있다"로 나온다. 그 페이지의 기록은 그 칸을 가리킨다.
    uint32 here = 0;
    for (usize cell = 0; cell < pages.Table().Size(); ++cell) {
        const uint32 entry = pages.Table()[cell];
        if ((entry & VirtualShadowTableHere) == 0) {
            continue;
        }

        ++here;
        const VirtualShadowPageReference::Page& page = pages.Pages()[PageOf(entry, row)];
        broken +=
            !page.used || CellOf(maps.Maps()[page.map], page.mip, page.x, page.y) != cell ? 1 : 0;
    }

    broken += here > pages.Pages().Size() ? 1 : 0;
    // 차례 목록은 모든 페이지를 한 번씩 담는다.
    uint64 sum = 0;
    for (const uint32 page : pages.Order()) {
        sum += page;
    }

    const uint64 count = pages.Pages().Size();
    broken += pages.Order().Size() != count || sum != count * (count - 1) / 2 ? 1 : 0;
    return broken;
}

} // namespace

// 풀의 가로 페이지 수와 실행 번호다.
TEST(VirtualShadowPages_RunNumbers) {
    CHECK(VirtualShadowPoolRowPages(512) == 32);
    CHECK(VirtualShadowPoolRowPages(2048) == 64);
    CHECK(VirtualShadowPoolRowPages(4096) == 64);
    CHECK(VirtualShadowPoolRowPages(16384) == 128);
    VirtualShadowRunCounter runs;
    runs.BeginFrame(2, 3);
    VirtualShadowRunNumbers numbers = runs.Next();
    CHECK(numbers.run == 1 && numbers.frameFirst == 1 && numbers.previousFrameFirst == 0);
    CHECK(numbers.expired == 0);
    numbers = runs.Next();
    CHECK(numbers.run == 2 && numbers.frameFirst == 1);
    for (uint32 frame = 0; frame < 5; ++frame) {
        runs.BeginFrame(2, 3);
        (void)runs.Next();
        numbers = runs.Next();
    }

    CHECK(numbers.run == 12 && numbers.frameFirst == 11 && numbers.previousFrameFirst == 9);
    // 화면 둘에 세 프레임이면 실행 여섯이다.
    CHECK(numbers.expired == 5);
}

// 맵의 번호, 표의 묶음, 버퍼의 자리가 겹치지 않는다.
TEST(VirtualShadowMapList_LaysOutMaps) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    maps.Begin(SmallSettings());
    const auto lamp = maps.AddLocalLight(1, Lamp(Vec3d(100.0, 0.0, 50.0)), 2.3, 100.0);
    RenderLightDesc spot = Lamp(Vec3d(0.0, 0.0, 300.0));
    spot.kind = RenderLightKind::Spot;
    const auto far = maps.AddLocalLight(2, spot, 7.9, 5000.0);
    const auto sun = maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d(500.0, 300.0, 170.0));
    REQUIRE(lamp && far && sun);
    // 지역 광원은 방향광보다 앞이어야 한다.
    CHECK(maps.AddLocalLight(3, spot, 0.0, 1.0).Error() == ErrorCode::InvalidArgument);
    CHECK(maps.AddLocalLight(3, Sun(), 0.0, 1.0).Error() == ErrorCode::InvalidArgument);
    CHECK(maps.AddClipmap(3, 0, 1, spot, Vec3d()).Error() == ErrorCode::InvalidArgument);
    REQUIRE(maps.Finish());
    CHECK(maps.Finish().Error() == ErrorCode::InvalidArgument);
    CHECK(maps.AddClipmap(3, 0, 1, Sun(), Vec3d()).Error() == ErrorCode::InvalidArgument);
    CHECK(maps.MapCount(lamp.Value()) == 6 && maps.MapCount(far.Value()) == 1);
    CHECK(maps.MapCount(sun.Value()) == 3 && maps.FirstMap(sun.Value()) == 7);
    // 읽는 셰이더는 표의 뒤에 붙은 맵 자료를 같은 식(번호 × 맵의 word 수)으로 찾는다.
    CHECK(maps.FirstReadMap(sun.Value()) * VirtualShadowMapWords ==
          maps.Blocks().Size() * VirtualShadowBlockCells + 7 * VirtualShadowMapWords);
    CHECK(maps.Maps().Size() == 10 && maps.Remaps().IsEmpty() && maps.LoweredLights() == 0);
    uint32 table = 0;
    uint32 words = 10 * VirtualShadowMapRectWords;
    for (uint32 number = 0; number < 10; ++number) {
        const VirtualShadowMap& map = maps.Maps()[number];
        const VirtualShadowMapCells cells =
            map.clipmap ? VirtualShadowClipmapCells() : VirtualShadowLocalCells(map.firstMip);
        CHECK(map.clipmap == (number >= 7));
        CHECK(map.firstMip == (number < 6 ? 2u : number == 6 ? 7u : 0u));
        CHECK(map.view == (map.clipmap ? 0u : VirtualShadowAllViews));
        CHECK(map.table == table && map.pageFlags == words);
        words += cells.flags;
        CHECK(map.mask == (map.clipmap ? words : VirtualShadowNone));
        words += cells.mask * 2;
        for (uint32 block = 0; block < cells.table / VirtualShadowBlockCells; ++block) {
            CHECK(maps.Blocks()[table / VirtualShadowBlockCells + block] == number);
        }

        table += cells.table;
    }

    CHECK(maps.FlagWords() == words);
    CHECK(maps.Blocks().Size() * VirtualShadowBlockCells == table);
    CHECK(maps.Maps()[7].stepsLeft == 2 && maps.Maps()[9].stepsLeft == 0);
    CHECK(maps.Maps()[7].level == 8 && maps.Maps()[9].level == 10);
}

// 셰이더가 읽는 맵 자료다(2.4절). 카메라가 원점에서 멀어도 점의 clip이 double로 구한 값과 같다.
TEST(VirtualShadowMapData_MatchesTheProjection) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const Vec3d camera(1.0e8, -2.0e8, 5.0e4);
    maps.Begin(SmallSettings());
    const auto lamp = maps.AddLocalLight(1, Lamp(camera + Vec3d(300.0, 40.0, 50.0)), 1.0, 300.0);
    const auto sun = maps.AddClipmap(SunKey, 3, 1, Sun(), camera);
    REQUIRE(lamp && sun);
    maps.SetDetailBias(lamp.Value(), -1.5);
    maps.SetDetailBias(sun.Value(), 0.75);
    maps.SetWorldOffsetShift(sun.Value(), -5);
    REQUIRE(maps.Finish());
    CHECK(maps.Serial() == 1);
    const auto toFloat = [](uint32 word) noexcept {
        return static_cast<double>(platform::BitCast<float>(word));
    };
    const Vec3d offsets[] = {Vec3d(30.0, 20.0, -40.0), Vec3d(-200.0, 150.0, 10.0),
                             Vec3d(410.0, 35.0, 77.0)};
    for (usize number = 0; number < maps.Maps().Size(); ++number) {
        const VirtualShadowMap& map = maps.Maps()[number];
        uint32 words[VirtualShadowMapWords];
        EncodeVirtualShadowMap(map, VirtualShadowScreen{camera}, words);
        for (const Vec3d& offset : offsets) {
            const double local[4] = {offset.x - toFloat(words[VirtualShadowMapOrigin]),
                                     offset.y - toFloat(words[VirtualShadowMapOrigin + 1]),
                                     offset.z - toFloat(words[VirtualShadowMapOrigin + 2]), 1.0};
            double clip[4] = {};
            for (uint32 row = 0; row < 4; ++row) {
                for (uint32 column = 0; column < 4; ++column) {
                    clip[column] += local[row] * toFloat(words[row * 4 + column]);
                }
            }

            const Vec4d expected = VirtualShadowClipOf(map.projection, camera + offset);
            CHECK(math::Abs(clip[0] - expected.x) < 1.0e-3);
            CHECK(math::Abs(clip[1] - expected.y) < 1.0e-3);
            CHECK(math::Abs(clip[2] - expected.z) < 1.0e-3);
            CHECK(math::Abs(clip[3] - expected.w) < 1.0e-3);
        }

        CHECK(words[VirtualShadowMapFlags] ==
              (VirtualShadowMapStaticLayer | (map.clipmap ? VirtualShadowMapClipmap : 0u)));
        CHECK(words[VirtualShadowMapTable] == map.table &&
              words[VirtualShadowMapPageFlags] == map.pageFlags &&
              words[VirtualShadowMapMask] == map.mask);
        CHECK(words[VirtualShadowMapFirstMip] == map.firstMip);
        CHECK(static_cast<int32>(words[VirtualShadowMapNext]) == map.nextOffset.x &&
              static_cast<int32>(words[VirtualShadowMapNext + 1]) == map.nextOffset.y &&
              words[VirtualShadowMapStepsLeft] == map.stepsLeft);
        CHECK(toFloat(words[VirtualShadowMapBias]) == (map.clipmap ? 0.75 : -1.5));
        CHECK(toFloat(words[VirtualShadowMapWorldOffsetRange]) ==
              (map.clipmap ? VirtualShadowWorldOffsetRange(map.level, -5) : 0.0));
        CHECK(words[VirtualShadowMapView] == (map.clipmap ? 3u : VirtualShadowAllViews));
        CHECK(!map.clipmap || static_cast<int32>(words[VirtualShadowMapLevel]) == map.level);
    }
}

// 지난 맵을 이어 쓰는 규칙이다(4.2절): 그대로면 옮기고, 광원이 바뀌면 놓는다.
TEST(VirtualShadowMapList_RemapsUnchangedLights) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const Vec3d camera(500.0, 300.0, 170.0);
    const auto frame = [&maps](const RenderLightDesc& lamp, const RenderLightDesc& sun,
                               const Vec3d& eye, uint64 viewKey, bool extra) noexcept {
        maps.Begin(SmallSettings());
        if (extra) {
            REQUIRE(maps.AddLocalLight(9, Lamp(Vec3d(7.0, 7.0, 7.0)), 3.0, 50.0));
        }

        REQUIRE(maps.AddLocalLight(1, lamp, 2.0, 100.0));
        REQUIRE(maps.AddClipmap(SunKey, 0, viewKey, sun, eye));
        REQUIRE(maps.Finish());
    };
    const RenderLightDesc lamp = Lamp(Vec3d(100.0, 0.0, 50.0));
    frame(lamp, Sun(), camera, 1, false);
    // 다른 광원이 앞에 끼어들면 번호만 바뀐다.
    frame(lamp, Sun(), camera, 1, true);
    CHECK(maps.Remaps().Size() == 9);
    for (uint32 old = 0; old < 9; ++old) {
        CHECK(maps.Remaps()[old].map == old + 6);
        CHECK((maps.Remaps()[old].shift == IntVec2()));
    }

    // 카메라가 옮겨 가면 단계마다 자기 페이지 단위로 옮긴다. 단계 8의 페이지는 16 cm이고, 이 해의
    // 그림자 Y축은 월드 X축이다(맵의 y 칸은 그 반대로 늘어난다).
    frame(lamp, Sun(), camera + Vec3d(1024.0, 0.0, 0.0), 1, true);
    CHECK(maps.Remaps()[6 + 6].map == 12);
    CHECK((maps.Remaps()[6 + 6].shift == IntVec2(0, 64)));
    CHECK(maps.Remaps()[0].map == 0 && maps.Remaps()[6].map == 6);
    // 위치가 바뀐 광원, 채널이 바뀐 해, 다른 화면은 놓는다.
    RenderLightDesc moved = lamp;
    moved.position.x += 1.0;
    RenderLightDesc channels = Sun();
    channels.lightingChannels = 3;
    frame(moved, channels, camera, 1, true);
    for (uint32 old = 6; old < 15; ++old) {
        CHECK(maps.Remaps()[old].map == VirtualShadowNone);
    }

    frame(moved, channels, camera, 2, true);
    CHECK(maps.Remaps()[6].map == 6 && maps.Remaps()[12].map == VirtualShadowNone);
    // 방향이 바뀌면 놓는다.
    RenderLightDesc turned = channels;
    turned.direction = Vec3d(0.0, 0.8, -0.6);
    frame(moved, turned, camera, 2, true);
    CHECK(maps.Remaps()[12].map == VirtualShadowNone && maps.Remaps()[0].map == 0);
    // 사라진 광원은 놓고, 기억을 버리면 지난 맵이 없다.
    frame(moved, turned, camera, 2, false);
    CHECK(maps.Remaps()[0].map == VirtualShadowNone && maps.Remaps()[6].map == 0);
    maps.Reset();
    frame(moved, turned, camera, 2, false);
    CHECK(maps.Remaps().IsEmpty());
}

// 빛의 방향으로 멀리 가면 깊이 중심을 새로 정하고 그 단계만 놓는다. 단계 범위를 바꾸면 겹치는
// 단계는 이어 쓴다.
TEST(VirtualShadowMapList_RemapsLevelsOneByOne) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    const auto frame = [&maps](const VirtualShadowSettings& settings, const Vec3d& eye) noexcept {
        maps.Begin(settings);
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), eye));
        REQUIRE(maps.Finish());
    };
    VirtualShadowSettings settings = SmallSettings();
    frame(settings, Vec3d());
    // 단계 8(반지름 512)의 깊이 범위는 넘고 단계 9는 넘지 않는 거리다.
    const Vec3d along = Sun().direction * (512.0 * 950.0);
    frame(settings, along);
    CHECK(maps.Remaps()[0].map == VirtualShadowNone);
    CHECK(maps.Remaps()[1].map == 1 && maps.Remaps()[2].map == 2);
    // 그 뒤로는 새 중심을 계속 쓴다.
    frame(settings, along);
    CHECK(maps.Remaps()[0].map == 0);
    settings.firstClipmapLevel = 9;
    settings.lastClipmapLevel = 12;
    frame(settings, along);
    CHECK(maps.Remaps()[0].map == VirtualShadowNone);
    CHECK(maps.Remaps()[1].map == 0 && maps.Remaps()[2].map == 1);
}

// 할당이 실패하면 오류를 내고, 다음 프레임부터 다시 쓸 수 있다.
TEST(VirtualShadowMapList_SurvivesFailedAllocations) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    bool finished = false;
    for (uint64 attempt = 1; attempt < 200 && !finished; ++attempt) {
        VirtualShadowMapList maps(allocator);
        const auto frame = [&maps]() noexcept -> Result<void> {
            maps.Begin(SmallSettings());
            if (auto lamp = maps.AddLocalLight(1, Lamp(Vec3d()), 3.0, 10.0); !lamp) {
                return Result<void>::Failure(lamp.Error());
            }

            if (auto sun = maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()); !sun) {
                return Result<void>::Failure(sun.Error());
            }

            return maps.Finish();
        };
        REQUIRE(frame());
        allocator.FailOnAttempt(attempt);
        // 광원이 하나 늘어 배열이 자란다.
        maps.Begin(SmallSettings());
        Result<void> status = Result<void>::Success();
        for (uint32 light = 0; light < 40 && status; ++light) {
            auto added = maps.AddLocalLight(light, Lamp(Vec3d()), 0.0, 10.0);
            status = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }

        if (status) {
            status = maps.Finish();
        }

        finished = status.IsOk();
        CHECK(finished || status.Error() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
        REQUIRE(frame());
        // 실패한 프레임의 번호는 쓰지 않는다.
        CHECK(finished || maps.Remaps().IsEmpty());
    }

    CHECK(finished);
}

// 요청한 페이지는 표에 있고, 다음 프레임에도 같은 페이지를 다시 그리지 않고 쓴다.
TEST(VirtualShadowPages_KeepsRequestedPages) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 512);
    VirtualShadowRunCounter runs;
    const auto frame = [&](Span<const VirtualShadowPageMark> marks, const Vec3d& eye) noexcept {
        maps.Begin(SmallSettings());
        REQUIRE(maps.AddLocalLight(1, Lamp(Vec3d()), 2.0, 10.0));
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), eye));
        REQUIRE(maps.Finish());
        runs.BeginFrame(1, 1000);
        REQUIRE(pages.Run({&maps, 0, marks, runs.Next(), 1}));
        CHECK(CountBrokenPages(pages, maps) == 0);
    };
    const VirtualShadowPageMark marks[] = {One(0, 3, 5, 6, true), One(6, 0, 64, 70, true),
                                           One(8, 0, 60, 60, false)};
    frame(Span<const VirtualShadowPageMark>(marks, 3), Vec3d());
    CHECK(pages.NewRequests() == 3 && pages.FailedRequests() == 0 && pages.FreePages() == 512);
    CHECK(pages.InitPages().Size() == 3);
    const uint32 lampCell = CellOf(maps.Maps()[0], 3, 5, 6);
    const uint32 sunCell = CellOf(maps.Maps()[6], 0, 64, 70);
    const uint32 lampEntry = pages.Table()[lampCell];
    const uint32 sunEntry = pages.Table()[sunCell];
    constexpr uint32 Fresh = VirtualShadowTableHere | VirtualShadowTableAny |
                             VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic;
    CHECK((lampEntry & Fresh) == Fresh && (sunEntry & Fresh) == Fresh);
    // 다음 프레임: 지역 광원은 그릴 것이 없고, mask를 쓰는 방향광은 동적 층만 그린다. 아무것도
    // 그리지 않은 층은 다시 복사하지 않는다.
    frame(Span<const VirtualShadowPageMark>(marks, 3), Vec3d());
    CHECK(pages.NewRequests() == 0 && pages.FreePages() == 509);
    constexpr uint32 Draw = VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic;
    CHECK(pages.Table()[lampCell] == (lampEntry & ~Draw));
    CHECK(pages.Table()[sunCell] == (sunEntry & ~VirtualShadowTableDrawStatic));
    CHECK(pages.InitPages().IsEmpty());
    // 동적 층에 그렸으면 정적 층을 복사해 다시 시작한다.
    const uint32 sunPage = PageOf(sunEntry, VirtualShadowPoolRowPages(512));
    pages.MarkDrawn(sunPage, false);
    frame(Span<const VirtualShadowPageMark>(marks, 3), Vec3d());
    REQUIRE(pages.InitPages().Size() == 1);
    CHECK(pages.InitPages()[0].page == sunPage &&
          pages.InitPages()[0].mode == VirtualShadowInitCopyStatic);
    // 카메라가 옮겨 가면 같은 페이지가 옮긴 주소에 있다(단계 8은 1024 cm에 페이지 64개, 맵의 y 칸은
    // 월드 X).
    const VirtualShadowPageMark shifted[] = {One(6, 0, 64, 6, true)};
    frame(Span<const VirtualShadowPageMark>(shifted, 1), Vec3d(-1024.0, 0.0, 0.0));
    CHECK(pages.NewRequests() == 0);
    CHECK(PageOf(pages.Table()[CellOf(maps.Maps()[6], 0, 64, 6)], 32) == sunPage);
    // 요청하지 않은 페이지는 표에 없다.
    CHECK(pages.Table()[lampCell] == 0);
    // 다시 요청하면 그대로 돌아온다.
    frame(Span<const VirtualShadowPageMark>(marks, 1), Vec3d(-1024.0, 0.0, 0.0));
    CHECK(pages.NewRequests() == 0 && pages.Table()[lampCell] == (lampEntry & ~Draw));
}

// 모두 다시 그리는 프레임은 페이지의 자리를 그대로 두고 두 층을 모두 그린다. 그다음은 다시 이어
// 쓴다.
TEST(VirtualShadowPages_RedrawAllKeepsThePlaces) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 512);
    VirtualShadowRunCounter runs;
    const VirtualShadowPageMark marks[] = {One(0, 3, 5, 6, true), One(6, 0, 64, 70, true)};
    const auto frame = [&](bool redrawAll) noexcept {
        maps.Begin(SmallSettings());
        REQUIRE(maps.AddLocalLight(1, Lamp(Vec3d()), 2.0, 10.0));
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()));
        REQUIRE(maps.Finish());
        runs.BeginFrame(1, 1000);
        VirtualShadowPageRun run{&maps, 0, Span<const VirtualShadowPageMark>(marks), runs.Next(),
                                 1};
        run.redrawAll = redrawAll;
        REQUIRE(pages.Run(run));
        CHECK(CountBrokenPages(pages, maps) == 0);
    };
    frame(false);
    CHECK(pages.NewRequests() == 2);
    frame(false);
    CHECK(pages.NewRequests() == 0);
    constexpr uint32 Draw = VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic;
    const auto entryOf = [&](const VirtualShadowPageMark& mark) noexcept {
        return pages.Table()[CellOf(maps.Maps()[mark.map], mark.mip, mark.firstX, mark.firstY)];
    };
    const uint32 kept[] = {entryOf(marks[0]) & ~Draw, entryOf(marks[1]) & ~Draw};
    CHECK((entryOf(marks[0]) & Draw) == 0);
    frame(true);
    CHECK(pages.NewRequests() == 0 && pages.FreePages() == 510 && pages.InitPages().Size() == 2);
    CHECK(entryOf(marks[0]) == (kept[0] | Draw) && entryOf(marks[1]) == (kept[1] | Draw));
    frame(false);
    CHECK(pages.NewRequests() == 0 && (entryOf(marks[0]) & Draw) == 0);
}

// 목록이 넘친 프레임에 그린 층만 다시 그린다. 정적 층은 동적 층과 따로 본다(9.6절).
TEST(VirtualShadowPages_RedrawsOverflownFrames) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 512);
    VirtualShadowRunCounter runs;
    const VirtualShadowPageMark marks[] = {One(0, 3, 5, 6, true), One(6, 0, 64, 70, true),
                                           One(0, 3, 9, 9, true)};
    uint32 number = 0;
    // 그린 층을 앞의 두 페이지마다 두 bit로 돌려준다.
    const auto frame = [&](usize markCount) noexcept -> uint32 {
        ++number;
        maps.Begin(SmallSettings());
        if (!maps.AddLocalLight(1, Lamp(Vec3d()), 2.0, 10.0) ||
            !maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()) || !maps.Finish()) {
            return NumericLimits<uint32>::Max();
        }

        runs.BeginFrame(1, 1000);
        if (!pages.Run({&maps, 0, Span<const VirtualShadowPageMark>(marks, markCount), runs.Next(),
                        number})) {
            return NumericLimits<uint32>::Max();
        }

        uint32 drawn = 0;
        for (uint32 index = 0; index < markCount; ++index) {
            const VirtualShadowPageMark& mark = marks[index];
            const uint32 entry =
                pages.Table()[CellOf(maps.Maps()[mark.map], mark.mip, mark.firstX, mark.firstY)];
            drawn |= ((entry & VirtualShadowTableDrawStatic) != 0 ? 1u : 0u) << (index * 2);
            drawn |= ((entry & VirtualShadowTableDrawDynamic) != 0 ? 2u : 0u) << (index * 2);
        }

        return drawn;
    };
    // 첫 프레임은 모두 그린다. 그 뒤 해의 동적 층은 mask 때문에 매 프레임 그린다.
    CHECK(frame(2) == 0b1111);
    CHECK(frame(2) == 0b1000);
    // 이 프레임에 그린 것은 셋째 페이지와 해의 동적 층이다.
    CHECK(frame(3) == 0b111000);
    pages.NoteOverflow();
    uint32 again = 0;
    for (uint32 count = 0; count < 3; ++count) {
        again |= frame(3);
    }

    CHECK(again == 0b111000);
    CHECK(pages.Redraw().IsIdle());
    CHECK(frame(3) == 0b1000);
}

// 이어진 프레임이 풀을 빠짐없이 본다.
TEST(VirtualShadowPages_LodWindowCoversThePool) {
    static constexpr uint64 Starts[] = {0, 7, uint64{1} << 40};
    static constexpr uint32 Pools[] = {1, 63, 64, 65, 512, 2048, 2049, 4096, 10000, 16384};
    for (const uint32 pool : Pools) {
        for (const uint64 start : Starts) {
            uint32 seen = 0;
            uint32 next = VirtualShadowLodWindowOf(pool, start).first;
            for (uint32 turn = 0; turn < VirtualShadowLodTurns; ++turn) {
                const VirtualShadowPageWindow window = VirtualShadowLodWindowOf(pool, start + turn);
                CHECK(window.first == next && window.first < pool);
                CHECK(window.count >= VirtualShadowLodMinPages &&
                      window.count < 1u << (32 - VirtualShadowLodWindowCountShift));
                CHECK(window.count <=
                      math::Max(VirtualShadowLodMinPages, pool / VirtualShadowLodTurns + 1));
                next = window.first + window.count < pool ? window.first + window.count : 0;
                seen += math::Min(window.count, pool - window.first);
            }

            CHECK(seen >= pool);
        }
    }
}

// page가 덜 올라와 성기게 그린 층은 새 page가 올라오거나 오래되면 다시 그린다. 정적 층과 동적 층을
// 따로 본다(9.6절).
TEST(VirtualShadowPages_RefinesCoarseLayers) {
    constexpr uint32 PoolPages = 512;
    // 이만큼의 프레임이면 풀을 모두 본다.
    constexpr uint32 Turns = PoolPages / VirtualShadowLodMinPages;
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, PoolPages);
    VirtualShadowRunCounter runs;
    const VirtualShadowPageMark marks[] = {One(0, 3, 5, 6, true), One(0, 3, 9, 9, true)};
    uint32 number = 0;
    uint32 revision = 5;
    uint32 refined = 0;
    uint32 places[2] = {};
    // 그린 층을 페이지마다 두 bit(정적, 동적)로 돌려준다.
    const auto frame = [&]() noexcept -> uint32 {
        ++number;
        maps.Begin(SmallSettings());
        if (!maps.AddLocalLight(1, Lamp(Vec3d()), 2.0, 10.0) || !maps.Finish()) {
            return NumericLimits<uint32>::Max();
        }

        runs.BeginFrame(1, 1000);
        VirtualShadowPageRun run{&maps, 0, Span<const VirtualShadowPageMark>(marks), runs.Next(),
                                 number};
        run.polyteRevision = revision;
        if (!pages.Run(run)) {
            return NumericLimits<uint32>::Max();
        }

        refined += pages.RefinedLayers();
        uint32 drawn = 0;
        for (uint32 index = 0; index < 2; ++index) {
            const VirtualShadowPageMark& mark = marks[index];
            const uint32 entry =
                pages.Table()[CellOf(maps.Maps()[mark.map], mark.mip, mark.firstX, mark.firstY)];
            places[index] = PageOf(entry, VirtualShadowPoolRowPages(PoolPages));
            drawn |= ((entry & VirtualShadowTableDrawStatic) != 0 ? 1u : 0u) << (index * 2);
            drawn |= ((entry & VirtualShadowTableDrawDynamic) != 0 ? 2u : 0u) << (index * 2);
        }

        return drawn;
    };
    const auto turn = [&]() noexcept {
        uint32 drawn = 0;
        for (uint32 count = 0; count < Turns; ++count) {
            drawn |= frame();
        }

        return drawn;
    };
    CHECK(frame() == 0b1111);
    CHECK(turn() == 0);
    // 첫 페이지는 정적 층, 둘째는 동적 층이 성기다. 그 뒤로 올라온 page가 없으면 그대로 쓴다.
    pages.MarkLodPending(places[0], true, revision);
    pages.MarkLodPending(places[1], false, revision);
    CHECK(turn() == 0 && refined == 0);
    // 정적 층을 다시 그리면 그것을 복사한 동적 층도 다시 만든다.
    ++revision;
    CHECK(turn() == 0b1011 && refined == 2);
    CHECK(!pages.Pages()[places[0]].staticLodPending &&
          !pages.Pages()[places[1]].dynamicLodPending);
    ++revision;
    CHECK(turn() == 0 && refined == 2);

    // 다시 그린 층이 또 성기면 그때의 번호와 견준다. 다른 층의 표시는 건드리지 않는다.
    pages.MarkLodPending(places[0], true, revision);
    pages.MarkLodPending(places[0], false, revision - 1);
    CHECK(turn() == 0b10 && refined == 3);
    CHECK(pages.Pages()[places[0]].staticLodPending && !pages.Pages()[places[0]].dynamicLodPending);

    // 새 page가 없어도 그린 지 오래되면 다시 그린다.
    pages.MarkLodPending(places[1], false, revision);
    const uint32 drawnAt[] = {pages.Pages()[places[0]].staticDrawn, pages.Pages()[places[1]].drawn};
    uint32 waits[2] = {};
    for (uint32 count = 0; count < VirtualShadowLodRetryFrames * 2; ++count) {
        const uint32 drawn = frame();
        for (uint32 index = 0; index < 2; ++index) {
            const bool now = (drawn >> (index * 2) & (index == 0 ? 1u : 2u)) != 0;
            CHECK(!now || waits[index] == 0);
            waits[index] = now ? number - drawnAt[index] : waits[index];
        }
    }

    for (const uint32 wait : waits) {
        CHECK(wait >= VirtualShadowLodRetryFrames && wait < VirtualShadowLodRetryFrames + Turns);
    }

    CHECK(refined == 5);
}

// 거친 페이지를 화소가 읽게 되면 다시 그린다. 화소가 읽던 페이지가 거칠어지면 그대로 쓴다.
TEST(VirtualShadowPages_RedrawsCoarsePagesForPixels) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 512);
    VirtualShadowRunCounter runs;
    const auto frame = [&](bool detail) noexcept -> usize {
        maps.Begin(SmallSettings());
        if (!maps.AddLocalLight(1, Lamp(Vec3d()), 2.0, 10.0) || !maps.Finish()) {
            return 99;
        }

        runs.BeginFrame(1, 1000);
        const VirtualShadowPageMark mark = One(2, 7, 0, 0, detail);
        if (!pages.Run({&maps, 0, Span<const VirtualShadowPageMark>(&mark, 1), runs.Next(), 1})) {
            return 99;
        }

        return pages.InitPages().Size();
    };
    CHECK(frame(false) == 1);
    CHECK(frame(false) == 0);
    CHECK(frame(true) == 1);
    CHECK(frame(true) == 0);
    CHECK(frame(false) == 0);
    CHECK(frame(true) == 0);
}

// 풀이 모자라면 급한 요청이 먼저 받고, 이번 프레임에 쓴 페이지는 뺏기지 않는다. 뺏는 것은 오래된
// 것부터다.
TEST(VirtualShadowPages_EvictsTheOldestFirst) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 512);
    VirtualShadowRunCounter runs;
    const auto frame = [&](Span<const VirtualShadowPageMark> marks) noexcept {
        maps.Begin(SmallSettings());
        REQUIRE(maps.AddLocalLight(1, Lamp(Vec3d()), 0.0, 10.0));
        REQUIRE(maps.Finish());
        runs.BeginFrame(1, 1000);
        REQUIRE(pages.Run({&maps, 0, marks, runs.Next(), 1}));
        CHECK(CountBrokenPages(pages, maps) == 0);
    };
    // 면 0에 256쪽, 다음 프레임에 면 1의 256쪽으로 풀을 채운다.
    const VirtualShadowPageMark first{0, 0, true, 0, 0, 15, 15};
    const VirtualShadowPageMark second{1, 0, true, 0, 0, 15, 15};
    frame(Span<const VirtualShadowPageMark>(&first, 1));
    frame(Span<const VirtualShadowPageMark>(&second, 1));
    CHECK(pages.FailedRequests() == 0);
    // 면 1을 계속 쓰면서 면 2를 100쪽 요청하면 면 0의 것을 뺏는다.
    const VirtualShadowPageMark both[] = {second, {2, 0, true, 0, 0, 9, 9}};
    frame(Span<const VirtualShadowPageMark>(both, 2));
    CHECK(pages.FreePages() == 256 && pages.NewRequests() == 100 && pages.FailedRequests() == 0);
    uint32 kept[6] = {};
    for (const VirtualShadowPageReference::Page& page : pages.Pages()) {
        kept[page.used ? page.map : 5] += 1;
    }

    CHECK(kept[0] == 156 && kept[1] == 256 && kept[2] == 100);
    // 모자라면 마지막 mip과 거친 페이지가 먼저다.
    const VirtualShadowPageMark many[] = {
        second, {2, 0, true, 0, 0, 31, 31}, One(3, 7, 0, 0, true), One(4, 3, 2, 2, false)};
    frame(Span<const VirtualShadowPageMark>(many, 4));
    CHECK(pages.NewRequests() == 1024 - 100 + 2 && pages.FreePages() == 512 - 356);
    CHECK(pages.FailedRequests() == pages.NewRequests() - pages.FreePages());
    CHECK((pages.Table()[CellOf(maps.Maps()[3], 7, 0, 0)] & VirtualShadowTableHere) != 0);
    CHECK((pages.Table()[CellOf(maps.Maps()[4], 3, 2, 2)] & VirtualShadowTableHere) != 0);
}

// 오래 요청되지 않은 페이지는 놓는다.
TEST(VirtualShadowPages_DropsExpiredPages) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 512);
    VirtualShadowRunCounter runs;
    const VirtualShadowPageMark mark = One(0, 7, 0, 0, true);
    for (uint32 frame = 0; frame < 6; ++frame) {
        maps.Begin(SmallSettings());
        REQUIRE(maps.AddLocalLight(1, Lamp(Vec3d()), 0.0, 10.0));
        REQUIRE(maps.Finish());
        runs.BeginFrame(1, 3);
        const Span<const VirtualShadowPageMark> marks(&mark, frame == 0 ? 1 : 0);
        REQUIRE(pages.Run({&maps, 0, marks, runs.Next(), 1}));
        uint32 used = 0;
        for (const VirtualShadowPageReference::Page& page : pages.Pages()) {
            used += page.used ? 1 : 0;
        }

        CHECK(used == (frame <= 3 ? 1u : 0u));
    }
}

// 화면이 둘이면 지역 광원의 페이지를 함께 쓰고, 뒤 실행은 앞 실행이 그린 것을 다시 그리지 않는다.
// 아직 실행하지 않은 화면의 거친 페이지는 뺏지 않는다. redraws면 둘째 프레임이 모든 페이지를 다시
// 그린다. 그때도 거친 페이지의 자리를 지켜야 둘째 화면의 앞쪽 pass가 지난 표를 읽을 수 있다.
void SharePagesBetweenViews(bool redraws) noexcept {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 512);
    VirtualShadowRunCounter runs;
    for (uint32 frame = 0; frame < 2; ++frame) {
        maps.Begin(SmallSettings());
        REQUIRE(maps.AddLocalLight(1, Lamp(Vec3d()), 0.0, 10.0));
        REQUIRE(maps.AddClipmap(SunKey, 0, 1, Sun(), Vec3d()));
        REQUIRE(maps.AddClipmap(SunKey, 1, 2, Sun(), Vec3d(1.0e5, 0.0, 0.0)));
        REQUIRE(maps.Finish());
        runs.BeginFrame(2, 1000);
        const VirtualShadowPageMark lamp{0, 0, true, 0, 0, 3, 3};
        const VirtualShadowPageMark one[] = {
            lamp, One(6, 0, 64, 64, true), {1, 0, true, 0, 0, 21, 21}};
        const VirtualShadowPageMark two[] = {
            lamp, One(9, 0, 64, 64, true), {11, 0, false, 62, 62, 65, 65}};
        // 둘째 프레임의 첫 화면은 풀을 넘치게 요청한다.
        VirtualShadowPageRun first{
            &maps, 0, Span<const VirtualShadowPageMark>(one, frame == 0 ? 2 : 3), runs.Next(), 1};
        first.redrawAll = redraws && frame == 1;
        REQUIRE(pages.Run(first));
        CHECK(CountBrokenPages(pages, maps) == 0);
        constexpr uint32 Draw = VirtualShadowTableDrawStatic | VirtualShadowTableDrawDynamic;
        const uint32 shared = pages.Table()[CellOf(maps.Maps()[0], 0, 1, 1)];
        CHECK((shared & Draw) == (frame == 0 || redraws ? Draw : 0u));
        if (frame == 1) {
            // 이 화면이 쓰는 17쪽과 둘째 화면의 거친 16쪽을 남긴다.
            CHECK(pages.FreePages() == 512 - 17 - 16);
            CHECK(pages.NewRequests() == 484 && pages.FailedRequests() == 484 - 479);
        }

        VirtualShadowPageRun second{&maps, 1, Span<const VirtualShadowPageMark>(two, 3),
                                    runs.Next(), 1};
        second.redrawAll = first.redrawAll;
        REQUIRE(pages.Run(second));
        CHECK(CountBrokenPages(pages, maps) == 0);
        const uint32 again = pages.Table()[CellOf(maps.Maps()[0], 0, 1, 1)];
        CHECK((again & ~Draw) == (shared & ~Draw) && (again & Draw) == 0);
        // 앞 화면의 페이지는 표에 남고 이번에 그리지 않는다.
        const uint32 before = pages.Table()[CellOf(maps.Maps()[6], 0, 64, 64)];
        CHECK((before & VirtualShadowTableHere) != 0 && (before & Draw) == 0);
        if (frame == 1) {
            const uint32 coarse = pages.Table()[CellOf(maps.Maps()[11], 0, 63, 63)];
            CHECK((coarse & VirtualShadowTableHere) != 0);
            CHECK((coarse & Draw) == (redraws ? Draw : 0u));
        }
    }
}

TEST(VirtualShadowPages_SharesPagesBetweenViews) {
    SharePagesBetweenViews(false);
    SharePagesBetweenViews(true);
}

// 임의의 요청과 이동을 되풀이한다: 받은 요청은 표에 있고, 없는 칸은 가장 가까운 성긴 페이지를
// 가리키고, 플래그와 mask의 위 칸은 아래 칸을 빠뜨리지 않는다.
TEST(VirtualShadowPages_RandomFrames) {
    SystemAllocator allocator;
    VirtualShadowMapList maps(allocator);
    VirtualShadowPageReference pages(allocator, 300);
    VirtualShadowRunCounter runs;
    RandomStream random(97);
    Array<VirtualShadowPageMark> marks(allocator);
    Vec3d camera;
    uint32 failed = 0;
    uint32 idleMaps = 0;
    uint32 uncachedPages = 0;
    double shift = 0.0;
    for (uint32 frame = 0; frame < 60; ++frame) {
        // 첫 전구는 여덟 프레임마다 움직이다 멈춘다.
        shift += frame / 8 % 2 != 0 ? 1.0 : 0.0;
        const auto lampAt = [shift](uint64 lamp) noexcept {
            return Lamp(Vec3d(static_cast<double>(lamp) * 100.0, lamp == 0 ? shift : 0.0, 0.0));
        };
        camera = camera + Vec3d(random.NextFloatInRange(-900.0f, 900.0f),
                                random.NextFloatInRange(-900.0f, 900.0f), 0.0);
        maps.Begin(SmallSettings());
        const uint32 lamps = random.NextUInt32Below(4);
        for (uint32 lamp = 0; lamp < lamps; ++lamp) {
            REQUIRE(
                maps.AddLocalLight(lamp, lampAt(lamp), random.NextFloatInRange(0.0f, 4.0f), 10.0));
        }

        const auto sun = maps.AddClipmap(SunKey, 0, 1, Sun(), camera);
        REQUIRE(sun);
        Array<VirtualShadowMissingLight> missingLights(allocator);
        REQUIRE(maps.FindMissing(missingLights));
        for (const VirtualShadowMissingLight& light : missingLights) {
            REQUIRE(maps.KeepIdle(light, lampAt(light.lightKey)));
        }

        REQUIRE(maps.Finish());
        marks.Clear();
        const uint32 mapCount = static_cast<uint32>(maps.Maps().Size());
        for (uint32 count = 0; count < 40; ++count) {
            const uint32 number = random.NextUInt32Below(mapCount);
            const VirtualShadowMap& map = maps.Maps()[number];
            if (map.idle) {
                ++idleMaps;
                continue;
            }

            const uint32 mip =
                map.clipmap
                    ? 0
                    : map.firstMip + random.NextUInt32Below(VirtualShadowMipCount - map.firstMip);
            const uint32 side = VirtualShadowMapPages >> mip;
            const uint32 x = random.NextUInt32Below(side);
            const uint32 y = random.NextUInt32Below(side);
            REQUIRE(marks.TryPushBack({number, mip, random.NextUInt32Below(4) != 0, x, y,
                                       math::Min(x + random.NextUInt32Below(6), side - 1),
                                       math::Min(y + random.NextUInt32Below(6), side - 1)}));
        }

        runs.BeginFrame(1, 1000);
        const VirtualShadowRunNumbers numbers = runs.Next();
        REQUIRE(pages.Run({&maps, 0, marks.View(), numbers, frame}));
        CHECK(CountBrokenPages(pages, maps) == 0);
        failed += pages.FailedRequests();
        // 받지 못한 요청의 수가 맞다.
        Array<bool> seen(allocator);
        REQUIRE(seen.TryResize(pages.Table().Size()));
        uint32 missing = 0;
        for (const VirtualShadowPageMark& mark : marks) {
            const VirtualShadowMap& map = maps.Maps()[mark.map];
            for (uint32 y = mark.firstY; y <= mark.lastY; ++y) {
                for (uint32 x = mark.firstX; x <= mark.lastX; ++x) {
                    const uint32 cell = CellOf(map, mark.mip, x, y);
                    missing +=
                        !seen[cell] && (pages.Table()[cell] & VirtualShadowTableHere) == 0 ? 1 : 0;
                    seen[cell] = true;
                }
            }
        }

        CHECK(missing == pages.FailedRequests());
        // 방향광의 임의 칸: 같은 월드 자리의 성긴 단계를 차례로 보아 처음 있는 페이지여야 한다.
        for (uint32 count = 0; count < 300; ++count) {
            const uint32 firstLevel = maps.FirstMap(sun.Value());
            const uint32 number = firstLevel + random.NextUInt32Below(3);
            const VirtualShadowMap& map = maps.Maps()[number];
            const uint32 x = random.NextUInt32Below(VirtualShadowMapPages);
            const uint32 y = random.NextUInt32Below(VirtualShadowMapPages);
            const uint32 entry = pages.Table()[CellOf(map, 0, x, y)];
            const double texel = VirtualShadowTexelSize(map.projection, 0.0);
            const double u = ((x + 0.5) * VirtualShadowPageTexels - 8192.0) * texel;
            const double v = ((y + 0.5) * VirtualShadowPageTexels - 8192.0) * texel;
            const Vec3d point =
                map.projection.origin + map.projection.axisX * u - map.projection.axisY * v;
            uint32 expected = 0;
            for (uint32 step = 0; number + step < firstLevel + 3 && expected == 0; ++step) {
                const VirtualShadowMap& coarse = maps.Maps()[number + step];
                const Vec2d place =
                    VirtualShadowTexelOf(VirtualShadowClipOf(coarse.projection, point));
                const uint32 found = pages.Table()[CellOf(
                    coarse, 0, static_cast<uint32>(place.x) / VirtualShadowPageTexels,
                    static_cast<uint32>(place.y) / VirtualShadowPageTexels)];
                if ((found & VirtualShadowTableHere) != 0) {
                    expected = step == 0
                                   ? found
                                   : VirtualShadowTableAny | (step << VirtualShadowTableStepShift) |
                                         (found & 0xFFFFF);
                }
            }

            CHECK(entry == expected);
        }

        // 맵과 mip마다 맨 위 플래그 칸은 이번에 쓴 페이지의 플래그를 모두 모은 것이고, 페이지
        // 사각형은 그 페이지들을 꼭 맞게 감싼다. mask의 맨 위 칸은 요청이 있을 때만 켜진다.
        for (uint32 number = 0; number < mapCount; ++number) {
            const VirtualShadowMap& map = maps.Maps()[number];
            uint32 top = map.pageFlags;
            uint32 used = 0;
            for (uint32 mip = map.firstMip; mip < (map.clipmap ? 1 : VirtualShadowMipCount);
                 ++mip) {
                uint32 bits = 0;
                uint32 rects[8] = {};
                for (const VirtualShadowPageReference::Page& page : pages.Pages()) {
                    if (!page.used || page.map != number || page.mip != mip ||
                        page.requested != numbers.run) {
                        continue;
                    }

                    ++used;
                    const uint32 entry = pages.Table()[CellOf(map, mip, page.x, page.y)];
                    const bool drawn = (entry & VirtualShadowTableDrawDynamic) != 0;
                    uncachedPages += map.usesStaticLayer ? 0u : 1u;
                    CHECK(map.usesStaticLayer || (entry & VirtualShadowTableDrawStatic) == 0);
                    bits |= VirtualShadowPageAllocated |
                            (page.coarseRequest ? 0u : VirtualShadowPageDetail) |
                            (drawn ? VirtualShadowPageDynamicUncached : 0u) |
                            ((entry & VirtualShadowTableDrawStatic) != 0
                                 ? VirtualShadowPageStaticUncached
                                 : 0u);
                    const uint32 edges[] = {VirtualShadowMapPages - page.x,
                                            VirtualShadowMapPages - page.y, page.x + 1, page.y + 1};
                    for (uint32 edge = 0; edge < 4; ++edge) {
                        rects[edge] = math::Max(rects[edge], drawn ? edges[edge] : 0u);
                        rects[edge + 4] = math::Max(rects[edge + 4], edges[edge]);
                    }
                }

                for (uint32 side = VirtualShadowMapPages >> mip; side > 1; side /= 2) {
                    top += side * side;
                }

                CHECK(pages.Flags()[top] == bits);
                ++top;
                for (uint32 edge = 0; edge < 8; ++edge) {
                    CHECK(pages.Flags()[number * VirtualShadowMapRectWords + mip * 8 + edge] ==
                          rects[edge]);
                }
            }

            if (map.clipmap) {
                const uint32 last = map.mask + (21845 - 1) * 2;
                CHECK(((pages.Flags()[last] | pages.Flags()[last + 1]) != 0) == (used != 0));
            }
        }
    }

    CHECK(failed > 0 && idleMaps != 0 && uncachedPages != 0);
}

} // namespace virtual_shadow_page_tests_file
