#pragma once

#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/GenerateMips.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>

// 렌더 그래프 안의 mip 생성이다(Docs/Design/RenderTargetTexture.ko.md 5.4절, UE
// FGenerateMips::Execute 대응). 그래프 밖은 GenerateMips(RenderBase)다. 셰이더와 경로 고르기는
// 같다.
namespace rocks::render {

// desc로 만든 렌더 타깃을 그래프에 들일 때의 설정이다(mip, slice, 깊이). 그래프가 끝나면 그래픽스와
// compute 셰이더가 읽는 상태로 둔다.
ROCKS_RENDERGRAPH_API GraphImportOptions
RenderTargetImportOptions(const graphics::TextureDesc& desc) noexcept;

// texture(desc로 만든 것 — import했거나 그래프가 만들었다)의 mip 0에서 mip 1부터 끝까지를 만드는
// pass를 넣는다. 앞서 이 그래프가 mip 0에 쓴 내용을 읽고, 뒤 pass는 새 mip을 읽는다. compute 경로는
// mip마다 pass 하나, raster 경로는 mip과 층(cube 면, 깊이)마다 pass 하나다. shaders와 cache는
// 그래프를 실행할 때까지 산다. import한 3D 텍스처는 RenderTargetImportOptions처럼 깊이를 주고
// 들여야 한다.
// 오류: mip 하나나 MSAA InvalidArgument, 두 경로 모두 안 됨 Unsupported(SelectMipGenerationPath),
// 셰이더나 파이프라인을 얻지 못함, 그래프의 검증 오류. 앞의 셋은 그래프에 아무것도 남기지 않으므로
// 그래프는 계속 쓸 수 있다.
//
// 사용 예(에셋 render target에 그래프로 쓰는 쪽):
//   auto target = graph.ImportTexture(write.handle, "MirrorTarget",
//                                     RenderTargetImportOptions(write.desc));
//   ... target.Value()의 mip 0에 그리는 pass ...
//   if (write.autoGenerateMips) {
//       AddGenerateMipsPass(graph, device, shaders, cache, target.Value(), write.desc,
//                           write.mipsFilter);
//   }
//   // 게임 lane: textures.FinishRenderTargetWrite(id, RenderTargetMips::UpToDate);
ROCKS_RENDERGRAPH_API Result<void>
AddGenerateMipsPass(RenderGraph& graph, const graphics::Device& device, ShaderSet& shaders,
                    PipelineCache& cache, GraphTexture texture, const graphics::TextureDesc& desc,
                    MipGenerationFilter filter = MipGenerationFilter::Average) noexcept;

// 경로를 정해 넣는다(시험과 경로를 이미 아는 코드). 그 경로로 만들 수 없으면 Unsupported다.
ROCKS_RENDERGRAPH_API Result<void>
AddGenerateMipsPass(RenderGraph& graph, const graphics::Device& device, ShaderSet& shaders,
                    PipelineCache& cache, GraphTexture texture, const graphics::TextureDesc& desc,
                    MipGenerationFilter filter, MipGenerationPath path) noexcept;

} // namespace rocks::render
