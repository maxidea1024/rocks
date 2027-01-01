#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/ShaderCode.h>
#include <RenderBase/PipelineCache.h>
#include <ShaderCore/ShaderBindingLayout.h>

namespace rocks::render {

class ShaderSet;

// compute 파이프라인의 상태를 셰이더의 바인딩 layout에서 만든다(Docs/Design/PipelinePrewarm 5b.2a절
// PPD11). 상태를 손으로 적으면 미리 만든 파이프라인과 키가 어긋나 쓰이지 않으므로, 파이프라인을
// 쓰는 쪽과 미리 만드는 쪽이 모두 이것으로 요청을 만든다.
//
// - bindings: layout의 자원을 적힌 차례대로 slot 0부터 채운다. 읽기 버퍼는 bufferViews에, 쓰기
//   버퍼와 쓰기 텍스처는 번호를 함께 쓰며 writableBuffers와 writableTextures에 넣는다. 이름은
//   layout을 가리키므로 layout이 더 오래 살아야 한다.
// - drawConstantBytes: 셰이더가 읽는 루트 상수의 크기다. 읽지 않으면 0이다.
//
// 나머지 칸은 그대로다. 오류: slot이 모자라면 CapacityExceeded.
ROCKS_RENDERBASE_API Result<void> FillComputeState(const shader::ShaderBindingLayout& layout,
                                                   graphics::ComputePipelineDesc& state) noexcept;

// 집합의 compute 항목 하나의 요청이다. 오류: 번호가 범위 밖이거나 compute가 아니면
// InvalidArgument, 나머지는 FillComputeState와 같다.
//
// 사용 예:
//   auto request = render::MakeComputeRequest(shaders, entry);
//   auto map = ShaderResourceMap::Build(allocator, shader::ShaderParameterLayoutOf<Parameters>(),
//                                       stages, request.Value().state.bindings);
//   auto pipeline = cache.FindOrCreate(request.Value());
ROCKS_RENDERBASE_API Result<ComputePipelineRequest> MakeComputeRequest(ShaderSet& set,
                                                                       uint32 entry) noexcept;

// C++ 쪽이 constantBytes byte의 루트 상수를 보내는 셰이더의 요청이다. 셰이더가 상수를 읽지 않으면
// drawConstantBytes는 0이고, 그때는 CommandContext::SetDrawConstants를 부르지 않는다. 읽는데 크기가
// 다르면 C++ 구조체와 셰이더가 어긋난 것이라 InvalidArgument다.
ROCKS_RENDERBASE_API Result<ComputePipelineRequest>
MakeComputeRequest(ShaderSet& set, uint32 entry, uint32 constantBytes) noexcept;

// 이름 표에서 자원을 찾지 못했음이다(셰이더가 그 자원을 읽거나 쓰지 않는다).
inline constexpr uint32 NoBindingSlot = 0xFFFF'FFFF;

// 파라미터 구조체 없이 번호로 묶는 pass가 자원의 slot을 찾는다. 셰이더가 쓰지 않는 자원은
// NoBindingSlot이고, 그 자원은 묶지 않는다. WritableSlot은 쓰기 버퍼와 쓰기 텍스처를 모두 본다.
ROCKS_RENDERBASE_API uint32 BufferViewSlot(const graphics::PipelineBindingNames& names,
                                           StringView name) noexcept;
ROCKS_RENDERBASE_API uint32 WritableSlot(const graphics::PipelineBindingNames& names,
                                         StringView name) noexcept;

} // namespace rocks::render
