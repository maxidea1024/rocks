#pragma once

// 렌더러에 넘기는 본 skinning 행렬 하나다(Docs/Design/AnimationRuntime 9.2절, RenderBase 결정 R18).
// 행 벡터 규약(p·M) 4×3 affine 행렬 M의 열 3개를 담는다: columns[i] = (M[0][i], M[1][i], M[2][i],
// M[3][i]). 셰이더는 성분 i를 dot(float4(p, 1), columns[i])로 구한다. RGBA32Float typed buffer의
// float4 3개와 같은 배치다.
namespace rocks {

// 본 하나의 열 수·열마다 float 수다.
inline constexpr int SkinningMatrixColumns = 3;
inline constexpr int SkinningMatrixColumnFloats = 4;

struct SkinningMatrix {
    float columns[SkinningMatrixColumns][SkinningMatrixColumnFloats] = {};
};

} // namespace rocks
