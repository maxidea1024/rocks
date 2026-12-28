#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/DeviceCaps.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/FrameInterpolation.h>
#include <TestSupport/Test.h>

// 프레임 생성 보간 host의 장치 없는 계약 시험이다(Docs/Design/Renderer 57.5절 FG2): dispatch 수,
// pyramid를 두 번에 나누는 규칙, 작은 크기 거부, 지원 조건, 빈 이력의 놓기. 그림의 값은 Sandbox GPU
// 시험(FrameInterpolationSelfTest)이 본다.
using namespace rocks;

namespace frame_interpolation_tests_file {

namespace {

using render::ComputeGroupCount;
using render::FrameInterpolationPyramidPlan;

constexpr IntVec2 FullHd(1920, 1080);
// SPD 묶음 하나가 맡는 원본의 한 변이다.
constexpr int32 SpdTile = 64;

// 묶음 groups개가 원본 size를 남김없이 덮고 남는 묶음이 없는가다.
bool Covers(uint32 groups, int32 tile, int32 size) noexcept {
    const int32 covered = static_cast<int32>(groups) * tile;
    return covered >= size && covered - tile < size;
}

// 0단의 크기에서 절반씩 줄여 두 변이 모두 1 이하가 되는 단계까지의 수다.
uint32 FullChainLevels(IntVec2 size) noexcept {
    uint32 levels = 1;
    for (int32 longest = math::Max(size.x, size.y); longest > 1; longest /= 2) {
        ++levels;
    }

    return levels;
}

} // namespace

// 1920×1080 창을 1280×720으로 그릴 때의 dispatch 수다(FFX1의 식을 손으로 계산한 값).
TEST(FrameInterpolation_PlanDispatches) {
    auto planned = render::MakeFrameInterpolationPlan(IntVec2(1280, 720), FullHd);
    REQUIRE(planned);
    const render::FrameInterpolationPlan& plan = planned.Value();
    CHECK(plan.flowSize == IntVec2(240, 135));
    CHECK((plan.render == ComputeGroupCount{160, 90, 1}));
    CHECK((plan.window == ComputeGroupCount{240, 135, 1}));
    CHECK((plan.flow == ComputeGroupCount{30, 17, 1}));
    CHECK(plan.motionPyramid.size == IntVec2(640, 360));
    CHECK(plan.motionPyramid.levels == 10);
    CHECK((plan.motionPyramid.first == ComputeGroupCount{20, 12, 1}));
    CHECK(plan.fillPyramid.size == IntVec2(960, 540));
    CHECK(plan.fillPyramid.levels == 10);
    CHECK((plan.fillPyramid.first == ComputeGroupCount{30, 17, 1}));
}

// pyramid는 여섯 단계씩 나눠 만든다. 둘째 dispatch의 원본은 첫째가 쓴 마지막 단계다.
TEST(FrameInterpolation_PyramidSplits) {
    const IntVec2 sizes[] = {IntVec2(64, 64),     IntVec2(65, 127),    IntVec2(127, 64),
                             IntVec2(128, 72),    IntVec2(1366, 768),  FullHd,
                             IntVec2(3440, 1440), IntVec2(3840, 2160), IntVec2(7680, 4320)};
    for (const IntVec2& size : sizes) {
        auto planned = render::MakeFrameInterpolationPlan(size, size);
        REQUIRE(planned);
        const FrameInterpolationPyramidPlan& plan = planned.Value().fillPyramid;
        // 텍스처의 mip 사슬과 단계 수가 같아 만들지 않고 남는 mip이 없다.
        CHECK(plan.levels == FullChainLevels(plan.size));
        CHECK(plan.firstLevels + plan.secondLevels == plan.levels);
        CHECK(plan.firstLevels == math::Min(plan.levels, render::FrameInterpolationPyramidLevels));
        CHECK(plan.secondLevels <= render::FrameInterpolationPyramidLevels);
        CHECK(Covers(plan.first.x, SpdTile, size.x) && Covers(plan.first.y, SpdTile, size.y));
        CHECK(plan.second.IsEmpty() == (plan.secondLevels == 0));
        if (plan.secondLevels != 0) {
            const int32 lastWidth = math::Max(plan.size.x >> 5, 1);
            const int32 lastHeight = math::Max(plan.size.y >> 5, 1);
            CHECK(Covers(plan.second.x, SpdTile, lastWidth) &&
                  Covers(plan.second.y, SpdTile, lastHeight));
        }
    }
}

// 열여섯 배 폭의 그림도 단계 수가 열둘을 넘지 않는다.
TEST(FrameInterpolation_PyramidLevelLimit) {
    auto planned = render::MakeFrameInterpolationPlan(IntVec2(16384, 64), IntVec2(16384, 64));
    REQUIRE(planned);
    CHECK(planned.Value().motionPyramid.levels == 2 * render::FrameInterpolationPyramidLevels);
    CHECK((planned.Value().motionPyramid.second == ComputeGroupCount{4, 1, 1}));
}

// 여러 크기에서 픽셀 pass의 묶음이 렌더·창·흐름 크기를 덮는다. 흐름은 창 ÷ 8의 버림이다.
TEST(FrameInterpolation_PlanCoversEveryPixel) {
    const IntVec2 sizes[] = {IntVec2(64, 64), IntVec2(65, 127), IntVec2(333, 201), FullHd,
                             IntVec2(3440, 1440)};
    constexpr int32 Tile = static_cast<int32>(render::FrameInterpolationTileSize);
    for (const IntVec2& window : sizes) {
        for (const IntVec2& view : sizes) {
            auto planned = render::MakeFrameInterpolationPlan(view, window);
            REQUIRE(planned);
            const render::FrameInterpolationPlan& plan = planned.Value();
            CHECK(Covers(plan.render.x, Tile, view.x) && Covers(plan.render.y, Tile, view.y));
            CHECK(Covers(plan.window.x, Tile, window.x) && Covers(plan.window.y, Tile, window.y));
            CHECK(plan.flowSize == IntVec2(window.x / 8, window.y / 8));
            CHECK(Covers(plan.flow.x, Tile, plan.flowSize.x) &&
                  Covers(plan.flow.y, Tile, plan.flowSize.y));
        }
    }
}

// 창은 optical flow의 최소 크기, 렌더 크기는 묶음 하나보다 작을 수 없다.
TEST(FrameInterpolation_PlanRejectsSmallSizes) {
    const IntVec2 smallest(render::FrameInterpolationMinimumRenderSize,
                           render::FrameInterpolationMinimumRenderSize);
    CHECK(render::MakeFrameInterpolationPlan(smallest, IntVec2(64, 64)));
    for (const IntVec2& view : {IntVec2(7, 720), IntVec2(1280, 7), IntVec2(0, 0)}) {
        auto planned = render::MakeFrameInterpolationPlan(view, FullHd);
        REQUIRE(!planned);
        CHECK(planned.Error() == ErrorCode::InvalidArgument);
    }

    for (const IntVec2& window : {IntVec2(63, 1080), IntVec2(1920, 63), IntVec2(-64, 64)}) {
        auto planned = render::MakeFrameInterpolationPlan(FullHd, window);
        REQUIRE(!planned);
        CHECK(planned.Error() == ErrorCode::InvalidArgument);
    }
}

// 장치 능력이 모두 있어도 열지 않은 셰이더 집합이면 지원이 아니다.
TEST(FrameInterpolation_NeedsShaders) {
    SystemAllocator allocator;
    graphics::DeviceCaps caps;
    caps.features.computeShaders = true;
    caps.features.storageImageExtendedFormats = true;
    caps.features.textureViewRanges = true;
    render::ShaderSetDesc desc;
    desc.allocator = &allocator;
    render::ShaderSet closed(desc);
    CHECK(!render::FrameInterpolation::IsSupported(caps, closed));
}

// 텍스처를 갖지 않은 이력은 놓아도 반납할 것이 없다.
TEST(FrameInterpolation_EmptyHistory) {
    SystemAllocator allocator;
    render::FrameGenerationHistory history(allocator);
    CHECK(history.IsEmpty());
    history.Release();
    Array<render::RenderHandle> retired(allocator);
    history.TakeRetiredHandles(retired);
    CHECK(retired.Size() == 0);
    CHECK(history.IsEmpty());
}

} // namespace frame_interpolation_tests_file
