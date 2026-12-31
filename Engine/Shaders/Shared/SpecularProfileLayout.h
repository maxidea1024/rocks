// specular profile atlas의 배치다(Docs/Design/LayeredSurface 12.3절). C++(Renderer
// SpecularProfileAtlas)와 HLSL(atlas 채우기 PS·다층 표면 조명)이 같은 값을 쓴다. 배치를
// 바꾸면 12.3절 표와 함께 바꾼다.
//
// slice 하나가 profile 하나다. 폭은 N, 높이는 2N + 1이다. 앞 N행이 직접광 표, 다음 N행이 환경광
// 표이고, 마지막 행의 첫 텍셀 x가 찾는 방식이다. 표의 값은 텍셀 가운데((i + 0.5) / N)의 값이다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SPECULAR_PROFILE_UINT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SPECULAR_PROFILE_UINT inline constexpr rocks::uint32
#endif

// 폭 N마다의 표 수와, 그 뒤에 붙는 찾는 방식 행 수다.
ROCKS_SPECULAR_PROFILE_UINT SpecularProfileTables = 2;
ROCKS_SPECULAR_PROFILE_UINT SpecularProfileFormatRows = 1;

// 찾는 방식이다: (NoV, NoL)과 (VoH, NoH).
ROCKS_SPECULAR_PROFILE_UINT SpecularProfileViewLight = 0;
ROCKS_SPECULAR_PROFILE_UINT SpecularProfileHalfVector = 1;

// profile 하나가 곡선 텍스처에서 쓰는 행 수(첫째 각도, 둘째 각도)다.
ROCKS_SPECULAR_PROFILE_UINT SpecularProfileCurveRows = 2;

// 환경광 표의 텍셀 하나를 평균하는 GGX 표본 수다(UE와 같다).
ROCKS_SPECULAR_PROFILE_UINT SpecularProfileFilterSamples = 64;

#undef ROCKS_SPECULAR_PROFILE_UINT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
