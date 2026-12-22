#pragma once

#include "PostPassHelpers.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostDepthOfFieldGpu.h>

// DOF pass 소스들(PostDepthOfFieldGpu.cpp·PostDepthOfFieldGather.cpp)이 같이 쓰는
// 함수다(Docs/Design/Renderer 51.5절 PP2). 다른 후처리와 같이 쓰는 것은 PostPassHelpers.h다.
namespace rocks::render::depth_of_field {

using post_pass::BilinearSampler;
using post_pass::CreateMipView;
using post_pass::CreateTarget;
using post_pass::CreateTexture;
using post_pass::GroupsOf;
using post_pass::OpenPass;
using post_pass::OpenPasses;

using DepthOfFieldTarget = post_pass::PassTarget;

// gather·LUT·postfilter 셰이더를 out에 연다(OpenDepthOfField가 부른다).
Result<void> OpenGather(Allocator& allocator, ShaderSet& shaders,
                        DepthOfFieldShaders& out) noexcept;

// 밝은 점 흩뿌리기 셰이더를 out에 연다(OpenDepthOfField가 부른다).
Result<void> OpenScatter(Allocator& allocator, ShaderSet& shaders,
                         DepthOfFieldShaders& out) noexcept;

// 합치기 셰이더를 out에 연다(OpenDepthOfField가 부른다).
Result<void> OpenRecombine(Allocator& allocator, ShaderSet& shaders,
                           DepthOfFieldShaders& out) noexcept;

// gather 입력 밉 사슬 텍스처(계획의 ReducedSize·mipCount)를 만든다. 내용은 없다.
Result<DepthOfFieldTexture> CreateReduced(RenderGraph& graph,
                                          const DepthOfFieldPlan& plan) noexcept;

// reduced의 밉 firstMip부터 끝까지 채운다. firstMip이 0이면 밉 0은 preprocess에서 옮긴다.
Result<void> AddReduceMips(RenderGraph& graph, const graphics::Device& device, PipelineCache& cache,
                           ShaderSet& shaders, const DepthOfFieldShaders& opened,
                           const DepthOfFieldPlan& plan, const DepthOfFieldTexture& preprocess,
                           const DepthOfFieldTexture& reduced, uint32 firstMip) noexcept;

} // namespace rocks::render::depth_of_field
