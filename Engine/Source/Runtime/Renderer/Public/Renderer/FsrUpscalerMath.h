#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <RendererShaders/FsrShaderParameters.h>

// FSR 3.1 host 계산이다(Docs/Design/Renderer 50.6절 UP2c — FFX ffx_fsr3upscaler.cpp
// fsr3upscalerDispatch·getInternalResourceDescriptions·setupDeviceDepthToViewSpaceDepthParams, FFX
// ffx_spd.h ffxSpdSetup·ffx_fsr1.h FsrRcasCon을 Rocks로 옮긴 순수 함수). 스레드 제약 없음.
//
// 사용 예(어댑터가 프레임마다):
//   render::FsrConstantInputs in;
//   in.renderSize = renderSize;  in.upscaleSize = outputSize;  ...
//   render::UpdateFsrConstants(context.state, in);  // context.state.constants가 이번 값
namespace rocks::render {

// Lanczos LUT 폭(FFX lanczos2LutWidth)이다.
inline constexpr uint32 FsrLanczosLutWidth = 128;

// SPD mip 5가 있어야 하는 최소 render 크기(축마다 — 50.6절 UP2c)다.
inline constexpr int32 FsrMinMaxRenderSize = 64;

// FFX 기본 계수다(ffx_fsr3upscaler.cpp fsr3upscalerCreate).
inline constexpr float FsrDefaultAccumulationAddedPerFrame = 1.0f / 3.0f;
inline constexpr float FsrDefaultMinDisocclusionAccumulation = -1.0f / 3.0f;

// Rocks 길이 단위(cm) → 미터다(FFX viewSpaceToMetersFactor).
inline constexpr float FsrViewSpaceToMeters = 0.01f;

// FFX lanczos2(x) = sinc(x) · sinc(x / 2)(|x| < FFX_EPSILON이면 1)다.
ROCKS_RENDERER_API float FsrLanczos2(float x) noexcept;

// Lanczos LUT(FFX: i번째 = round(lanczos2(2i / 127) × 32767), snorm16)를 채운다.
ROCKS_RENDERER_API void BuildFsrLanczosLut(int16 (&out)[FsrLanczosLutWidth]) noexcept;

// FFX ffxFsr3UpscalerGetJitterPhaseCount: int(8 × (출력 폭 ÷ render 폭)²)다. render 폭 ≤ 0이면
// 0이다.
ROCKS_RENDERER_API int32 FsrJitterPhaseCount(int32 renderWidth, int32 displayWidth) noexcept;

// FFX SPD 묶음 설정(ffxSpdSetup, mips = −1)이다: 64 × 64 tile 묶음 수·첫 tile·묶음 수 합·mip 수
// (min(floor(log2(max(폭, 높이))), 12)).
struct FsrSpdSetup {
    uint32 groupsX = 0;
    uint32 groupsY = 0;
    uint32 workGroupOffsetX = 0;
    uint32 workGroupOffsetY = 0;
    uint32 numWorkGroups = 0;
    uint32 mips = 0;
};

// 사각형(left, top, 폭, 높이 — 폭·높이 ≥ 1)의 SPD 설정이다.
ROCKS_RENDERER_API FsrSpdSetup ComputeFsrSpdSetup(uint32 left, uint32 top, uint32 width,
                                                  uint32 height) noexcept;

// RCAS 상수(FFX FsrRcasCon(con, −2 × sharpness + 2))다. sharpness는 [0, 1]로 자른다(1이 가장
// 선명). con.x = asuint(2^−stops), con.y = packHalf2x16(같은 값 둘), z·w = 0이다.
ROCKS_RENDERER_API shader::ShaderUint4 FsrRcasConfig(float sharpness) noexcept;

// device 깊이 → view 깊이 계수(FFX setupDeviceDepthToViewSpaceDepthParams, 역·무한 깊이 — Rocks는
// UE와 같은 reversed infinite)다: (−FLT_EPSILON, near, tan 수평, tan 수직).
ROCKS_RENDERER_API Vec4 FsrDeviceToViewDepth(float nearPlane, const Vec2& tanHalfFov) noexcept;

// 프레임 상수 입력이다(크기는 픽셀, jitter는 render 픽셀, deltaTime은 초).
struct FsrConstantInputs {
    IntVec2 renderSize;
    IntVec2 upscaleSize;
    IntVec2 maxRenderSize;
    IntVec2 maxUpscaleSize;
    Vec2 jitter;
    float nearPlane = 0.0f;
    Vec2 tanHalfFov;
    float deltaTime = 0.0f;
    float preExposure = 1.0f;
    // 이력을 버리는가(첫 실행·cut·자원 재생성)다.
    bool reset = false;
    // 장면 텍스처 안 view min(픽셀 — 콜백이 입력 Load·Sample에 더한다, 50.6절 UP2d)이다.
    IntVec2 inputOffset;
};

// 프레임 사이에 잇는 상수 상태다(FFX context의 constants·preExposure).
struct FsrConstantState {
    FsrUpscalerConstants constants{};
    // 직전 프레임 preExposure다(0이면 없음).
    float preExposure = 0.0f;
};

// 이번 프레임 상수를 FFX fsr3upscalerDispatch 순서로 만든다(직전 jitter·크기는 state의 지난 값,
// jitter 순열 길이는 reset이면 phase count, 아니면 ±1씩 따라감, frameIndex는 reset이면 0 아니면 +1,
// deltaPreExposure = preExposure ÷ 직전(없으면 1), deltaTime은 [0, 1]로 자름).
ROCKS_RENDERER_API void UpdateFsrConstants(FsrConstantState& state,
                                           const FsrConstantInputs& in) noexcept;

} // namespace rocks::render
