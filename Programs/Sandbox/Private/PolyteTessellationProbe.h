#pragma once

#include <Base/Types.h>

// 변위 tessellation probe(EngineShaderTests/Polyte/PolyteTessellationProbes.rsf)의 답이다. CPU
// 기준(Renderer PolyteTessellationReference)으로 만든다(Docs/Design/Polyte 9.9절).
namespace sandbox::engine_shaders {

// 기록 하나는 float 넷이다. 묶음은 격자, 변의 factor와 나누는 수, 변위 식, 역변환이고 값은 그
// 끝이다.
inline constexpr rocks::uint32 PolyteTessellationGridRecords = 8;
inline constexpr rocks::uint32 PolyteTessellationFactorRecords = 10;
inline constexpr rocks::uint32 PolyteTessellationLengthRecords = 12;
inline constexpr rocks::uint32 PolyteTessellationRecords = 16;

void FillExpectedPolyteTessellation(float (&expected)[PolyteTessellationRecords][4]) noexcept;

} // namespace sandbox::engine_shaders
