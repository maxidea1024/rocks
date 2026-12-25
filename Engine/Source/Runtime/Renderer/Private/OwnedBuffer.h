#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>

namespace rocks::render {

// contents를 담은 렌더러 소유 버퍼를 만들어 handle로 준다. handle은 바로 Ready다. name은 Error에
// 쓰는 이름이다.
//
// 사용 예:
//   auto handle = CreateOwnedBuffer(device, handles, graphics::BufferUsage::Index, bytes, "quads");
//   ... 다 쓰면 HandBackResource(handle, retired, "quads") ...
Result<RenderHandle> CreateOwnedBuffer(graphics::Device& device, RenderHandleTable& handles,
                                       graphics::BufferUsage usage, Span<const uint8> contents,
                                       const char* name) noexcept;

// handle을 retired에 넘기고 비운다(null이면 무동작). 넘기지 못하면 Log Error다.
void HandBackResource(RenderHandle& handle, Array<RenderHandle>& retired,
                      const char* name) noexcept;

} // namespace rocks::render
