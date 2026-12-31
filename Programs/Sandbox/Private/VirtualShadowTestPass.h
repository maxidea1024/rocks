#pragma once

#include "PolyteTestRenderer.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>

#if SANDBOX_POLYTE_BUILD
namespace sandbox {

// 그리는 pass 하나가 그리기마다 묶는 값이다. 그래프가 끝날 때까지 산다.
struct VirtualShadowTestPassValues {
    const rocks::render::SharedConstantSlotMap* slotMap = nullptr;
    const rocks::render::ShaderResourceMap* meshMap = nullptr;
    const rocks::render::ShaderResourceMap* poolMap = nullptr;
    const rocks::render::SharedConstantBindings* bindings = nullptr;
    rocks::render::MeshPassParameters* mesh = nullptr;
    rocks::render::VirtualShadowDrawParameters* pool = nullptr;
    rocks::render::VirtualShadowMeshList list;
    // 그리기마다 하나인 창 크기 셋에서, 이 그리기가 실패하면 센다.
    rocks::uint32* failures = nullptr;
};

// 머티리얼이 없는 메시를 가상 그림자의 풀에 그리는 pass(VirtualShadowDepthVertex·Pixel)의 공통
// 부분이다. 정점 입력마다 하나를 연다.
//
// 사용 예:
//   ok = pass.Open(shaders, render::StaticMeshVertexInputName.hash);
//   auto pipeline = pass.FindPipeline(cache, attributes, streams, render::BackFaceCull());
//   ok = pass.MakeValues(graph, pages, list, scene, stage.Bindings(), values);
//   // values.mesh에 정점 입력이 더 읽는 자원을 채우고, accesses에 그 자원을 더한다.
//   pass.Declare(accesses, pages, values);
//   // 실행 중: 창 크기마다 SetWindow, 그리기마다 Bind 뒤 DrawIndexedIndirect.
class VirtualShadowTestPass {
public:
    // log는 이것보다 오래 산다.
    VirtualShadowTestPass(PolyteTestLog& log, rocks::Allocator& allocator) noexcept
        : test_(log), allocator_(allocator) {
    }

    bool Open(rocks::render::ShaderSet& shaders, rocks::uint64 vertexInput) noexcept;

    const rocks::shader::ShaderBindingLayout& VertexLayout() const noexcept {
        return *vertexLayout_;
    }

    rocks::Result<rocks::graphics::PipelineHandle>
    FindPipeline(rocks::render::PipelineCache& cache,
                 rocks::Span<const rocks::graphics::VertexAttribute> attributes,
                 rocks::Span<const rocks::graphics::VertexStream> streams,
                 const rocks::graphics::RasterState& raster) const noexcept;

    // scene은 GPU Scene이다.
    bool MakeValues(rocks::render::RenderGraph& graph,
                    const rocks::render::VirtualShadowPageBuffers& pages,
                    const rocks::render::VirtualShadowMeshList& list,
                    rocks::render::GraphBufferView scene,
                    const rocks::render::SharedConstantBindings& bindings,
                    VirtualShadowTestPassValues& out) const noexcept;

    // 대상이 없는 pass의 크기와 MakeValues가 채운 자원의 접근을 적는다.
    static void Declare(rocks::render::GraphPassAccesses& accesses,
                        const VirtualShadowTestPassValues& values) noexcept;

    // size번째 창(작은 것부터)의 viewport와 scissor를 건다.
    static void SetWindow(rocks::graphics::CommandContext& commands, rocks::uint32 size) noexcept;

    // 파이프라인을 건 뒤에 부른다. drawFlags에는 slot(그리기 번호 × 3 + 창 크기)을 더한다. 거짓이면
    // 이 그리기를 건너뛴다.
    static bool Bind(rocks::render::GraphPassContext& pass,
                     const VirtualShadowTestPassValues& values, rocks::uint32 slot,
                     rocks::render::MeshDrawConstants constants) noexcept;

private:
    PolyteTestLog& test_;
    rocks::Allocator& allocator_;
    rocks::render::ShaderSet* shaders_ = nullptr;
    const rocks::shader::ShaderBindingLayout* vertexLayout_ = nullptr;
    rocks::uint32 vertexEntry_ = 0;
    rocks::uint32 pixelEntry_ = 0;
    rocks::render::SharedConstantSlotMap slotMap_;
    rocks::UniquePtr<rocks::render::ShaderResourceMap> meshMap_;
    rocks::UniquePtr<rocks::render::ShaderResourceMap> poolMap_;
};

} // namespace sandbox
#endif
