#include <Renderer/MiniFont.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/VirtualTextureGpu.h>
#include <Renderer/VirtualTextureStatisticsText.h>
#include <Renderer/VirtualTextureSystem.h>
#include <Renderer/VirtualTextureViewColors.h>
#include <TestSupport/Test.h>

// 런타임 가상 텍스처의 통계 글자와 보기 모드의 색을 시험한다(Docs/Design/VirtualTexture 9.1.5절).
using namespace rocks;

namespace virtual_texture_statistics_text_tests_file {

constexpr IntVec2 Screen(1280, 720);
constexpr int32 Margin = 20;

StringView TextOf(const render::PostCanvasText& canvas, usize line) noexcept {
    const render::PostCanvasLine& value = canvas.Lines()[line];
    const Span<const uint8> chars = canvas.Chars().Slice(value.first, value.count);
    return StringView(reinterpret_cast<const char*>(chars.Data()), chars.Size());
}

// 주의할 줄의 색은 보통 줄(흰색)과 제목(노랑)보다 초록이 적다.
bool IsWarning(const render::PostCanvasText& canvas, usize line) noexcept {
    return canvas.Lines()[line].color.g < 0.9f;
}

render::VirtualTexturePoolStatistics PoolOf(uint32 used, float mipBias) noexcept {
    render::VirtualTexturePoolStatistics pool;
    pool.layout.tileSize = 128;
    pool.tiles = IntVec2(8, 4);
    pool.used = used;
    pool.locked = 2;
    pool.mipBias = mipBias;
    return pool;
}

TEST(VirtualTextureStatisticsText_WritesEveryCount) {
    render::VirtualTextureStatistics counts;
    counts.requested = 101;
    counts.missing = 12;
    counts.produced = 13;
    counts.redrawn = 14;
    counts.continuous = 15;
    counts.dropped = 16;
    counts.evicted = 17;
    counts.pending = 19;
    counts.dirty = 20;
    const render::VirtualTexturePoolStatistics pool = PoolOf(30, 0.0f);
    render::VirtualTextureStatisticsReport report;
    report.textures = 3;
    report.statistics = &counts;
    report.unfinishedPages = 21;
    report.cleanFrames = 7;
    report.cleanFramesNeeded = 256;
    report.pools = Span<const render::VirtualTexturePoolStatistics>(&pool, 1);
    report.poolCount = 1;
    render::PostCanvasText canvas;
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 7);
    REQUIRE(canvas.Lines().Size() == 7 && !canvas.Dropped());
    CHECK(TextOf(canvas, 0) == "Runtime Virtual Textures");
    CHECK(TextOf(canvas, 1) == "Textures 3, updating (clean feedback 7 of 256 frames)");
    CHECK(TextOf(canvas, 2) == "Pages requested 101, missing 12");
    CHECK(TextOf(canvas, 3) == "Pages drawn 13, redrawn 14, continuous 15");
    CHECK(TextOf(canvas, 4) == "Waiting to redraw 20, unfinished 21");
    CHECK(TextOf(canvas, 5) == "Dropped 16, evicted 17, not ready 19, no room 0");
    CHECK(TextOf(canvas, 6) == "Pool 0: 128 px tiles, 30 of 32 used (2 locked), mip bias 0.00");
    for (usize line = 0; line < canvas.Lines().Size(); ++line) {
        CHECK(!IsWarning(canvas, line));
    }
}

