#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Renderer/SlottedCompute.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::render {

class PipelineCache;
class ShaderSet;

// OpenSlottedCompute가 여는 셰이더다.
struct SlottedComputeDesc {
    shader::ShaderTypeName type;
    uint32 permutation = 0;
    // pass가 보내는 그리기별 상수의 byte 수다. 없으면 0이다.
    usize constantBytes = 0;
    // 묶을 자원의 이름이다. 결과의 reads와 writes가 이 차례를 따른다.
    Span<const char* const> reads;
    Span<const char* const> writes;
};

// 엔진 셰이더 하나의 파이프라인을 만들고 자원의 slot을 찾는다. owner는 로그에 쓰는 기능
// 이름이며(예: "light grid") null이면 로그를 남기지 않는다. 오류: 셰이더가 없거나 셰이더가 쓰지
// 않는 이름을 줌(NotFound), 상수 크기가 셰이더와 다름(InvalidArgument), 파이프라인 생성 실패.
ROCKS_RENDERER_API Result<SlottedComputePipeline> OpenSlottedCompute(ShaderSet& shaders,
                                                                     PipelineCache& cache,
                                                                     const SlottedComputeDesc& desc,
                                                                     const char* owner) noexcept;

// 셰이더가 읽을 때만 그리기별 상수를 보낸다.
template <typename Constants>
Result<void> SetSlottedConstants(graphics::CommandContext& commands,
                                 const SlottedComputePipeline& opened,
                                 const Constants& constants) noexcept {
    return opened.sendsConstants ? commands.SetDrawConstants(graphics::DrawConstantBytes(constants))
                                 : Result<void>::Success();
}

} // namespace rocks::render
