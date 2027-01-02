#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ResourceParameters/SamplerOverride.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 후처리 pass들이 같이 쓰는 셰이더 열기와 텍스처 만들기다(Docs/Design/Renderer 51장).
namespace rocks::render::post_pass {

// CS group의 한 변(thread)이다.
inline constexpr uint32 GroupSide = 8;
// 사각형을 instance로 묶어 그릴 때 instance 하나의 사각형 수와 index 수다.
inline constexpr uint32 QuadsPerInstance = 16;
inline constexpr uint32 QuadIndexCount = 6;
inline constexpr uint32 InstanceIndexCount = QuadIndexCount * QuadsPerInstance;

// CS 하나와 그 자원 map을 연다. slot은 셰이더의 바인딩 layout에서 나온다(ComputePipelineState.h).
Result<PostShaderPass> OpenPass(Allocator& allocator, ShaderSet& shaders,
                                const shader::ShaderTypeName& type, uint32 permutation,
                                const shader::ShaderParameterLayout& layout) noexcept;

// PS 하나와 그 자원 map을 연다. vertexEntry의 자원도 같은 map에 넣는다. names는 그릴 때
// 파이프라인에 주는 이름 표다. vertexEntry가 NoShaderSetEntry면 type은 CS이고 names를 쓰지 않는다.
Result<PostShaderPass> OpenPass(Allocator& allocator, ShaderSet& shaders,
                                const shader::ShaderTypeName& type, uint32 permutation,
                                const shader::ShaderParameterLayout& layout,
                                const graphics::PipelineBindingNames& names,
                                uint32 vertexEntry) noexcept;

// CS의 퍼뮤테이션 0 … Count − 1을 모두 연다.
template <usize Count>
Result<void>
OpenPasses(Allocator& allocator, ShaderSet& shaders, const shader::ShaderTypeName& type,
           const shader::ShaderParameterLayout& layout, PostShaderPass (&passes)[Count]) noexcept {
    for (usize permutation = 0; permutation < Count; ++permutation) {
        auto pass = OpenPass(allocator, shaders, type, static_cast<uint32>(permutation), layout);
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        passes[permutation] = Move(pass.Value());
    }

    return Result<void>::Success();
}

// CS가 쓰는 텍스처와 그 쓰기 view다.
struct PassTarget {
    GraphTexture texture;
    GraphTextureView write;
};

// 밉 하나의 view다.
ROCKS_RENDERER_API Result<GraphTextureView> CreateMipView(RenderGraph& graph, GraphTexture texture,
                                                          uint32 mip,
                                                          graphics::ViewAccess access) noexcept;

// drawn이 참이면 뒤에서 그리기 대상으로도 쓴다.
ROCKS_RENDERER_API Result<GraphTexture> CreateTexture(RenderGraph& graph, IntVec2 size, uint32 mips,
                                                      graphics::PixelFormat format,
                                                      const char* name,
                                                      bool drawn = false) noexcept;

// wanted가 거짓이면 빈 대상이다(그 퍼뮤테이션이 쓰지 않는 slot).
Result<PassTarget> CreateTarget(RenderGraph& graph, bool wanted, IntVec2 size,
                                graphics::PixelFormat format, const char* name,
                                bool drawn = false) noexcept;

// 셰이더가 읽지 않는 자리에 묶을 텍스처다. 내용은 정해지지 않는다. dimension이 Texture3D면 width ×
// 1 × 1 볼륨이다.
Result<GraphTexture> AddEmptyTexture(
    RenderGraph& graph, uint32 width, graphics::PixelFormat format, const char* name,
    graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D) noexcept;

// request와 같고 첫 색 대상의 형식만 다른 요청이다.
GraphicsPipelineRequest WithColorFormat(const GraphicsPipelineRequest& request,
                                        graphics::PixelFormat format) noexcept;

// 대상의 일부 사각형에만 그린다.
graphics::Viewport RectViewport(IntVec2 min, IntVec2 size) noexcept;
graphics::ScissorRect RectScissor(IntVec2 min, IntVec2 size) noexcept;

// 밉 하나를 보간하는 샘플러다.
SamplerOverride BilinearSampler(graphics::AddressMode address) noexcept;

// size 픽셀을 덮는 8 × 8 group 수다.
ComputeGroupCount GroupsOf(IntVec2 size) noexcept;

// instance 하나가 그리는 사각형들의 index(UInt16)다. 사각형 q의 정점 번호는 4q부터 (왼쪽 위, 오른쪽
// 위, 왼쪽 아래, 오른쪽 아래)다. VS가 정점 번호로 자리를 만든다.
Result<GraphBuffer> CreateQuadIndexBuffer(RenderGraph& graph, const char* name) noexcept;

} // namespace rocks::render::post_pass
