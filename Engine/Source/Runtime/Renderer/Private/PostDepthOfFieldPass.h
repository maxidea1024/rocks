#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// DOF pass 소스들(PostDepthOfFieldGpu.cpp·PostDepthOfFieldGather.cpp)이 같이 쓰는 셰이더 열기와
// 텍스처 만들기다(Docs/Design/Renderer 51.5절 PP2).
namespace rocks::render::depth_of_field {

// 셰이더 entry 하나와 그 자원 map을 연다.
Result<DepthOfFieldShaders::Pass> OpenPass(Allocator& allocator, ShaderSet& shaders,
                                           const shader::ShaderTypeName& type, uint32 permutation,
                                           const shader::ShaderParameterLayout& layout,
                                           const graphics::PipelineBindingNames& names) noexcept;

// 퍼뮤테이션 0 … Count − 1을 모두 연다.
template <usize Count>
Result<void>
OpenPasses(Allocator& allocator, ShaderSet& shaders, const shader::ShaderTypeName& type,
           const shader::ShaderParameterLayout& layout, const graphics::PipelineBindingNames& names,
           DepthOfFieldShaders::Pass (&passes)[Count]) noexcept {
    for (usize permutation = 0; permutation < Count; ++permutation) {
        auto pass =
            OpenPass(allocator, shaders, type, static_cast<uint32>(permutation), layout, names);
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        passes[permutation] = Move(pass.Value());
    }

    return Result<void>::Success();
}

// gather·LUT·postfilter 셰이더를 out에 연다(OpenDepthOfField가 부른다).
Result<void> OpenGather(Allocator& allocator, ShaderSet& shaders,
                        DepthOfFieldShaders& out) noexcept;

// CS가 쓰는 텍스처와 그 쓰기 view다.
struct DepthOfFieldTarget {
    GraphTexture texture;
    GraphTextureView write;
};

// 밉 하나의 view다.
Result<GraphTextureView> CreateMipView(RenderGraph& graph, GraphTexture texture, uint32 mip,
                                       graphics::ViewAccess access) noexcept;

Result<GraphTexture> CreateTexture(RenderGraph& graph, IntVec2 size, uint32 mips,
                                   graphics::PixelFormat format, const char* name) noexcept;

// wanted가 거짓이면 빈 대상이다(그 퍼뮤테이션이 쓰지 않는 slot).
Result<DepthOfFieldTarget> CreateTarget(RenderGraph& graph, bool wanted, IntVec2 size,
                                        graphics::PixelFormat format, const char* name) noexcept;

// size 픽셀을 덮는 8 × 8 group 수다.
ComputeGroupCount GroupsOf(IntVec2 size) noexcept;

} // namespace rocks::render::depth_of_field
