#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteVisualizeInputs;
struct SceneGpuFrame;

// 보통 메시로 그린 인스턴스의 픽셀에 이유의 색을 칠한다(Docs/Design/Polyte 6.5.2절).
// PolyteVisualizeGpu가 하나를 갖고, 화면을 칠한 뒤 그 위에 부른다.
//
// 사용 예: (void)fallback.AddPass(frame, inputs, visibility);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteFallbackGpu {
public:
    explicit PolyteFallbackGpu(Allocator& allocator) noexcept;
    PolyteFallbackGpu(const PolyteFallbackGpu&) = delete;
    PolyteFallbackGpu& operator=(const PolyteFallbackGpu&) = delete;

    // 엔진 셰이더에서 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shader_.map != nullptr;
    }

    // inputs.fallbacks의 상자를 inputs.target에 이어 그린다. 상자가 없으면 무동작이다. visibility는
    // 화면의 visibility buffer이고, 그린 것이 없으면 0으로 찬 어떤 크기의 것이어도 된다. 오류:
    // 입력이 모자라면 InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<void> AddPass(const SceneGpuFrame& frame, const PolyteVisualizeInputs& inputs,
                         GraphTextureView visibility) const noexcept;

private:
    Allocator* allocator_;
    PostShaderPass shader_;
    uint32 vertexEntry_ = NoShaderSetEntry;
};

} // namespace rocks::render