// 가장 긴 줄의 오른쪽 끝이 화면의 여백에 닿고, 모든 줄이 같은 x에서 시작한다.
TEST(VirtualTextureStatisticsText_AlignsToTheRight) {
    const render::VirtualTextureStatisticsReport report;
    render::PostCanvasText canvas;
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 6);
    uint32 longest = 0;
    for (usize line = 0; line < canvas.Lines().Size(); ++line) {
        const render::PostCanvasLine& value = canvas.Lines()[line];
        longest = value.count > longest ? value.count : longest;
        CHECK(value.x == canvas.Lines()[0].x);
        CHECK(value.y >= Margin);
        CHECK(line == 0 || value.y >= canvas.Lines()[line - 1].y + render::MiniFontCharacterSize);
    }

    const int32 width = static_cast<int32>(longest) * render::MiniFontCharacterSize;
    CHECK(canvas.Lines()[0].x + width == Screen.x - Margin);

    // 글자보다 좁은 화면이면 왼쪽 끝에 붙인다.
    canvas.Clear();
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, IntVec2(100, 100), report) == 6);
    CHECK(canvas.Lines()[0].x == 0);
}

// 칸으로 나눈 페이지 테이블이 있을 때만 한 줄이 는다. 자리가 없어 키우지 못한 칸은 주황이다.
TEST(VirtualTextureStatisticsText_AdaptiveCells) {
    render::VirtualTextureStatistics counts;
    counts.cellTableTexels = 1000;
    counts.cellTableTexelsUsed = 359;
    counts.cells = 5;
    counts.cellsGrown = 4;
    counts.cellsShrunk = 3;
    render::VirtualTextureStatisticsReport report;
    report.statistics = &counts;
    const uint32 refusals[] = {0, 2};
    for (const uint32 refused : refusals) {
        counts.cellsRefused = refused;
        render::PostCanvasText canvas;
        REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 7);
        CHECK(TextOf(canvas, 6) ==
              (refused == 0
                   ? StringView("Adaptive cells 5, page tables 35% used, grown 4, shrunk 3, no "
                                "room 0")
                   : StringView("Adaptive cells 5, page tables 35% used, grown 4, shrunk 3, no "
                                "room 2")));
        CHECK(IsWarning(canvas, 6) == (refused != 0));
    }
}

// 만들지 못한 페이지와 모자란 풀은 주황이다. 다 적지 못한 풀은 수만 적는다.
TEST(VirtualTextureStatisticsText_WarnsAndCountsTheRest) {
    constexpr usize Count = render::VirtualTextureStatisticsMaxPools;
    render::VirtualTexturePoolStatistics pools[Count];
    for (usize index = 0; index < Count; ++index) {
        pools[index] = PoolOf(static_cast<uint32>(index), index == 1 ? 1.5f : 0.0f);
    }

    render::VirtualTextureStatistics counts;
    counts.rejected = 4;
    render::VirtualTextureStatisticsReport report;
    report.statistics = &counts;
    report.cleanFrames = 900;
    report.cleanFramesNeeded = 64;
    report.isSettled = true;
    report.pools = Span<const render::VirtualTexturePoolStatistics>(pools, Count);
    report.poolCount = Count + 3;
    render::PostCanvasText canvas;
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 6 + Count + 1);
    CHECK(TextOf(canvas, 1) == "Textures 0, settled (clean feedback 64 of 64 frames)");
    CHECK(TextOf(canvas, 5) == "Dropped 0, evicted 0, not ready 0, no room 4");
    CHECK(TextOf(canvas, 7) == "Pool 1: 128 px tiles, 1 of 32 used (2 locked), mip bias 1.50");
    CHECK(TextOf(canvas, 6 + Count) == "3 more pools");
    for (usize line = 0; line < canvas.Lines().Size(); ++line) {
        CHECK(IsWarning(canvas, line) == (line == 5 || line == 7));
    }
}

TEST(VirtualTextureStatisticsText_SaysWhyThereIsNothing) {
    render::VirtualTextureStatisticsReport report;
    report.isSupported = false;
    render::PostCanvasText canvas;
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 2);
    CHECK(TextOf(canvas, 1) == "Not supported on this device");
    // 셰이더를 열지 못한 것은 장치 탓이 아니다.
    report.hasShaders = false;
    canvas.Clear();
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 2);
    CHECK(TextOf(canvas, 1) == "Not supported on this device");
    report.isSupported = true;
    canvas.Clear();
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 2);
    CHECK(TextOf(canvas, 1) == "The shaders are not available (see the log)");
    // 끈 것을 먼저 적는다.
    report.isEnabled = false;
    canvas.Clear();
    REQUIRE(render::AddVirtualTextureStatisticsText(canvas, Screen, report) == 2);
    CHECK(TextOf(canvas, 1) == "Off (render.virtual_texture.enabled)");
}

