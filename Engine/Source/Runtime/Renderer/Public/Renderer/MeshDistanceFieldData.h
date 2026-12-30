#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshDistanceField.h>

namespace rocks::render {

// mip byte의 칸 값을 본다(Docs/Design/Renderer 37.5b절 3.1): 크기가 mip과 맞고, 빈 칸이 아닌 값이
// 칸 순서대로 0, 1, 2…이며 brick 수만큼 있다. 위반은 CorruptData다.
ROCKS_RENDERER_API Result<void>
ValidateMeshDistanceFieldBytes(const RenderMeshDistanceFieldMip& mip,
                               Span<const uint8> data) noexcept;

// 거리장 기술의 계약이다: mip 1–3개, 축마다 칸 1–RenderMeshDistanceFieldMaxBricks개, brick 수가
// 칸 수 이하, 값이 유한하고 상자가 비지 않음, 부호화 폭 > 0, mip이 둘 이상이면 source가 있음,
// 마지막 mip의 byte 수. 위반은 InvalidArgument이고, 마지막 mip의 칸 값이 어긋나면 CorruptData다.
ROCKS_RENDERER_API Result<void>
ValidateRenderMeshDistanceField(const RenderMeshDistanceFieldDesc& desc) noexcept;

} // namespace rocks::render
