#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <Renderer/PostShaderPass.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::render {

// 공유 상수(View 등)를 읽는 가상 그림자의 CS 하나와 그 공유 상수의 자리를 연다. 오류: 집합에 없으면
// NotFound, 장치가 받지 않으면 Unsupported, 그 밖에는 자원 map 오류다. 실패하면 out은 그대로다.
//
// 사용 예:
//   auto opened = OpenVirtualShadowSharedPass(
//       allocator, shaders, slots, VirtualShadowRequestComputeType,
//       shader::ShaderParameterLayoutOf<VirtualShadowRequestParameters>(), names, pass, slotMap);
Result<void> OpenVirtualShadowSharedPass(Allocator& allocator, ShaderSet& shaders,
                                         const SharedConstantSlotTable& slots,
                                         const shader::ShaderTypeName& type,
                                         const shader::ShaderParameterLayout& layout,
                                         const graphics::PipelineBindingNames& names,
                                         PostShaderPass& outPass,
                                         SharedConstantSlotMap& outSlots) noexcept;

} // namespace rocks::render
