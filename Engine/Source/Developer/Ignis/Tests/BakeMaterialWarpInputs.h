#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// WARP 대조 경우 하나의 입력 표다(Docs/Design/Ignis 14.9.2절 IG4a2c "입력"). GPU는 픽셀 칸을
// ignisEvalPixels 구조화 버퍼로, 행렬을 IgnisEvalConstants cbuffer로 읽는다
// (Tests/Shaders/IgnisMaterialEvalPass.rsf). CPU 시험 공급(BakeMaterialWarpSupply)이 같은 표에서
// 같은 값을 준다.
//
// 픽셀 칸 배치(픽셀마다 float4 일곱 칸 — float 28개):
// - float 0–15: TexCoord 채널 k의 (x, y)가 float 2k·2k + 1이다. 피연산자 a(0–3)의 성분 i는 float
//   4a + i다(채널 2a·2a + 1 — BakeMaterialWarpCaseBuilder::Operand).
// - float 16–19: 정점 색이다.
// - float 20–22: world 위치 tile(성분마다 tile 수), float 24–26: world 위치 offset(cm)이다.
//
// 구름 경우(WarpCase::cloud)는 앞의 세 칸이 볼륨 표본점이다(Tests/Shaders/IgnisCloudEvalPass.rsf):
// float 0–2 관측 위치 기준 위치, 3 그림자 거리, 4–6 고도·층 안 고도·정규 고도, 7 건너뛰기 반지름,
// 8–11 보수 밀도다.
namespace rocks::bake_material_warp {

// 캔버스 한 변 픽셀 수와 픽셀 수다(픽셀 번호 = y × 8 + x — 해석기 격자 묶음 칸 번호와 같다).
inline constexpr uint32 WarpSide = 8;
inline constexpr uint32 WarpPixelCount = WarpSide * WarpSide;
// 픽셀 하나의 float4 칸 수와 float 수다.
inline constexpr uint32 WarpPixelSlots = 7;
inline constexpr uint32 WarpSlotFloats = 4;
inline constexpr uint32 WarpPixelFloats = WarpPixelSlots * WarpSlotFloats;
// TexCoord 채널 수다(MATERIAL_MAX_TEXCOORDS).
inline constexpr uint32 WarpTexCoords = 8;
// 피연산자 수와 피연산자 하나의 float 수다(피연산자 a = TexCoord 채널 2a·2a + 1).
inline constexpr uint32 WarpOperands = 4;
inline constexpr uint32 WarpOperandFloats = 4;
// 정점 색·world 위치 칸의 첫 float다.
inline constexpr uint32 WarpVertexColorFloat = 16;
inline constexpr uint32 WarpWorldTileFloat = 20;
inline constexpr uint32 WarpWorldOffsetFloat = 24;
// 구름 표본점 값의 첫 float다.
inline constexpr uint32 WarpCloudPlaceFloat = 0;
inline constexpr uint32 WarpCloudShadowFloat = 3;
inline constexpr uint32 WarpCloudAltitudeFloat = 4;
inline constexpr uint32 WarpCloudSkippingFloat = 7;
inline constexpr uint32 WarpCloudDensityFloat = 8;
// 구름 경우의 관측 위치(cm — float의 정밀도를 넘는 값)다.
inline constexpr Vec3d WarpCloudCamera{1234567.6875, -7654321.125, 300.5};
// world 위치 성분 수다(Double3).
inline constexpr uint32 WarpWorldComponents = 3;
// 두 행렬의 행·열 수다(TangentToWorld Float3x3, CameraViewToTranslatedWorld Float4x4).
inline constexpr uint32 WarpTangentSide = 3;
inline constexpr uint32 WarpCameraSide = 4;
// cbuffer float 수다(행 일곱 × float4 — tangent 행은 w를 버린다).
inline constexpr uint32 WarpConstantFloats = (WarpTangentSide + WarpCameraSide) * WarpSlotFloats;

struct WarpInputs {
    // 픽셀마다의 칸이다(배치는 위).
    float pixels[WarpPixelCount][WarpPixelFloats] = {};
    // 행렬은 행 우선이다(행 r 열 c).
    float tangentToWorld[WarpTangentSide][WarpTangentSide] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    float cameraViewToTranslatedWorld[WarpCameraSide][WarpCameraSide] = {
        {1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
};

} // namespace rocks::bake_material_warp
