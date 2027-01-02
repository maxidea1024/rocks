#pragma once

#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/GenerateMips.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/UtilityShaderTypes.h>

// mip 하나를 만드는 명령의 조각이다(Docs/Design/RenderTargetTexture 5.4절). 렌더 그래프 밖의
// GenerateMips와 그래프 pass AddGenerateMipsPass가 함께 쓴다. 보통은 그 둘을 부르면 되고, 이것은
// pass를 직접 짜는 코드만 쓴다.
//
// 사용 예(mip k를 만드는 compute 기록 안):
//   auto pipeline = PrepareMipGeneration(device, set, cache, desc, filter, path);
//   RecordMipGeneration(commands, pipeline.Value(), MipGenerationConstants(device, desc, k, 0,
//                       filter), readView, writeView);
namespace rocks::render {

// 한 텍스처의 mip을 만드는 파이프라인과 묶을 자리다. 소유 스레드에서 만들고 기록은 어느
// 스레드에서나 읽는다.
struct MipGenerationPipeline {
    graphics::PipelineHandle pipeline;
    MipGenerationPath path = MipGenerationPath::Compute;
    MipGenerationFilter filter = MipGenerationFilter::Average;
    uint32 sourceSlot = 0;
    // compute만 쓴다. 대상 mip의 쓰기 slot이다.
    uint32 targetSlot = 0;
    // cube 원본만 쓴다(texel 중심을 가리키는 방향을 점 샘플러로 읽는다).
    uint32 samplerSlot = 0;
    bool cube = false;
    bool volume = false;
    // compute 한 번이 쓰는 배열 층 수다(배열 밖은 1).
    uint32 layers = 1;
};

// desc 텍스처를 path 경로로 만들 파이프라인을 얻는다(셰이더 항목과 cache). 오류: 그 경로로 만들 수
// 없음 Unsupported(CanGenerateMips), 셰이더 집합에 그 퍼뮤테이션이 없음 NotFound, 파이프라인 생성
// 실패.
ROCKS_RENDERBASE_API Result<MipGenerationPipeline>
PrepareMipGeneration(const graphics::Device& device, ShaderSet& set, PipelineCache& cache,
                     const graphics::TextureDesc& desc, MipGenerationFilter filter,
                     MipGenerationPath path) noexcept;

// mip destinationMip(1부터)의 원본인 바로 앞 mip의 읽기 view다(모든 층).
ROCKS_RENDERBASE_API graphics::TextureViewDesc
MipGenerationSourceView(uint32 destinationMip) noexcept;
// compute 경로가 쓰는 mip destinationMip의 쓰기 view다(모든 층).
ROCKS_RENDERBASE_API graphics::TextureViewDesc
MipGenerationTargetView(uint32 destinationMip) noexcept;

// raster 경로가 mip destinationMip에 그리는 횟수다(배열 층, cube 면, 3D 깊이 면마다 한 번).
ROCKS_RENDERBASE_API uint32 MipGenerationSlices(const graphics::TextureDesc& desc,
                                                uint32 destinationMip) noexcept;

// 그 mip과 slice(compute는 0)의 상수다.
ROCKS_RENDERBASE_API GenerateMipsConstants
MipGenerationConstants(const graphics::Device& device, const graphics::TextureDesc& desc,
                       uint32 destinationMip, uint32 slice, MipGenerationFilter filter) noexcept;

// 지금 기록에 명령을 넣는다. compute는 target에 쓰고, raster는 기록의 색 attachment(그 mip과
// slice)에 그린다(target은 null). 오류: 상수나 샘플러를 묶지 못함.
ROCKS_RENDERBASE_API Result<void> RecordMipGeneration(graphics::CommandContext& commands,
                                                      const MipGenerationPipeline& pipeline,
                                                      const GenerateMipsConstants& constants,
                                                      graphics::TextureHandle source,
                                                      graphics::TextureHandle target) noexcept;

} // namespace rocks::render
