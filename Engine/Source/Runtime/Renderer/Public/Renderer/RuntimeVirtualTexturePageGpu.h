#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/VirtualTextureEnums.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PassFailureStreak.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RuntimeVirtualTexturePageGrid.h>
#include <Renderer/RuntimeVirtualTexturePageTargets.h>
#include <Renderer/VirtualTextureProducer.h>

namespace rocks::render {

class GraphPassAccesses;
class PipelineCache;
class RenderGraph;
class ShaderSet;
struct RuntimeVirtualTextureShape;

// 페이지들을 그리는 중간 텍스처다.
struct RuntimeVirtualTexturePageTextures {
    // 그리는 pass의 색 target으로 선언한다. 칸마다 지우지 않고 한 번에 지운다. clear가 거짓이면
    // (에셋의 clearTextures) 그 전의 내용은 정해지지 않는다.
    ROCKS_RENDERER_API void Declare(GraphPassAccesses& accesses, bool clear) const noexcept;

    RuntimeVirtualTexturePageGrid grid;
    RuntimeVirtualTexturePageTargets targets;
    GraphTexture textures[RuntimeVirtualTextureMaxTargets];
};

// 그린 페이지를 풀에 넣는 pass들이다(Docs/Design/VirtualTexture 6.5절 — UE
// RuntimeVirtualTexture::RenderPages의 압축과 복사). 압축하는 풀은 블록으로 만들고, 압축하지 않는
// 풀은 채널을 묶어야 하는 종류만 모은 뒤, 타일마다 풀의 자리로 복사한다.
//
// 사용 예(페이지의 묶음마다):
//   auto textures = RuntimeVirtualTexturePageGpu::CreateTextures(graph, grid, targets);
//   textures.Value().Declare(accesses, values.clearTextures);
//   graph.AddPass(...);   // grid.Origin(i)에 pages[i]를 그린다
//   pageGpu.AddStorePasses(cache, shape, context, textures.Value(), pages);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RuntimeVirtualTexturePageGpu {
public:
    explicit RuntimeVirtualTexturePageGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    RuntimeVirtualTexturePageGpu(const RuntimeVirtualTexturePageGpu&) = delete;
    RuntimeVirtualTexturePageGpu& operator=(const RuntimeVirtualTexturePageGpu&) = delete;

    // 셰이더를 이 집합에서 연다. 열었던 것은 버린다. 셰이더는 그 종류를 처음 쓸 때 연다. 장치마다
    // 없는 압축 방식이 있어 미리 모두 열지 않는다. shaders는 다음 SetShaders나 Close까지 산다.
    void SetShaders(ShaderSet& shaders) noexcept;

    // 셰이더와 집합을 놓는다. 다음 SetShaders까지 모든 함수가 NotReady다.
    void Close() noexcept;

    // shape의 타일을 넣는 데 쓸 셰이더와 파이프라인을 연다. 이미 열었거나 셰이더가 필요 없는 배치면
    // 바로 성공한다. 집합에 없는 셰이더와 장치가 거부한 파이프라인은 한 번 Error를 남기고 다음
    // SetShaders까지 같은 오류를 돌려준다. 오류: SetShaders 전 NotReady, 셰이더가 없음 NotFound,
    // 파이프라인의 오류, 할당 실패.
    Result<void> Open(PipelineCache& cache, const RuntimeVirtualTextureShape& shape) noexcept;

    // Open(shape)이 성공했는가다. 셰이더가 필요 없는 배치면 늘 참이다.
    bool IsOpen(const RuntimeVirtualTextureShape& shape) const noexcept;

    // grid의 크기로 target들을 만든다. grid가 비었으면 InvalidArgument다.
    static Result<RuntimeVirtualTexturePageTextures>
    CreateTextures(RenderGraph& graph, const RuntimeVirtualTexturePageGrid& grid,
                   const RuntimeVirtualTexturePageTargets& targets) noexcept;

    // textures의 앞 칸부터 pages.Size()개를 context의 풀에 넣는다. 칸의 번호가 pages의 번호다.
    // 오류: SetShaders 전 NotReady, 페이지가 없거나 격자보다 많음과 풀의 layer 수가 다름
    // InvalidArgument, 셰이더가 없음 NotFound, 그래프와 파이프라인의 오류.
    Result<void> AddStorePasses(PipelineCache& cache, const RuntimeVirtualTextureShape& shape,
                                const VirtualTextureProduceContext& context,
                                const RuntimeVirtualTexturePageTextures& textures,
                                Span<const VirtualTexturePageTarget> pages) noexcept;

    // 끝난 그래프에서 자원을 묶지 못해 건너뛴 압축과 정리의 수다. 읽으면 0이 된다. 0이 아니면 그
    // 그래프가 풀에 넣은 타일을 믿지 않는다. 프레임마다 이어지면 Error는 처음 한 번만 남는다.
    uint32 TakeFailures() noexcept;

private:
    // 여는 데 실패한 까닭을 적어 프레임마다 다시 열지 않는다. 할당 실패는 적지 않는다.
    struct StoreShader {
        PostShaderPass pass;
        // 파이프라인까지 만들어 봤다.
        bool isOpen = false;
        ErrorCode error = ErrorCode::None;
    };

    // shape의 타일을 넣는 셰이더를 연다. 필요 없으면 null이다.
    Result<StoreShader*> StoreShaderFor(const RuntimeVirtualTextureShape& shape) noexcept;

    // 풀로 복사할 원본이다. blockSide는 texel 하나가 덮는 타일의 texel 수다.
    struct Sources {
        GraphTexture layers[VirtualTextureMaxLayers];
        int32 blockSide = 1;
    };

    Result<void> Compress(PipelineCache& cache, RenderGraph& graph, const PostShaderPass& shader,
                          const RuntimeVirtualTextureShape& shape,
                          const RuntimeVirtualTexturePageTextures& textures, IntVec2 used,
                          Sources& out) noexcept;
    Result<void> Pack(PipelineCache& cache, RenderGraph& graph, const PostShaderPass& shader,
                      const RuntimeVirtualTextureShape& shape,
                      const RuntimeVirtualTexturePageTextures& textures, IntVec2 used,
                      Sources& out) noexcept;

    Allocator* allocator_;
    ShaderSet* shaders_ = nullptr;
    // 종류마다 BC 압축, ETC 압축, 정리의 순서다.
    StoreShader store_[VirtualTextureContentCount * 3];
    PassFailureStreak failures_;
};

} // namespace rocks::render