// 글자는 모든 가시화 위, upscale 앞이다.
TEST(VirtualTextureStatisticsText_StageOrder) {
    using Stage = render::PostChainStage;
    CHECK(render::PostChainLastStage({.fxaa = true, .overlayText = true}) == Stage::OverlayText);
    CHECK(render::PostChainLastStage({.visualizeReprojection = true, .overlayText = true}) ==
          Stage::OverlayText);
    CHECK(render::PostChainLastStage({.overlayText = true, .upscale = true}) == Stage::Upscale);
}

// 글자의 자리는 시간 방식이 키운 뒤의 크기로 잡는다.
TEST(VirtualTextureStatisticsText_ScreenSizeFollowsUpsampling) {
    render::PostSettings settings;
    settings.temporalUpsampling = false;
    render::PostChainInputs inputs;
    inputs.settings = &settings;
    inputs.renderSize = IntVec2(640, 360);
    const auto widthOf = [&](render::AntiAliasingMethod method) noexcept {
        settings.antiAliasing = method;
        return render::PostChainScreenSize(inputs).x;
    };
    // 출력 크기를 주지 않으면 render 크기 그대로다.
    CHECK(widthOf(render::AntiAliasingMethod::TemporalSuperResolution) == 640);
    inputs.outputSize = IntVec2(1280, 720);
    CHECK(widthOf(render::AntiAliasingMethod::TemporalSuperResolution) == 1280);
    CHECK(widthOf(render::AntiAliasingMethod::Fxaa) == 640);
    CHECK(widthOf(render::AntiAliasingMethod::TemporalAA) == 640);
    settings.temporalUpsampling = true;
    CHECK(widthOf(render::AntiAliasingMethod::TemporalAA) == 1280);
    CHECK(widthOf(render::AntiAliasingMethod::Fxaa) == 640);
}

// 차이가 3을 넘어도 마지막 색이고, level의 색은 여섯마다 되풀이한다. 서로 다른 뜻의 색은 다르다.
TEST(VirtualTextureViewColors_ClampAndRepeat) {
    const auto differs = [](const Vec3& left, const Vec3& right) noexcept {
        return left.x != right.x || left.y != right.y || left.z != right.z;
    };
    const Vec3 unread = render::VirtualTextureUnreadColor();
    CHECK(unread.x == unread.y && unread.y == unread.z);
    CHECK(render::VirtualTextureResidencyColor(0).x == 0.0f);
    CHECK(render::VirtualTextureResidencyColor(0).y == 1.0f);
    CHECK(!differs(render::VirtualTextureResidencyColor(3),
                   render::VirtualTextureResidencyColor(100)));
    for (uint32 first = 0; first < 4; ++first) {
        CHECK(differs(render::VirtualTextureResidencyColor(first), unread));
        for (uint32 second = first + 1; second < 4; ++second) {
            CHECK(differs(render::VirtualTextureResidencyColor(first),
                          render::VirtualTextureResidencyColor(second)));
        }
    }

    constexpr uint32 Count = render::VirtualTextureLevelColorCount;
    for (uint32 first = 0; first < Count; ++first) {
        CHECK(differs(render::VirtualTextureLevelColor(first), unread));
        CHECK(!differs(render::VirtualTextureLevelColor(first),
                       render::VirtualTextureLevelColor(first + Count)));
        for (uint32 second = first + 1; second < Count; ++second) {
            CHECK(differs(render::VirtualTextureLevelColor(first),
                          render::VirtualTextureLevelColor(second)));
        }
    }
}

} // namespace virtual_texture_statistics_text_tests_file
