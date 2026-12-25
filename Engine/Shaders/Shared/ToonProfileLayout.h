// toon profile atlas의 행·열 번호다(Docs/Design/ToonShading 5절). C++ 행 계산(Renderer
// ToonProfileAtlas)과 HLSL(atlas 채우기 PS·toon 조명)이 같은 값을 쓴다. 배치를 바꾸면 5절 표와
// 셰이더·CPU 행 계산을 함께 바꾼다.
//
// slice 하나가 profile 하나다. 폭은 N, 높이는 ToonAtlasPatternRow + 2N이다. ramp 행은 texel
// 가운데((i + 0.5) / N)의 값이다. 패턴 타일은 N × N이고 바깥 ToonPatternBorder texel이 반대쪽을 복사한
// 테두리다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_TOON_UINT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_TOON_UINT inline constexpr rocks::uint32
#endif

// rgb = 확산 ramp다.
ROCKS_TOON_UINT ToonAtlasDiffuseRampRow = 0;
// rgb = 반사 ramp다.
ROCKS_TOON_UINT ToonAtlasSpecularRampRow = 1;
// r = 그림자 투과율 → 빗금 단계 ramp다.
ROCKS_TOON_UINT ToonAtlasHatchingRampRow = 2;
// r = 간접 반사 밝기 ramp다.
ROCKS_TOON_UINT ToonAtlasSpecularIndirectRampRow = 3;
// 숫자 값 행이다(아래 열).
ROCKS_TOON_UINT ToonAtlasParameterRow = 4;
// 첫 패턴 타일(ramp offset — r = 확산, g = 반사)의 첫 행이다. 빗금 타일(rgba)은 N 행 아래다.
ROCKS_TOON_UINT ToonAtlasPatternRow = 5;

// 숫자 값 행의 열이다.
// (확산 offset 세기, 확산 offset 크기, 반사 offset 세기, 반사 offset 크기)다.
ROCKS_TOON_UINT ToonParameterOffsetColumn = 0;
// x = 확산 ramp가 그림자를 담는가(1·0)다.
ROCKS_TOON_UINT ToonParameterShadowColumn = 1;
// (그림자 소멸 계수 1/cm, 빗금 크기, 빗금 세기, 0)이다.
ROCKS_TOON_UINT ToonParameterHatchingColumn = 2;
// (간접 확산 배율, 간접 반사 배율, 간접 반사 ramp 반복, 0)이다.
ROCKS_TOON_UINT ToonParameterIndirectColumn = 3;

ROCKS_TOON_UINT ToonPatternBorder = 1;

#undef ROCKS_TOON_UINT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
