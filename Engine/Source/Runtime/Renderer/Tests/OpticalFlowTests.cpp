#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Graphics/DeviceCaps.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/OpticalFlow.h>
#include <TestSupport/Test.h>

// optical flow host의 장치 없는 계약 시험이다(Docs/Design/Renderer 57.5절 FG1b): 단계의 크기와
// dispatch 수, 작은 창 거부, 지원 조건, 빈 이력의 놓기. 움직임의 값은 Sandbox GPU 시험
// (OpticalFlowSelfTest)이 본다.
using namespace rocks;

namespace optical_flow_tests_file {

namespace {

using render::ComputeGroupCount;

constexpr IntVec2 FullHd(1920, 1080);

// 단계 level에서 count개 블록을 group개씩 덮고 남기지 않는가다.
bool Covers(uint32 groups, uint32 group, int32 count) noexcept {
    const uint32 wanted = static_cast<uint32>(count);
    return groups * group >= wanted && (groups - 1) * group < wanted;
}

} // namespace

// 1920×1080의 단계 크기다. FFX1처럼 단계마다 올림이라 6단계의 세로는 3이다.
TEST(OpticalFlow_PlanLevelSizes) {
    auto planned = render::MakeOpticalFlowPlan(FullHd);
    REQUIRE(planned);
    const IntVec2 expected[render::OpticalFlowLevelCount] = {
        IntVec2(240, 135), IntVec2(120, 68), IntVec2(60, 34), IntVec2(30, 17),
        IntVec2(15, 9),    IntVec2(8, 5),    IntVec2(4, 3)};
    for (uint32 level = 0; level < render::OpticalFlowLevelCount; ++level) {
        CHECK(planned.Value().flowSize[level] == expected[level]);
    }
}

// 1920×1080의 dispatch 수다(FFX1 ffx_opticalflow.cpp의 식을 손으로 계산한 값).
TEST(OpticalFlow_PlanDispatches) {
    auto planned = render::MakeOpticalFlowPlan(FullHd);
    REQUIRE(planned);
    const render::OpticalFlowPlan& plan = planned.Value();
    CHECK((plan.luma == ComputeGroupCount{60, 34, 1}));
    CHECK((plan.pyramid == ComputeGroupCount{30, 17, 1}));
    // 가로 1920 ÷ 4 ÷ 3 = 160 thread, 묶음 32.
    CHECK((plan.histogram == ComputeGroupCount{5, 16, 9}));
    CHECK((plan.sceneChange == ComputeGroupCount{9, 3, 1}));
    CHECK((plan.search[0] == ComputeGroupCount{120, 68, 1}));
    CHECK((plan.filter[0] == ComputeGroupCount{15, 34, 1}));
    CHECK(plan.upscale[0].IsEmpty());
    CHECK((plan.upscale[1] == ComputeGroupCount{60, 34, 1}));
    CHECK((plan.search[6] == ComputeGroupCount{2, 2, 1}));
    CHECK((plan.upscale[6] == ComputeGroupCount{2, 2, 1}));
}

// 여러 크기에서 모든 단계의 모든 블록을 검색·거르기·늘리기가 쓴다(FFX1은 luma 크기로 세어 높이
// 1080의 6단계 마지막 줄을 검색하지 않는다 — 개정 822).
TEST(OpticalFlow_PlanCoversEveryBlock) {
    const IntVec2 sizes[] = {
        IntVec2(64, 64),     IntVec2(65, 127),    IntVec2(1280, 720),  FullHd,
        IntVec2(2560, 1440), IntVec2(3440, 1440), IntVec2(3840, 2160), IntVec2(1366, 768)};
    for (const IntVec2& size : sizes) {
        auto planned = render::MakeOpticalFlowPlan(size);
        REQUIRE(planned);
        const render::OpticalFlowPlan& plan = planned.Value();
        CHECK(Covers(plan.luma.x, render::OpticalFlowLumaGroupPixels, size.x));
        CHECK(Covers(plan.luma.y, render::OpticalFlowLumaGroupPixels, size.y));
        CHECK(!plan.histogram.IsEmpty());
        for (uint32 level = 0; level < render::OpticalFlowLevelCount; ++level) {
            const IntVec2 flow = plan.flowSize[level];
            // 이 단계의 움직임은 이 단계의 luma를 모두 덮는다.
            CHECK(flow.x * 8 >= (size.x >> level) && flow.y * 8 >= (size.y >> level));
            CHECK(Covers(plan.search[level].x, render::OpticalFlowSearchGroupBlocks, flow.x));
            CHECK(Covers(plan.search[level].y, render::OpticalFlowSearchGroupBlocks, flow.y));
            CHECK(Covers(plan.filter[level].x, render::OpticalFlowFilterGroupX, flow.x));
            CHECK(Covers(plan.filter[level].y, render::OpticalFlowFilterGroupY, flow.y));
            if (level != 0) {
                const IntVec2 next = plan.flowSize[level - 1];
                CHECK(Covers(plan.upscale[level].x, render::OpticalFlowUpscaleGroup, next.x));
                CHECK(Covers(plan.upscale[level].y, render::OpticalFlowUpscaleGroup, next.y));
            }
        }
    }
}

// 한 변이 64보다 작으면 pyramid 일곱 단이 없다.
TEST(OpticalFlow_PlanRejectsSmallWindows) {
    for (const IntVec2& size :
         {IntVec2(63, 1080), IntVec2(1920, 63), IntVec2(0, 0), IntVec2(-64, 64)}) {
        auto planned = render::MakeOpticalFlowPlan(size);
        REQUIRE(!planned);
        CHECK(planned.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(render::MakeOpticalFlowPlan(IntVec2(64, 64)));
}

// 장치 능력이 모두 있어도 열지 않은 셰이더 집합이면 지원이 아니다.
TEST(OpticalFlow_NeedsShaders) {
    SystemAllocator allocator;
    graphics::DeviceCaps caps;
    caps.features.computeShaders = true;
    caps.features.storageImageExtendedFormats = true;
    caps.features.textureViewRanges = true;
    render::ShaderSetDesc desc;
    desc.allocator = &allocator;
    render::ShaderSet closed(desc);
    CHECK(!render::OpticalFlow::IsSupported(caps, closed));
}

// 텍스처를 갖지 않은 이력은 놓아도 반납할 것이 없다.
TEST(OpticalFlow_EmptyHistory) {
    SystemAllocator allocator;
    render::OpticalFlowHistory history(allocator);
    CHECK(history.IsEmpty());
    history.Release();
    Array<render::RenderHandle> retired(allocator);
    history.TakeRetiredHandles(retired);
    CHECK(retired.Size() == 0);
    CHECK(history.IsEmpty());
}

} // namespace optical_flow_tests_file
