#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteRasterArgsGpu.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteViewOutput;
struct SceneGpuFrame;

// 고른 Polyte cluster를 모두 다시 그려 픽셀을 덮는 삼각형과 voxel brick을
// 센다(Docs/Design/Polyte 6.5.1절). 시각화가 Overdraw를 볼 때만 부른다. PolyteVisualizeGpu가 하나를
// 갖는다.
//
// 사용 예:
//   auto counts = overdraw.AddPass(frame, drawn, pages, sections);   // R16Float, view 크기
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteOverdrawGpu {
public:
    explicit PolyteOverdrawGpu(Allocator& allocator) noexcept;
    PolyteOverdrawGpu(const PolyteOverdrawGpu&) = delete;
    PolyteOverdrawGpu& operator=(const PolyteOverdrawGpu&) = delete;

    // 엔진 셰이더에서 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shader_.map != nullptr;
    }

    // drawn은 그 화면의 마지막 culling 단계까지 끝난 결과다. pages는 PolyteBinding의 page,
    // sections는 섹션 상태 표다. 오류: 입력이 모자라거나 drawn이 비었으면 InvalidArgument,
    // 할당·그래프·파이프라인 오류.
    Result<GraphTexture> AddPass(const SceneGpuFrame& frame, const PolyteViewOutput& drawn,
                                 GraphBufferView pages, GraphBufferView sections) const noexcept;

private:
    Allocator* allocator_;
    PolyteRasterArgsGpu arguments_;
    // 삼각형과, brick의 화면 사각형이다(10.6.3절).
    PostShaderPass shader_;
    uint32 vertexEntry_ = NoShaderSetEntry;
    PostShaderPass voxelShader_;
    uint32 voxelVertexEntry_ = NoShaderSetEntry;
};

} // namespace rocks::render
