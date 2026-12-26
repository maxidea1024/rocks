#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>

namespace sandbox {

// width × height 그림을 path에 PNG로 쓴다(있으면 덮는다). pixels는 행 우선 RGBA8이다. 쓰지 못하면
// Error를 남기고 거짓이다.
bool WritePngFile(rocks::Allocator& allocator, const char* path,
                  rocks::Span<const rocks::uint8> pixels, rocks::uint32 width,
                  rocks::uint32 height) noexcept;

} // namespace sandbox
