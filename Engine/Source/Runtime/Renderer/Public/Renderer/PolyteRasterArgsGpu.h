#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteCullOutput;
struct SceneGpuFrame;

// 이번 단계에 고른 cluster 수로 간접 인자를 만든다(Docs/Design/Polyte 5.5.4절). 배치는
// Shared/PolyteVisibilityLayout.h의 래스터 인자다. 래스터(PolyteRasterGpu)와 cluster 목록
// (PolyteMaterialClusterGpu)이 읽는다.
//
// 사용 예: auto arguments = args.AddArguments(frame, culled);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteRasterArgsGpu {
public:
    // 엔진 셰이더에서 CS를 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(Allocator& allocator, ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return pass_.map != nullptr;
    }

    // culling의 단계(Main이나 Post) 바로 뒤에 부른다. 오류: 셰이더가 없거나 culled가 비었으면
    // InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<GraphBuffer> AddArguments(const SceneGpuFrame& frame,
                                     const PolyteCullOutput& culled) const noexcept;

private:
    PostShaderPass pass_;
};

} // namespace rocks::render
