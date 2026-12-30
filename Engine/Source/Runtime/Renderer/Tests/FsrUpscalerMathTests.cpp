#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Renderer/FsrUpscalerMath.h>
#include <TestSupport/Test.h>

// FSR 3.1 host 계산 시험이다(Docs/Design/Renderer 50.6절 UP2c·6 — FFX 식 손 계산 대조).
using namespace rocks;

namespace fsr_upscaler_math_tests_file {

// Lanczos LUT: 끝점 1·0, FFX 식(round(lanczos2(2i/127) × 32767))의 몇 점(±1 — π·sin 정밀도).
TEST(FsrUpscalerMath_LanczosLut) {
    CHECK(render::FsrLanczos2(0.0f) == 1.0f);
    int16 lut[render::FsrLanczosLutWidth] = {};
    render::BuildFsrLanczosLut(lut);
    const struct {
        uint32 index;
        int32 value;
    } expected[] = {{0, 32767}, {1, 32750},   {32, 18601}, {63, 167},
                    {64, -162}, {100, -1613}, {126, -2},   {127, 0}};
    for (const auto& point : expected) {
        const int32 difference = static_cast<int32>(lut[point.index]) - point.value;
        CHECK(difference >= -1 && difference <= 1);
    }
}

// jitter phase count: int(8 × (출력 ÷ render)²) — 2배 32, 1.5배 18, 1.7배(1129) 23, render 0은 0.
TEST(FsrUpscalerMath_JitterPhaseCount) {
    CHECK(render::FsrJitterPhaseCount(960, 1920) == 32);
    CHECK(render::FsrJitterPhaseCount(1280, 1920) == 18);
    CHECK(render::FsrJitterPhaseCount(1129, 1920) == 23);
    CHECK(render::FsrJitterPhaseCount(1920, 1920) == 8);
    CHECK(render::FsrJitterPhaseCount(0, 1920) == 0);
}

// SPD 설정: 1920×1080 → 30×17 묶음, 510, mip 10. 64×64 → 1×1, mip 6. 원점 밖 사각형은 offset.
TEST(FsrUpscalerMath_SpdSetup) {
    const render::FsrSpdSetup full = render::ComputeFsrSpdSetup(0, 0, 1920, 1080);
    CHECK(full.groupsX == 30 && full.groupsY == 17);
    CHECK(full.workGroupOffsetX == 0 && full.workGroupOffsetY == 0);
    CHECK(full.numWorkGroups == 510);
    CHECK(full.mips == 10);
    const render::FsrSpdSetup small = render::ComputeFsrSpdSetup(0, 0, 64, 64);
    CHECK(small.groupsX == 1 && small.groupsY == 1 && small.numWorkGroups == 1);
    CHECK(small.mips == 6);
    const render::FsrSpdSetup offset = render::ComputeFsrSpdSetup(128, 64, 100, 10);
    CHECK(offset.workGroupOffsetX == 2 && offset.workGroupOffsetY == 1);
    CHECK(offset.groupsX == 2 && offset.groupsY == 1);
    CHECK(offset.mips == 6);
    // 4096 넘는 변도 mip 12에서 자른다.
    CHECK(render::ComputeFsrSpdSetup(0, 0, 16384, 16).mips == 12);
}

// RCAS: sharpness 0 → 정지 2 → 0.25(0x3E800000, half 0x3400), 0.5 → 정지 1 → 0.5, 범위 밖은 자름.
TEST(FsrUpscalerMath_RcasConfig) {
    const shader::ShaderUint4 soft = render::FsrRcasConfig(0.0f);
    CHECK(soft.x == 0x3E800000u);
    CHECK(soft.y == 0x34003400u);
    CHECK(soft.z == 0u && soft.w == 0u);
    const shader::ShaderUint4 mid = render::FsrRcasConfig(0.5f);
    CHECK(mid.x == 0x3F000000u);
    CHECK(mid.y == 0x38003800u);
    CHECK(render::FsrRcasConfig(1.0f).x == platform::BitCast<uint32>(1.0f));
    CHECK(render::FsrRcasConfig(-3.0f).x == soft.x);
    CHECK(render::FsrRcasConfig(7.0f).x == platform::BitCast<uint32>(1.0f));
}

// 깊이 변환: (−FLT_EPSILON, near, tan 수평, tan 수직).
TEST(FsrUpscalerMath_DeviceToViewDepth) {
    const Vec4 depth = render::FsrDeviceToViewDepth(10.0f, Vec2(1.0f, 0.5625f));
    CHECK(depth.x < 0.0f && depth.x > -1.0e-6f);
    CHECK(depth.y == 10.0f);
    CHECK(depth.z == 1.0f);
    CHECK(depth.w == 0.5625f);
}

// 프레임 상수: 직전 값 잇기, reset, jitter 순열 길이 ±1 따라가기, deltaPreExposure, deltaTime 자름.
TEST(FsrUpscalerMath_UpdateConstants) {
    render::FsrConstantState state;
    render::FsrConstantInputs in;
    in.renderSize = IntVec2(960, 540);
    in.upscaleSize = IntVec2(1920, 1080);
    in.maxRenderSize = in.renderSize;
    in.maxUpscaleSize = in.upscaleSize;
    in.jitter = Vec2(0.25f, -0.125f);
    in.nearPlane = 10.0f;
    in.tanHalfFov = Vec2(1.0f, 0.5625f);
    in.deltaTime = 2.0f;
    in.preExposure = 2.0f;
    in.reset = true;
    in.inputOffset = IntVec2(16, 8);
    render::UpdateFsrConstants(state, in);
    const render::FsrUpscalerConstants& c = state.constants;
    CHECK(c.fsrRenderSize.x == 960 && c.fsrRenderSize.y == 540);
    CHECK(c.fsrPreviousFrameRenderSize.x == 0);
    CHECK(c.fsrUpscaleSize.x == 1920 && c.fsrMaxUpscaleSize.y == 1080);
    CHECK(c.fsrDownscaleFactor.x == 0.5f && c.fsrDownscaleFactor.y == 0.5f);
    CHECK(c.fsrJitter.x == 0.25f && c.fsrJitter.y == -0.125f);
    CHECK(c.fsrJitterSequenceLength == 32.0f);
    CHECK(c.fsrFrameIndex == 0.0f);
    CHECK(c.fsrDeltaTime == 1.0f);
    CHECK(c.fsrDeltaPreExposure == 1.0f);
    CHECK(c.fsrMotionVectorScale.x == 1.0f && c.fsrMotionVectorScale.y == 1.0f);
    CHECK(c.fsrViewSpaceToMetersFactor == 0.01f);
    CHECK(c.fsrTanHalfFov == 1.0f);
    CHECK(c.fsrDeviceToViewDepth.y == 10.0f);
    CHECK(c.fsrVelocityFactor == 1.0f && c.fsrReactivenessScale == 1.0f &&
          c.fsrShadingChangeScale == 1.0f);
    CHECK(c.fsrAccumulationAddedPerFrame == 1.0f / 3.0f);
    CHECK(c.fsrMinDisocclusionAccumulation == -1.0f / 3.0f);
    // 입력 offset(50.6절 UP2d — 장면 텍스처 안 view min)이다.
    CHECK(c.fsrInputOffset.x == 16 && c.fsrInputOffset.y == 8);
    CHECK(c.fsrInputOffset.z == 0 && c.fsrInputOffset.w == 0);

    // 이어지는 프레임: render가 1.5배 비율(phase 18)로 바뀌면 길이는 한 번에 1씩만 준다.
    in.reset = false;
    in.renderSize = IntVec2(1280, 720);
    in.jitter = Vec2(-0.5f, 0.5f);
    in.deltaTime = -1.0f;
    in.preExposure = 4.0f;
    render::UpdateFsrConstants(state, in);
    CHECK(c.fsrPreviousFrameRenderSize.x == 960);
    CHECK(c.fsrPreviousFrameJitter.x == 0.25f && c.fsrPreviousFrameJitter.y == -0.125f);
    CHECK(c.fsrPreviousFrameUpscaleSize.x == 1920);
    CHECK(c.fsrJitterSequenceLength == 31.0f);
    CHECK(c.fsrFrameIndex == 1.0f);
    CHECK(c.fsrDeltaTime == 0.0f);
    CHECK(c.fsrDeltaPreExposure == 2.0f);
    render::UpdateFsrConstants(state, in);
    CHECK(c.fsrJitterSequenceLength == 30.0f);
    CHECK(c.fsrFrameIndex == 2.0f);
    CHECK(c.fsrDeltaPreExposure == 1.0f);
}

} // namespace fsr_upscaler_math_tests_file
