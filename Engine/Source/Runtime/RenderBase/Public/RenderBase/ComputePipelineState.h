#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/ShaderCode.h>
#include <ShaderCore/ShaderBindingLayout.h>

// compute 파이프라인의 상태를 셰이더의 바인딩 layout에서 만든다(Docs/Design/PipelinePrewarm 5b.2a절
// PPD11). PipelineCache가 이것으로 파이프라인을 만들므로, 자원을 묶는 쪽도 여기서 slot을 얻는다.
//
// slot은 셰이더마다 다르다. 셰이더가 쓰지 않는 자원은 빠지고 그 뒤의 것이 앞으로 당겨지므로, 같은
// 파일의 다른 항목이나 다른 퍼뮤테이션에서 얻은 번호를 쓰면 안 된다.
//
// 사용 예(번호로 묶는 pass):
//   const shader::ShaderBindingLayout& layout = *set.BindingLayout(entry);
//   auto slot = render::FindWritableSlot(layout, "Output");
//   ...
//   commands.SetWritableBufferView(slot.Value(), view);
namespace rocks::render {

// slot 이름 표다. 자원을 적힌 차례대로 slot 0부터 채운다. 읽기 버퍼는 bufferViews에, 쓰기 버퍼와
// 쓰기 텍스처는 번호를 함께 쓰며 writableBuffers와 writableTextures에 넣는다. 이름은 layout을
// 가리키므로 layout이 더 오래 살아야 한다. slot이 모자라면 CapacityExceeded다.
ROCKS_RENDERBASE_API Result<graphics::PipelineBindingNames>
ComputeBindingNames(const shader::ShaderBindingLayout& layout) noexcept;

// 이름 표와 상수 크기를 state에 채운다. 나머지 칸은 그대로다. 실패하면 state를 바꾸지 않는다.
ROCKS_RENDERBASE_API Result<void> FillComputeState(const shader::ShaderBindingLayout& layout,
                                                   graphics::ComputePipelineDesc& state) noexcept;

// 자원 하나의 slot이다. FindWritableSlot은 쓰기 버퍼와 쓰기 텍스처를 모두 본다. 셰이더가 쓰지 않는
// 자원이면 NotFound이고, 그 자원은 묶지 않는다.
ROCKS_RENDERBASE_API Result<uint32> FindBufferViewSlot(const shader::ShaderBindingLayout& layout,
                                                       StringView name) noexcept;
ROCKS_RENDERBASE_API Result<uint32> FindWritableSlot(const shader::ShaderBindingLayout& layout,
                                                     StringView name) noexcept;

// C++ 쪽의 constantBytes byte 상수를 셰이더가 읽는가다. 거짓이면 SetDrawConstants를 부르지 않는다
// (장치가 거절한다). 읽는데 크기가 다르면 C++ 구조체와 셰이더가 어긋난 것이라 InvalidArgument다.
ROCKS_RENDERBASE_API Result<bool> ReadsDrawConstants(const shader::ShaderBindingLayout& layout,
                                                     usize constantBytes) noexcept;

} // namespace rocks::render
