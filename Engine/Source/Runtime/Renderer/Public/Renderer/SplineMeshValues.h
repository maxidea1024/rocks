#pragma once

#include <RenderData/RenderSplineMeshDesc.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// 값이 모두 유한한가다. 장면은 거짓인 값을 받지 않는다(Docs/Design/Renderer 56.2절).
ROCKS_RENDERER_API bool IsFiniteSplineMesh(const RenderSplineMeshDesc& spline) noexcept;

// 곡선의 시작에서 메시가 거울상인가다: 두 배율과 메시 구간 가운데 음수가 홀수 개다. 참이면 앞뒤를
// 뒤집어 그린다(56.5절). 배율 0은 양수로 본다.
ROCKS_RENDERER_API bool IsSplineMeshStartMirrored(const RenderSplineMeshDesc& spline) noexcept;

// 셰이더가 읽는 배치(Shared/SplineMeshLayout.h)로 채운다. out은 SplineMeshFloat4Count개다.
ROCKS_RENDERER_API void PackSplineMesh(const RenderSplineMeshDesc& spline,
                                       shader::ShaderFloat4* out) noexcept;

} // namespace rocks::render
