#include <Renderer/FsrUpscalerMath.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// FSR 3.1 host 계산이다(Docs/Design/Renderer 50.6절 UP2c — FFX ffx_fsr3upscaler.cpp를 옮긴다).
namespace rocks::render {

namespace {

using platform::PlatformMath;

// FFX CPU FFX_EPSILON·FLT_EPSILON이다.
constexpr float FfxEpsilon = 1.0e-6f;
constexpr float FloatEpsilon = 1.1920929e-7f;

// FFX 기본 jitter phase 수(ffxFsr3UpscalerGetJitterPhaseCount basePhaseCount)다.
constexpr float JitterBasePhaseCount = 8.0f;

// SPD tile 한 변(64 × 64)과 mip 상한이다(ffxSpdSetup).
constexpr uint32 SpdTileSide = 64;
constexpr float SpdMaxMips = 12.0f;

} // namespace

float FsrLanczos2(float x) noexcept {
    if (PlatformMath::Abs(x) < FfxEpsilon) {
        return 1.0f;
    }

    const float pi = math::Pi<float>;
    const float full = PlatformMath::Sin(pi * x) / (pi * x);
    const float half = PlatformMath::Sin(0.5f * pi * x) / (0.5f * pi * x);
    return full * half;
}

void BuildFsrLanczosLut(int16 (&out)[FsrLanczosLutWidth]) noexcept {
    for (uint32 index = 0; index < FsrLanczosLutWidth; ++index) {
        const float x =
            2.0f * static_cast<float>(index) / static_cast<float>(FsrLanczosLutWidth - 1);
        out[index] = static_cast<int16>(PlatformMath::Round(FsrLanczos2(x) * 32767.0f));
    }
}

int32 FsrJitterPhaseCount(int32 renderWidth, int32 displayWidth) noexcept {
    if (renderWidth <= 0) {
        return 0;
    }

    const float ratio = static_cast<float>(displayWidth) / static_cast<float>(renderWidth);
    return static_cast<int32>(JitterBasePhaseCount * PlatformMath::Pow(ratio, 2.0f));
}

FsrSpdSetup ComputeFsrSpdSetup(uint32 left, uint32 top, uint32 width, uint32 height) noexcept {
    FsrSpdSetup setup;
    if (width == 0 || height == 0) {
        return setup;
    }

    setup.workGroupOffsetX = left / SpdTileSide;
    setup.workGroupOffsetY = top / SpdTileSide;
    const uint32 endX = (left + width - 1) / SpdTileSide;
    const uint32 endY = (top + height - 1) / SpdTileSide;
    setup.groupsX = endX + 1 - setup.workGroupOffsetX;
    setup.groupsY = endY + 1 - setup.workGroupOffsetY;
    setup.numWorkGroups = setup.groupsX * setup.groupsY;
    const float resolution = static_cast<float>(math::Max(width, height));
    setup.mips = static_cast<uint32>(
        math::Min(PlatformMath::Floor(PlatformMath::Log2(resolution)), SpdMaxMips));
    return setup;
}

shader::ShaderUint4 FsrRcasConfig(float sharpness) noexcept {
    // FFX fsr3upscalerDispatch: sharpenessRemapped = −2s + 2(정지 단위, 0이 가장 선명).
    const float clamped = math::Clamp(sharpness, 0.0f, 1.0f);
    const float stops = -2.0f * clamped + 2.0f;
    const float linear = PlatformMath::Pow(2.0f, -stops);
    const uint32 half = PlatformMath::FloatToHalf(linear);
    shader::ShaderUint4 config;
    config.x = platform::BitCast<uint32>(linear);
    config.y = half | (half << 16);
    return config;
}

Vec4 FsrDeviceToViewDepth(float nearPlane, const Vec2& tanHalfFov) noexcept {
    // 역·무한(FFX matrix_elem_c[1][1] = 0 + FLT_EPSILON, matrix_elem_e[1][1] = fMax — 뒤집은 뒤
    // near), d = −1, 1/a = aspect × tan 수직 = tan 수평, 1/b = tan 수직.
    return Vec4(-FloatEpsilon, nearPlane, tanHalfFov.x, tanHalfFov.y);
}

void UpdateFsrConstants(FsrConstantState& state, const FsrConstantInputs& in) noexcept {
    FsrUpscalerConstants& c = state.constants;
    c.fsrPreviousFrameJitter = c.fsrJitter;
    c.fsrJitter = {in.jitter.x, in.jitter.y};
    c.fsrPreviousFrameRenderSize = c.fsrRenderSize;
    c.fsrRenderSize = {in.renderSize.x, in.renderSize.y};
    c.fsrMaxRenderSize = {in.maxRenderSize.x, in.maxRenderSize.y};
    c.fsrTanHalfFov = in.tanHalfFov.x;
    c.fsrViewSpaceToMetersFactor = FsrViewSpaceToMeters;
    const Vec4 depth = FsrDeviceToViewDepth(in.nearPlane, in.tanHalfFov);
    c.fsrDeviceToViewDepth = {depth.x, depth.y, depth.z, depth.w};
    c.fsrPreviousFrameUpscaleSize = c.fsrUpscaleSize;
    c.fsrUpscaleSize = {in.upscaleSize.x, in.upscaleSize.y};
    c.fsrMaxUpscaleSize = {in.maxUpscaleSize.x, in.maxUpscaleSize.y};
    c.fsrDownscaleFactor = {
        static_cast<float>(in.renderSize.x) / static_cast<float>(in.upscaleSize.x),
        static_cast<float>(in.renderSize.y) / static_cast<float>(in.upscaleSize.y)};
    // preExposure 0은 1로 본다(FFX). 직전 값이 있으면 그 비다.
    const float preExposure = in.preExposure != 0.0f ? in.preExposure : 1.0f;
    c.fsrDeltaPreExposure = state.preExposure > 0.0f ? preExposure / state.preExposure : 1.0f;
    state.preExposure = preExposure;
    // motion은 이미 UV(이전 − 현재)다 — FFX motionVectorScale / renderSize = renderSize /
    // renderSize.
    c.fsrMotionVectorScale = {1.0f, 1.0f};
    // 입력 motion에 jitter가 없다(JITTERED_MV 0 — 상쇄 없음).
    c.fsrMotionVectorJitterCancellation = {0.0f, 0.0f};
    const int32 phases = FsrJitterPhaseCount(in.renderSize.x, in.upscaleSize.x);
    if (in.reset || c.fsrJitterSequenceLength == 0.0f) {
        c.fsrJitterSequenceLength = static_cast<float>(phases);
    } else {
        const int32 delta = phases - static_cast<int32>(c.fsrJitterSequenceLength);
        if (delta > 0) {
            c.fsrJitterSequenceLength += 1.0f;
        } else if (delta < 0) {
            c.fsrJitterSequenceLength -= 1.0f;
        }
    }

    c.fsrDeltaTime = math::Clamp(in.deltaTime, 0.0f, 1.0f);
    c.fsrFrameIndex = in.reset ? 0.0f : c.fsrFrameIndex + 1.0f;
    c.fsrVelocityFactor = 1.0f;
    c.fsrReactivenessScale = 1.0f;
    c.fsrShadingChangeScale = 1.0f;
    c.fsrAccumulationAddedPerFrame = FsrDefaultAccumulationAddedPerFrame;
    c.fsrMinDisocclusionAccumulation = FsrDefaultMinDisocclusionAccumulation;
    c.fsrInputOffset = {in.inputOffset.x, in.inputOffset.y, 0, 0};
}

} // namespace rocks::render
