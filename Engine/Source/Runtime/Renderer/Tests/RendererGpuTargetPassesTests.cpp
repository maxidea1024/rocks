#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "VirtualShadowGpuBench.h"

#include <RenderGraph/RenderTargetPasses.h>
#include <TestSupport/Test.h>

// 다른 모듈이 render target에 그리는 요청(Docs/Design/ScreenCanvas 7장)을 렌더 lane 없이 도는
// 장면의 시험이다. 그린 픽셀은 Sandbox의 화면이 본다.
using namespace rocks;
using namespace rocks::render;

namespace renderer_gpu_target_passes_tests_file {

class CountingPasses final : public RenderTargetPasses {
public:
    explicit CountingPasses(uint32& calls) noexcept : calls_(calls) {
    }

    Result<void> AddPasses(const RenderTargetPassContext&) const noexcept override {
        ++calls_;
        return Result<void>::Success();
    }

private:
    uint32& calls_;
};

} // namespace renderer_gpu_target_passes_tests_file

// lane을 주지 않은 호스트에서는 부르지 않고 한 번만 알린다. 나머지 장면은 그대로 그린다.
TEST(Renderer_TargetPassesNeedTheLane) {
    using namespace renderer_gpu_target_passes_tests_file;
    texture_cache_test::LogErrorCapture logs("Renderer");
    REQUIRE(logs.started);
    renderer_gpu_virtual_shadow_tests::HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
    const uint32 before = logs.Errors();
    const usize passCount = heap.bench->passes.Size();
    uint32 calls = 0;
    const CountingPasses passes(calls);
    RenderTargetDrawRequest request;
    request.number = 1;
    request.kind = RenderTargetDrawKind::Passes;
    request.target.texture = RenderTextureRef{SlotHandle{5, 1}};
    request.target.format = graphics::PixelFormat::RGBA16Float;
    request.target.width = 8;
    request.target.height = 4;
    request.passes = &passes;
    heap.bench->targetDraws.requests = Span<const RenderTargetDrawRequest>(&request, 1);
    heap.bench->targetDraws.oldestLive = request.number;
    REQUIRE(heap.bench->Frame());
    CHECK(calls == 0 && logs.Errors() == before + 1);
    CHECK(heap.bench->passes.Size() == passCount);
    request.number = 2;
    heap.bench->targetDraws.oldestLive = request.number;
    REQUIRE(heap.bench->Frame());
    CHECK(calls == 0 && logs.Errors() == before + 1);
}
