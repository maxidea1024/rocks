#include <Core/Memory/SystemAllocator.h>
#include <Renderer/SubsurfaceTiles.h>
#include <TestSupport/Test.h>

// RS9b3a 시험이다(Docs/Design/Renderer 32.8.3절): 산란 viewport(UE GetDownscaledViewport — 홀수
// extent·0이 아닌 원점), 타일 차원, 블록 안 Z-order(UE ZOrder2D), 12비트 묶음, 결정적 목록
// 순서(블록 행 우선·블록 안 Z-order, 종류별)와 중심 표본 CDF(UE 식을 옮긴 Python 기준 값 —
// Docs 32.8.3절 golden).
using namespace rocks;

namespace subsurface_tiles_tests_file {

// Python 기준 값(UE CalculateBurleyScale·CalculateCenterSampleRadiusInMM·CalculateCenterSampleCdf를
// 그대로 옮김)과의 허용이다(인코딩 배율이 float 상수 0.02f·0.002f라 Python 십진값과 상대 1e-8쯤
// 다르다).
constexpr double CdfTolerance = 1.0e-6;

TEST(Renderer_SubsurfaceViewportHalvesWithRoundUp) {
    const render::SubsurfaceViewport full =
        render::ComputeSubsurfaceViewport(IntVec2(3, 5), IntVec2(101, 77), IntVec2(110, 90), false);
    CHECK(full.rectMin == IntVec2(3, 5) && full.rectSize == IntVec2(101, 77) &&
          full.extent == IntVec2(110, 90));
    // HalfRes(UE GetDownscaledRect): min ⌊3/2⌋ = 1·⌊5/2⌋ = 2, max ⌈104/2⌉ = 52·⌈82/2⌉ = 41, extent
    // ⌈110/2⌉·⌈90/2⌉.
    const render::SubsurfaceViewport half =
        render::ComputeSubsurfaceViewport(IntVec2(3, 5), IntVec2(101, 77), IntVec2(110, 90), true);
    CHECK(half.rectMin == IntVec2(1, 2));
    CHECK(half.rectSize == IntVec2(51, 39));
    CHECK(half.extent == IntVec2(55, 45));
    // 타일 차원 ⌈51/8⌉·⌈39/8⌉.
    CHECK(render::SubsurfaceTileDimension(half) == IntVec2(7, 5));
}

TEST(Renderer_SubsurfaceTileZOrderAndPacking) {
    CHECK(render::SubsurfaceTileZOrder(0) == IntVec2(0, 0));
    CHECK(render::SubsurfaceTileZOrder(1) == IntVec2(1, 0));
    CHECK(render::SubsurfaceTileZOrder(2) == IntVec2(0, 1));
    CHECK(render::SubsurfaceTileZOrder(3) == IntVec2(1, 1));
    CHECK(render::SubsurfaceTileZOrder(4) == IntVec2(2, 0));
    CHECK(render::SubsurfaceTileZOrder(8) == IntVec2(0, 2));
    CHECK(render::SubsurfaceTileZOrder(63) == IntVec2(7, 7));
    CHECK(render::PackSubsurfaceTileCoord(9, 2) == (9u | (2u << 12)));
    CHECK(render::PackSubsurfaceTileCoord(4095, 4095) == 0xFFFFFFu);
}

TEST(Renderer_SubsurfaceTileListsFollowBlockAndZOrder) {
    // 타일 10 × 3(블록 2 × 1): (0, 0) 산란·passthrough, (1, 1) 산란, (9, 0) 산란, (8, 2) 산란, (5,
    // 0) 산란 아님(passthrough 비트만 — 무시).
    const IntVec2 dimension(10, 3);
    uint32 flags[30] = {};
    const auto at = [&](int32 x, int32 y) noexcept -> uint32& {
        return flags[y * dimension.x + x];
    };
    at(0, 0) = render::SubsurfaceTileScatterBit | render::SubsurfaceTilePassthroughBit;
    at(1, 1) = render::SubsurfaceTileScatterBit;
    at(9, 0) = render::SubsurfaceTileScatterBit;
    at(8, 2) = render::SubsurfaceTileScatterBit;
    at(5, 0) = render::SubsurfaceTilePassthroughBit;
    SystemAllocator allocator;
    render::SubsurfaceTileLists lists(allocator);
    REQUIRE(render::BuildSubsurfaceTileLists(Span<const uint32>(flags, 30), dimension, lists));
    const usize tiles = 30;
    REQUIRE(lists.lists.Size() == tiles * render::SubsurfaceTileKinds);
    CHECK(lists.counts[render::SubsurfaceTileKindAfis] == 0);
    CHECK(lists.counts[render::SubsurfaceTileKindSeparable] == 0);
    REQUIRE(lists.counts[render::SubsurfaceTileKindPassthrough] == 1);
    REQUIRE(lists.counts[render::SubsurfaceTileKindAllNonPassthrough] == 3);
    REQUIRE(lists.counts[render::SubsurfaceTileKindAll] == 4);
    // 블록 0: Z-order 0 = (0, 0), 3 = (1, 1). 블록 1: (9, 0) = 안 번호 1, (8, 2) = 안 번호 8.
    const uint32 all[] = {
        render::PackSubsurfaceTileCoord(0, 0), render::PackSubsurfaceTileCoord(1, 1),
        render::PackSubsurfaceTileCoord(9, 0), render::PackSubsurfaceTileCoord(8, 2)};
    for (usize index = 0; index < 4; ++index) {
        CHECK(lists.lists[render::SubsurfaceTileKindAll * tiles + index] == all[index]);
    }

    CHECK(lists.lists[render::SubsurfaceTileKindPassthrough * tiles] == all[0]);
    for (usize index = 0; index < 3; ++index) {
        CHECK(lists.lists[render::SubsurfaceTileKindAllNonPassthrough * tiles + index] ==
              all[index + 1]);
    }

    // 크기가 타일 수와 다르면 거부한다.
    CHECK(
        render::BuildSubsurfaceTileLists(Span<const uint32>(flags, 29), dimension, lists).Error() ==
        ErrorCode::InvalidArgument);
}

TEST(Renderer_SubsurfaceCenterSampleCdfMatchesUe) {
    struct Case {
        double tintA;
        double dmfpA;
        double albedoA;
        double opacity;
        double depth;
        double projection00;
        double scale;
        Vec2d viewport;
        Vec2d extent;
        double expected;
    };
    const Case cases[] = {
        {0.02, 0.6, 0.7, 1.0, 400.0, 1.0, 1.0, Vec2d(256.0, 256.0), Vec2d(256.0, 256.0),
         0.027476129817461392},
        {0.02, 0.6, 0.7, 0.5, 2000.0, 1.0, 1.0, Vec2d(128.0, 128.0), Vec2d(128.0, 128.0),
         0.40200606341023215},
        {0.1, 0.25, 0.4, 1.0, 150.0, 1.5, 0.8, Vec2d(960.0, 540.0), Vec2d(961.0, 541.0),
         0.0007293120763351979},
    };
    for (const Case& value : cases) {
        const render::SubsurfaceBurleyParameters parameters =
            render::MakeSubsurfaceBurleyParameters(
                Vec4d(0.0, 0.0, 0.0, value.tintA), Vec4d(0.0, 0.0, 0.0, value.albedoA),
                Vec4d(0.0, 0.0, 0.0, value.dmfpA), value.opacity);
        const double sssScaleX = render::SubsurfaceScaleX(value.projection00, value.scale);
        const double cdf = render::SubsurfaceCenterSampleCdf(parameters, value.depth, sssScaleX,
                                                             value.viewport, value.extent);
        CHECK(math::Abs(cdf - value.expected) <= CdfTolerance);
        CHECK(render::IsEffectiveSubsurface(parameters, value.depth, sssScaleX, value.viewport,
                                            value.extent, value.expected + 1.0e-6));
        CHECK(!render::IsEffectiveSubsurface(parameters, value.depth, sssScaleX, value.viewport,
                                             value.extent, value.expected - 1.0e-6));
    }

    // 깊이 0 이하와 opacity 0(CDF 1)은 효과 있는 산란이 아니다.
    const render::SubsurfaceBurleyParameters zeroOpacity = render::MakeSubsurfaceBurleyParameters(
        Vec4d(0.0, 0.0, 0.0, 0.02), Vec4d(0.0, 0.0, 0.0, 0.7), Vec4d(0.0, 0.0, 0.0, 0.6), 0.0);
    CHECK(!render::IsEffectiveSubsurface(zeroOpacity, 400.0, 0.1, Vec2d(256.0, 256.0),
                                         Vec2d(256.0, 256.0), 1.0));
    const render::SubsurfaceBurleyParameters full = render::MakeSubsurfaceBurleyParameters(
        Vec4d(0.0, 0.0, 0.0, 0.02), Vec4d(0.0, 0.0, 0.0, 0.7), Vec4d(0.0, 0.0, 0.0, 0.6), 1.0);
    CHECK(!render::IsEffectiveSubsurface(full, 0.0, 0.1, Vec2d(256.0, 256.0), Vec2d(256.0, 256.0),
                                         1.0));
}

} // namespace subsurface_tiles_tests_file
