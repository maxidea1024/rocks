#include "TemporalAASelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/TemporalAA.h>
#include <Renderer/Upscaler.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 taaFailures = 0;
const char* taaBackendName = "";

void TaaCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++taaFailures;
        printf("  [FAIL] %s: %s\n", taaBackendName, what);
    }
}

// 대조 허용(29.9절 — half 저장 상대 2⁻¹⁰ + 양자화 1 ulp + float 연산 순서)이다.
// antighost 판정(history 알파 > 0)의 동점 폭이다. 이웃 알파가 1인 texel 중심 표본은 수동 bilinear의
// float 반올림으로 ±1e-7 크기 알파가 되어 장치마다 갈린다 — 이 폭 안이면 두 갈래를 모두 펼친다
// (29.9절 — FXAA 동점과 같은 방식).
constexpr float TaaGhostTieWidth = 1.0e-4f;
// 깊이 cross 거리(MainUpsampling 1, Main 2)와 + 모양 이웃 번호다.
constexpr int32 TaaUpsampleCross = 1;
constexpr int32 TaaMainCross = 2;
constexpr uint32 TaaPlusIndexes[5] = {1, 3, 4, 5, 7};
// (j) 사슬 출력 모서리의 빨강 하한(clear 검정이면 0 — 장면 대각 띠는 tone map 뒤 훨씬 밝다)이다.
constexpr uint8 TaaDisplayClearLimit = 16;
// (c) 분수 이동 시험의 카메라 이동(픽셀, clip y 위 — 정수·반 픽셀에서 먼 값)이다.
constexpr double TaaFractionalMoveX = 0.3;
constexpr double TaaFractionalMoveY = 0.45;
constexpr float TaaAbsoluteTolerance = 2.0e-4f;
constexpr float TaaRelativeTolerance = 3.0f / 1024.0f;
// 셰이더 상수(PostTemporalAA.rsf)다 — 식을 바꾸면 둘 다 바꾼다.
constexpr float TaaCurrentFrameWeight = 0.04f;
constexpr float TaaVelocityBlend = 0.2f;
// 반응 AA 스텐실 bit와 그 화소의 이번 프레임 비율(53.8절 FU8)이다.
constexpr uint8 TaaResponsiveStencil = 8;
constexpr float TaaResponsiveBlend = 0.25f;
constexpr float TaaVelocityBlendRange = 40.0f;
constexpr float TaaMinContribution = 0.01f;
constexpr float TaaVelocityFilterScale = 0.1f;
constexpr float TaaDistanceThresholdLow = 1.51f;
constexpr float TaaDistanceThresholdHigh = 1.3f;
constexpr float TaaHdrWeightBias = 4.0f;
constexpr float TaaMaxHalf = 65504.0f;
constexpr float TaaQuantizationError = 1.0f / 1024.0f;
constexpr float TaaRand16Scale = 1.0f / 65536.0f;
constexpr uint32 TaaMantissaMask = 0x007FFFFFu;
constexpr uint32 TaaQuantizationPeriod = 8;
// 해 원반 장면(29.9절 해 원반 안정)이다.
constexpr float TaaSunRadius = 3.0f;
constexpr float TaaSunLuminance = 60000.0f;
constexpr float TaaSkyLuminance = 0.5f;
constexpr uint32 TaaSunFrameCount = 16;
constexpr float TaaSunPixelTolerance = 0.1f;
constexpr int32 TaaOffsets[9][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {0, 0},
                                    {1, 0},   {-1, 1}, {0, 1},  {1, 1}};

// RGBA float 영상이다(깊이는 r, velocity는 rg만 쓴다). half 텍스처의 값은 half로 반올림해 둔다.
struct TaaImage {
    explicit TaaImage(Allocator& allocator) noexcept : values(allocator), halves(allocator) {
    }

    int32 width = 0;
    int32 height = 0;
    Array<float> values;
    // readback한 half bit(cut 잔상 bit 대조)다.
    Array<uint16> halves;

    bool Reset(int32 newWidth, int32 newHeight) noexcept {
        width = newWidth;
        height = newHeight;
        values.Clear();
        if (!values.TryResize(static_cast<usize>(newWidth) * static_cast<usize>(newHeight) * 4)) {
            return false;
        }

        for (float& value : values) {
            value = 0.0f;
        }

        return true;
    }

    float At(int32 x, int32 y, uint32 channel) const noexcept {
        return values[(static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x)) *
                          4 +
                      channel];
    }

    void Set(int32 x, int32 y, uint32 channel, float value) noexcept {
        values[(static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x)) * 4 +
               channel] = value;
    }
};

float TaaRoundHalf(float value) noexcept {
    return platform::PlatformMath::HalfToFloat(platform::PlatformMath::FloatToHalf(value));
}

int32 TaaClampInt(int32 value, int32 low, int32 high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

float TaaMinF(float a, float b) noexcept {
    return a < b ? a : b;
}

float TaaMaxF(float a, float b) noexcept {
    return a > b ? a : b;
}

float TaaAbsF(float value) noexcept {
    return value < 0.0f ? -value : value;
}

float TaaLerp(float a, float b, float t) noexcept {
    return a + t * (b - a);
}

// PostTemporalAA.rsf TemporalSaturate(D3D saturate — NaN → 0)다.
float TaaSaturate(float value) noexcept {
    return value > 0.0f ? TaaMinF(value, 1.0f) : 0.0f;
}

float TaaFloor(float value) noexcept {
    return platform::PlatformMath::Floor(value);
}

uint32 TaaFloatBits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

float TaaBitsFloat(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

void TaaRgbToYCoCg(const float (&rgb)[3], float (&out)[3]) noexcept {
    out[0] = rgb[0] * 1.0f + rgb[1] * 2.0f + rgb[2] * 1.0f;
    out[1] = rgb[0] * 2.0f + rgb[1] * 0.0f + rgb[2] * -2.0f;
    out[2] = rgb[0] * -1.0f + rgb[1] * 2.0f + rgb[2] * -1.0f;
}

float TaaHdrWeight(float luma, float exposure) noexcept {
    return 1.0f / (luma * exposure + TaaHdrWeightBias);
}

float TaaKernel(float u2, float dx, float dy) noexcept {
    const float x2 = TaaSaturate(u2 * (dx * dx + dy * dy));
    return (0.905f * x2 - 1.9f) * x2 + 1.0f;
}

// UE RandomPCG.ush Rand3DPCG16의 x다.
uint32 TaaRandom(int32 x, int32 y, int32 z) noexcept {
    uint32 v[3] = {static_cast<uint32>(x), static_cast<uint32>(y), static_cast<uint32>(z)};
    for (uint32& component : v) {
        component = component * 1664525u + 1013904223u;
    }

    v[0] += v[1] * v[2];
    v[1] += v[2] * v[0];
    v[2] += v[0] * v[1];
    v[0] += v[1] * v[2];
    v[1] += v[2] * v[0];
    v[2] += v[0] * v[1];
    return v[0] >> 16u;
}

// PostCommon.rsh PostLoadBilinear다(RGBA).
void TaaLoadBilinear(const TaaImage& image, float u, float v, float (&out)[4]) noexcept {
    const float px = u * static_cast<float>(image.width) - 0.5f;
    const float py = v * static_cast<float>(image.height) - 0.5f;
    const float bx = TaaFloor(px);
    const float by = TaaFloor(py);
    const float fx = px - bx;
    const float fy = py - by;
    const int32 x0 = TaaClampInt(static_cast<int32>(bx), 0, image.width - 1);
    const int32 y0 = TaaClampInt(static_cast<int32>(by), 0, image.height - 1);
    const int32 x1 = TaaClampInt(static_cast<int32>(bx) + 1, 0, image.width - 1);
    const int32 y1 = TaaClampInt(static_cast<int32>(by) + 1, 0, image.height - 1);
    for (uint32 channel = 0; channel < 4; ++channel) {
        const float top = TaaLerp(image.At(x0, y0, channel), image.At(x1, y0, channel), fx);
        const float bottom = TaaLerp(image.At(x0, y1, channel), image.At(x1, y1, channel), fx);
        out[channel] = TaaLerp(top, bottom, fy);
    }
}

// PostTemporalAA.rsf TemporalSampleHistory다.
void TaaSampleHistory(const TaaImage& history, float u, float v, float (&out)[4]) noexcept {
    const float sizeX = static_cast<float>(history.width);
    const float sizeY = static_cast<float>(history.height);
    const float rcpX = 1.0f / sizeX;
    const float rcpY = 1.0f / sizeY;
    const float minU = 0.5f * rcpX;
    const float minV = 0.5f * rcpY;
    const float maxU = (sizeX - 0.5f) * rcpX;
    const float maxV = (sizeY - 0.5f) * rcpY;
    u = TaaMinF(TaaMaxF(u, minU), maxU);
    v = TaaMinF(TaaMaxF(v, minV), maxV);
    const float pixel[2] = {u * sizeX, v * sizeY};
    const float rcp[2] = {rcpX, rcpY};
    float f[2];
    float f2[2];
    float shift[2];
    float center[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        const float base = TaaFloor(pixel[axis] - 0.5f) + 1.0f;
        f[axis] = pixel[axis] - base;
        f2[axis] = f[axis] * f[axis];
        shift[axis] = ((1.25f - f2[axis]) * f[axis] + 0.5f) * rcp[axis];
        center[axis] = (base - 0.5f) * rcp[axis];
    }

    float w0[2];
    float w3[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        const float t0 = (0.25f * f2[axis] - 0.0625f) * (1.125f - 0.5f * f2[1 - axis]);
        const float twoF = f[axis] + f[axis];
        w0[axis] = t0 - twoF * t0;
        w3[axis] = t0 + twoF * t0;
    }

    const float positions[5][2] = {{TaaMaxF(center[0] - rcpX, minU), center[1] + shift[1]},
                                   {TaaMinF(center[0] + 2.0f * rcpX, maxU), center[1] + shift[1]},
                                   {center[0] + shift[0], center[1] + shift[1]},
                                   {center[0] + shift[0], TaaMaxF(center[1] - rcpY, minV)},
                                   {center[0] + shift[0], TaaMinF(center[1] + 2.0f * rcpY, maxV)}};
    const float weights[5] = {w0[0], w3[0], 1.0f - w0[0] - w3[0] - w0[1] - w3[1], w0[1], w3[1]};
    for (float& channel : out) {
        channel = 0.0f;
    }

    for (uint32 index = 0; index < 5; ++index) {
        float sample[4];
        TaaLoadBilinear(history, positions[index][0], positions[index][1], sample);
        for (uint32 channel = 0; channel < 4; ++channel) {
            out[channel] += sample[channel] * weights[index];
        }
    }
}

// 한 view 한 프레임의 입력이다(CPU 이식과 GPU 실행이 같이 쓴다).
struct TaaFrameInputs {
    const TaaImage* scene = nullptr;
    const TaaImage* depth = nullptr;
    // null이면 velocity 없음(GPU는 표지 bit — 전부 정적)이다.
    const TaaImage* velocity = nullptr;
    // 0이 아닌 r이 반응 AA 화소다. null이면 스텐실을 묶지 않는다.
    const TaaImage* responsive = nullptr;
    // null이면 history 없음이다. reset이면 GPU에 묶지만 결과에 들어가지 않는다.
    const TaaImage* history = nullptr;
    render::RenderHandle historyHandle;
    bool hasExposure = false;
    float exposure = 1.0f;
    IntVec2 viewMin;
    IntVec2 renderSize;
    IntVec2 outputSize;
    Vec2 jitter;
    Mat4d clipToPrevClip = Mat4d::Identity();
    float preExposure = 1.0f;
    float historyPreExposure = 1.0f;
    uint32 frameIndex = 0;
    bool reset = true;
    // MainUpsampling인가(거짓이면 Main — outputSize = renderSize, 29.9절 RS6d2)다.
    bool upsampling = true;
    // 0이 아니면 TAA를 후처리 사슬 전체(AddPostChainPasses, 그 크기 출력 — Main 뒤 spatial
    // upscale)로 돌린다(j). TAA history readback은 같다.
    IntVec2 chainOutputSize;
    // 알파 전파(46.4절 HO1 — 표지 bit 8): history 알파가 장면 a이고 antighost가 없다(k).
    bool propagateAlpha = false;
};

bool TaaIsDynamic(const TaaImage* velocity, int32 x, int32 y) noexcept {
    if (velocity == nullptr) {
        return false;
    }

    const int32 cx = TaaClampInt(x, 0, velocity->width - 1);
    const int32 cy = TaaClampInt(y, 0, velocity->height - 1);
    return velocity->At(cx, cy, 0) < render::RendererVelocityNotWrittenMarker;
}

float TaaDepthAt(const TaaImage& depth, int32 x, int32 y) noexcept {
    return depth.At(TaaClampInt(x, 0, depth.width - 1), TaaClampInt(y, 0, depth.height - 1), 0);
}

// PostTemporalAA.rsf TemporalAAOutputPixel의 CPU float 이식(출력 픽셀 하나, half 저장 전 —
// in.upsampling이 MainUpsampling·Main을 고른다)이다. flipGhostTie가 참이면 동점 폭 안 antighost
// 판정을 뒤집는다. tie는 그 판정이 동점 폭 안이었는가다.
void CpuTemporalPixel(const TaaFrameInputs& in, int32 x, int32 y, bool flipGhostTie, bool& tie,
                      float (&result)[4]) noexcept {
    const TaaImage& scene = *in.scene;
    const bool history = in.history != nullptr && !in.reset;
    const bool cut = !history;
    const float outputX = static_cast<float>(in.outputSize.x);
    const float outputY = static_cast<float>(in.outputSize.y);
    const float renderX = static_cast<float>(in.renderSize.x);
    const float renderY = static_cast<float>(in.renderSize.y);
    const float upscaleFactor = outputX / renderX;
    const float screenPercentage = renderX / outputX;
    const bool downsample =
        in.upsampling && (in.renderSize.x > in.outputSize.x || in.renderSize.y > in.outputSize.y);
    const float oneOverPreExposure = 1.0f / in.preExposure;
    const float exposure = (in.hasExposure ? in.exposure : 1.0f) * oneOverPreExposure;

    const float uvX = (static_cast<float>(x) + 0.5f) * (1.0f / outputX);
    const float uvY = (static_cast<float>(y) + 0.5f) * (1.0f / outputY);
    const float screenX = uvX * 2.0f - 1.0f;
    const float screenY = 1.0f - uvY * 2.0f;
    const float ppcoX = uvX * renderX + in.jitter.x;
    const float ppcoY = uvY * renderY + in.jitter.y;
    const float dkoX = ppcoX - (TaaFloor(ppcoX) + 0.5f);
    const float dkoY = ppcoY - (TaaFloor(ppcoY) + 0.5f);
    const int32 nearestX = in.viewMin.x + (in.upsampling ? static_cast<int32>(TaaFloor(ppcoX)) : x);
    const int32 nearestY = in.viewMin.y + (in.upsampling ? static_cast<int32>(TaaFloor(ppcoY)) : y);

    // 깊이 cross(MainUpsampling 1, Main 2)다.
    const int32 cross = in.upsampling ? TaaUpsampleCross : TaaMainCross;
    float posZ = TaaDepthAt(*in.depth, nearestX, nearestY);
    int32 velocityOffsetX = 0;
    int32 velocityOffsetY = 0;
    {
        const float depths[4] = {TaaDepthAt(*in.depth, nearestX - cross, nearestY - cross),
                                 TaaDepthAt(*in.depth, nearestX + cross, nearestY - cross),
                                 TaaDepthAt(*in.depth, nearestX - cross, nearestY + cross),
                                 TaaDepthAt(*in.depth, nearestX + cross, nearestY + cross)};
        int32 offsetX = cross;
        int32 offsetY = cross;
        int32 offsetXx = cross;
        if (depths[0] > depths[1]) {
            offsetXx = -cross;
        }

        if (depths[2] > depths[3]) {
            offsetX = -cross;
        }

        const float depthsXY = TaaMaxF(depths[0], depths[1]);
        const float depthsZW = TaaMaxF(depths[2], depths[3]);
        if (depthsXY > depthsZW) {
            offsetY = -cross;
            offsetX = offsetXx;
        }

        const float depthsXYZW = TaaMaxF(depthsXY, depthsZW);
        if (depthsXYZW > posZ) {
            velocityOffsetX = offsetX;
            velocityOffsetY = offsetY;
            posZ = depthsXYZW;
        }
    }

    // 하늘은 HDR 가중 없이 섞는다(29.9절 해 원반 안정).
    const float weightExposure = posZ > 0.0f ? exposure : 0.0f;

    // 재투영이다.
    const Mat4d& matrix = history ? in.clipToPrevClip : Mat4d::Identity();
    const float position[4] = {screenX, screenY, posZ, 1.0f};
    float prevClip[4];
    for (int column = 0; column < 4; ++column) {
        float sum = 0.0f;
        for (int row = 0; row < 4; ++row) {
            sum += position[row] * static_cast<float>(matrix.At(row, column));
        }

        prevClip[column] = sum;
    }

    float backX = screenX - prevClip[0] / prevClip[3];
    float backY = screenY - prevClip[1] / prevClip[3];
    if (in.velocity != nullptr) {
        const int32 vx = TaaClampInt(nearestX + velocityOffsetX, 0, in.velocity->width - 1);
        const int32 vy = TaaClampInt(nearestY + velocityOffsetY, 0, in.velocity->height - 1);
        const float encodedX = in.velocity->At(vx, vy, 0);
        const float encodedY = in.velocity->At(vx, vy, 1);
        if (encodedX < render::RendererVelocityNotWrittenMarker) {
            backX = -2.0f * encodedX;
            backY = 2.0f * encodedY;
        }
    }

    const float backTempX = backX * outputX;
    const float backTempY = backY * outputY;
    const float velocity =
        platform::PlatformMath::Sqrt(backTempX * backTempX + backTempY * backTempY);
    const float historyScreenX = screenX - backX;
    const float historyScreenY = screenY - backY;
    const bool offScreen = TaaMaxF(TaaAbsF(historyScreenX), TaaAbsF(historyScreenY)) >= 1.0f;

    // 이웃과 상자(MainUpsampling SAMPLE_DISTANCE, Main MIN_MAX + 모양)다.
    float neighbors[9][3];
    float neighborAlphas[9];
    for (uint32 index = 0; index < 9; ++index) {
        const int32 cx = TaaClampInt(nearestX + TaaOffsets[index][0], in.viewMin.x,
                                     in.viewMin.x + in.renderSize.x - 1);
        const int32 cy = TaaClampInt(nearestY + TaaOffsets[index][1], in.viewMin.y,
                                     in.viewMin.y + in.renderSize.y - 1);
        const float rgb[3] = {scene.At(cx, cy, 0), scene.At(cx, cy, 1), scene.At(cx, cy, 2)};
        TaaRgbToYCoCg(rgb, neighbors[index]);
        neighborAlphas[index] = scene.At(cx, cy, 3);
    }

    float neighborMin[3] = {neighbors[4][0], neighbors[4][1], neighbors[4][2]};
    float neighborMax[3] = {neighbors[4][0], neighbors[4][1], neighbors[4][2]};
    float alphaMin = neighborAlphas[4];
    float alphaMax = neighborAlphas[4];
    const float threshold =
        TaaLerp(TaaDistanceThresholdLow, TaaDistanceThresholdHigh, upscaleFactor - 1.0f);
    for (uint32 index = 0; index < 9; ++index) {
        if (index == 4 || !in.upsampling) {
            continue;
        }

        const float dx = static_cast<float>(TaaOffsets[index][0]) - dkoX;
        const float dy = static_cast<float>(TaaOffsets[index][1]) - dkoY;
        if (dx * dx + dy * dy < threshold * threshold) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                neighborMin[channel] = TaaMinF(neighborMin[channel], neighbors[index][channel]);
                neighborMax[channel] = TaaMaxF(neighborMax[channel], neighbors[index][channel]);
            }

            alphaMin = TaaMinF(alphaMin, neighborAlphas[index]);
            alphaMax = TaaMaxF(alphaMax, neighborAlphas[index]);
        }
    }

    if (!in.upsampling) {
        for (const uint32 index : TaaPlusIndexes) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                neighborMin[channel] = TaaMinF(neighborMin[channel], neighbors[index][channel]);
                neighborMax[channel] = TaaMaxF(neighborMax[channel], neighbors[index][channel]);
            }

            alphaMin = TaaMinF(alphaMin, neighborAlphas[index]);
            alphaMax = TaaMaxF(alphaMax, neighborAlphas[index]);
        }
    }

    // history다(reset이면 장면 색이 자리를 채우지만 결과에 들어가지 않는다 — 0으로 둔다).
    float rawHistory[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (history) {
        TaaSampleHistory(*in.history, historyScreenX * 0.5f + 0.5f, historyScreenY * -0.5f + 0.5f,
                         rawHistory);
    }

    const float correction = history ? in.preExposure / in.historyPreExposure : 1.0f;
    const float corrected[3] = {rawHistory[0] * correction, rawHistory[1] * correction,
                                rawHistory[2] * correction};
    float historyColor[3];
    TaaRgbToYCoCg(corrected, historyColor);

    const bool dynamic4 = TaaIsDynamic(in.velocity, nearestX, nearestY);
    const bool dynamicAny = TaaIsDynamic(in.velocity, nearestX, nearestY - 1) ||
                            TaaIsDynamic(in.velocity, nearestX - 1, nearestY) || dynamic4 ||
                            TaaIsDynamic(in.velocity, nearestX + 1, nearestY) ||
                            TaaIsDynamic(in.velocity, nearestX, nearestY + 1);
    // 알파 전파면 history 알파가 장면 a라 antighost가 없다(PostTemporalAA.rsf TemporalFlagAlpha).
    bool ghost = rawHistory[3] > 0.0f;
    tie = !in.propagateAlpha && !offScreen && !cut && !dynamicAny &&
          TaaAbsF(rawHistory[3]) < TaaGhostTieWidth;
    if (tie && flipGhostTie) {
        ghost = !ghost;
    }

    const bool ignoreHistory = offScreen || cut || (!in.propagateAlpha && !dynamicAny && ghost);
    const float lumaHistory = historyColor[0];
    for (uint32 channel = 0; channel < 3; ++channel) {
        historyColor[channel] =
            TaaMinF(TaaMaxF(historyColor[channel], neighborMin[channel]), neighborMax[channel]);
    }

    float historyAlpha = TaaMinF(TaaMaxF(rawHistory[3], alphaMin), alphaMax);
    float filteredSum[3] = {0.0f, 0.0f, 0.0f};
    float filteredAlphaSum = 0.0f;
    float weightSum = 0.0f;
    float filteredTemporalWeight = 1.0f;
    if (in.upsampling) {
        float invFilterScaleFactor = ignoreHistory ? 0.0f : 1.0f;
        invFilterScaleFactor -= (velocity * upscaleFactor) * TaaVelocityFilterScale;
        invFilterScaleFactor = TaaMaxF(invFilterScaleFactor, screenPercentage);
        float u2 = upscaleFactor * upscaleFactor;
        if (!downsample) {
            u2 *= invFilterScaleFactor * invFilterScaleFactor;
        }

        for (uint32 tap = 0; tap < 9; ++tap) {
            const float spatial = TaaKernel(u2, static_cast<float>(TaaOffsets[tap][0]) - dkoX,
                                            static_cast<float>(TaaOffsets[tap][1]) - dkoY);
            const float weight = spatial * TaaHdrWeight(neighbors[tap][0], weightExposure);
            for (uint32 channel = 0; channel < 3; ++channel) {
                filteredSum[channel] += weight * neighbors[tap][channel];
            }

            filteredAlphaSum += weight * neighborAlphas[tap];
            weightSum += weight;
        }

        const float pixelWeight = TaaKernel(u2, dkoX, dkoY);
        filteredTemporalWeight = downsample ? pixelWeight : u2 * pixelWeight;
    } else {
        // + 모양 Gaussian(정규화 없는 exp — 나눗셈에서 지워진다)이다.
        for (const uint32 tap : TaaPlusIndexes) {
            const float dx = static_cast<float>(TaaOffsets[tap][0]) - in.jitter.x;
            const float dy = static_cast<float>(TaaOffsets[tap][1]) - in.jitter.y;
            const float spatial = static_cast<float>(platform::PlatformMath::Exp(
                -render::TemporalMainGaussianScale * static_cast<double>(dx * dx + dy * dy)));
            const float weight = spatial * TaaHdrWeight(neighbors[tap][0], weightExposure);
            for (uint32 channel = 0; channel < 3; ++channel) {
                filteredSum[channel] += weight * neighbors[tap][channel];
            }

            filteredAlphaSum += weight * neighborAlphas[tap];
            weightSum += weight;
        }
    }

    const float rcpWeight = 1.0f / weightSum;
    const float filtered[3] = {filteredSum[0] * rcpWeight, filteredSum[1] * rcpWeight,
                               filteredSum[2] * rcpWeight};
    const float filteredAlpha = filteredAlphaSum * rcpWeight;
    float blendFinal = filteredTemporalWeight * TaaCurrentFrameWeight;
    blendFinal =
        TaaLerp(blendFinal, TaaVelocityBlend, TaaSaturate(velocity / TaaVelocityBlendRange));
    blendFinal = TaaMaxF(blendFinal, TaaSaturate(TaaMinContribution * lumaHistory /
                                                 TaaAbsF(filtered[0] - lumaHistory)));
    if (in.responsive != nullptr &&
        in.responsive->At(TaaClampInt(nearestX, 0, in.responsive->width - 1),
                          TaaClampInt(nearestY, 0, in.responsive->height - 1), 0) != 0.0f) {
        blendFinal = TaaResponsiveBlend;
    }

    if (cut) {
        blendFinal = 1.0f;
    }

    if (ignoreHistory) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            historyColor[channel] = filtered[channel];
        }

        historyAlpha = filteredAlpha;
    }

    const float historyWeight = TaaHdrWeight(historyColor[0], weightExposure);
    const float filterWeight = TaaHdrWeight(filtered[0], weightExposure);
    float blendA = (1.0f - blendFinal) * historyWeight;
    float blendB = blendFinal * filterWeight;
    const float rcpBlend = 1.0f / (blendA + blendB);
    blendA *= rcpBlend;
    blendB *= rcpBlend;
    float blended[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        blended[channel] = historyColor[channel] * blendA + filtered[channel] * blendB;
    }

    const float luma = blended[0] * 0.25f;
    const float co = blended[1] * 0.25f;
    const float cg = blended[2] * 0.25f;
    const float rgb[3] = {luma + co - cg, luma + cg, luma - co - cg};
    const uint32 random =
        TaaRandom(x, y, static_cast<int32>(in.frameIndex % TaaQuantizationPeriod));
    const float grain = static_cast<float>(random) * TaaRand16Scale;
    for (uint32 channel = 0; channel < 3; ++channel) {
        float value = rgb[channel] > 0.0f ? rgb[channel] : 0.0f;
        value = TaaMinF(TaaMaxHalf, value);
        const float error =
            TaaBitsFloat(TaaFloatBits(value * TaaQuantizationError) & ~TaaMantissaMask);
        result[channel] = value + error * grain;
    }

    result[3] = in.propagateAlpha ? TaaSaturate(historyAlpha * blendA + filteredAlpha * blendB)
                                  : (dynamic4 ? 1.0f : 0.0f);
}

struct TaaRig {
    TaaRig(graphics::Device& device, Allocator& allocator) noexcept
        : device(device), allocator(allocator), handles(allocator), pool(allocator, device),
          arena(allocator), cache(allocator, device), removals(allocator) {
    }

    graphics::Device& device;
    Allocator& allocator;
    render::RenderHandleTable handles;
    render::GraphResourcePool pool;
    FrameArena arena;
    render::PipelineCache cache;
    render::PostChainShaders post;
    Array<render::RenderHandle> removals;
    uint64 frame = 0;

    void Retire(render::RenderHandle handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        auto begun = handles.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            (void)removals.TryPushBack(handle);
        }
    }

    render::RenderHandle Create(const graphics::TextureDesc& desc,
                                Span<const uint8> bytes) noexcept {
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
        auto created = device.CreateTexture(desc, bytes);
        if (!handle || !created || !handles.BindTexture(handle.Value(), created.Value())) {
            if (created) {
                device.Retire(created.Value());
            }

            return render::RenderHandle{};
        }

        return handle.Value();
    }
};

// half RGBA(또는 RG) 텍스처를 올린다.
render::RenderHandle UploadHalf(TaaRig& rig, const TaaImage& image, uint32 channels,
                                graphics::PixelFormat format) noexcept {
    Array<uint16> texels(rig.allocator);
    const usize count = static_cast<usize>(image.width) * static_cast<usize>(image.height);
    if (!texels.TryResize(count * channels)) {
        return render::RenderHandle{};
    }

    for (usize index = 0; index < count; ++index) {
        for (uint32 channel = 0; channel < channels; ++channel) {
            texels[index * channels + channel] =
                platform::PlatformMath::FloatToHalf(image.values[index * 4 + channel]);
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(image.width);
    desc.height = static_cast<uint32>(image.height);
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    return rig.Create(desc, Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                              texels.Size() * sizeof(uint16)));
}

render::RenderHandle UploadDepth(TaaRig& rig, const TaaImage& image) noexcept {
    Array<float> texels(rig.allocator);
    const usize count = static_cast<usize>(image.width) * static_cast<usize>(image.height);
    if (!texels.TryResize(count)) {
        return render::RenderHandle{};
    }

    for (usize index = 0; index < count; ++index) {
        texels[index] = image.values[index * 4];
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(image.width);
    desc.height = static_cast<uint32>(image.height);
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::Sampled;
    return rig.Create(desc, Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                              texels.Size() * sizeof(float)));
}

// 반응 AA 스텐실이다. 값은 두 번째 성분에 있다: 반응 화소는 그 bit만, 나머지는 그 bit만 뺀 값이고
// 첫 성분은 그 반대라 성분이나 bit를 잘못 읽으면 드러난다.
render::RenderHandle UploadStencil(TaaRig& rig, const TaaImage& image) noexcept {
    Array<uint8> texels(rig.allocator);
    const usize count = static_cast<usize>(image.width) * static_cast<usize>(image.height);
    if (!texels.TryResize(count * 2)) {
        return render::RenderHandle{};
    }

    constexpr uint8 Others = static_cast<uint8>(0xFF - TaaResponsiveStencil);
    for (usize index = 0; index < count; ++index) {
        const bool responsive = image.values[index * 4] != 0.0f;
        texels[index * 2] = responsive ? Others : TaaResponsiveStencil;
        texels[index * 2 + 1] = responsive ? TaaResponsiveStencil : Others;
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(image.width);
    desc.height = static_cast<uint32>(image.height);
    desc.format = graphics::PixelFormat::RG8Uint;
    desc.usage = graphics::TextureUsage::Sampled;
    return rig.Create(desc, texels.View());
}

render::RenderHandle UploadExposure(TaaRig& rig, float exposure) noexcept {
    const float texel[4] = {exposure, exposure, 0.0f, 1.0f};
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = render::PostExposureFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    return rig.Create(desc,
                      Span<const uint8>(reinterpret_cast<const uint8*>(texel), sizeof(texel)));
}

bool ReadHistory(TaaRig& rig, render::RenderHandle handle, IntVec2 size, TaaImage& out) noexcept {
    auto texture = rig.handles.Texture(handle);
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    out.halves.Clear();
    if (!texture || !out.Reset(size.x, size.y) || !out.halves.TryResize(count * 4) ||
        !rig.device
             .ReadTexture(texture.Value(), 0, 0,
                          Span<uint8>(reinterpret_cast<uint8*>(out.halves.Data()),
                                      out.halves.Size() * sizeof(uint16)))
             .IsOk()) {
        return false;
    }

    for (usize index = 0; index < count * 4; ++index) {
        out.values[index] = platform::PlatformMath::HalfToFloat(out.halves[index]);
    }

    return true;
}

// 한 그래프에 view 하나·둘의 TAA를 돌리고 출력(handle — 다음 history)과 readback을 돌려준다.
bool RunTaaGraph(TaaRig& rig, Span<const TaaFrameInputs> views, render::RenderHandle* outputs,
                 TaaImage* const* images) noexcept {
    constexpr usize MaxViews = 2;
    render::RenderHandle created[MaxViews][5];
    render::RenderHandle displayHandles[MaxViews]{};
    bool ok = views.Size() >= 1 && views.Size() <= MaxViews;
    for (usize index = 0; ok && index < views.Size(); ++index) {
        const TaaFrameInputs& view = views[index];
        created[index][0] = UploadHalf(rig, *view.scene, 4, graphics::PixelFormat::RGBA16Float);
        created[index][1] = UploadDepth(rig, *view.depth);
        created[index][2] = view.velocity != nullptr ? UploadHalf(rig, *view.velocity, 2,
                                                                  graphics::PixelFormat::RG16Float)
                                                     : render::RenderHandle{};
        created[index][3] =
            view.hasExposure ? UploadExposure(rig, view.exposure) : render::RenderHandle{};
        created[index][4] = view.responsive != nullptr ? UploadStencil(rig, *view.responsive)
                                                       : render::RenderHandle{};
        ok = !created[index][0].IsNull() && !created[index][1].IsNull() &&
             (view.responsive == nullptr || !created[index][4].IsNull()) &&
             (view.velocity == nullptr || !created[index][2].IsNull()) &&
             (!view.hasExposure || !created[index][3].IsNull());
        outputs[index] = render::RenderHandle{};
    }

    TaaCheck(ok, "the TAA inputs are created");
    if (ok) {
        auto cleared = rig.arena.Reset();
        (void)cleared;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &rig.device;
        graphDesc.handles = &rig.handles;
        graphDesc.pool = &rig.pool;
        graphDesc.arena = &rig.arena;
        graphDesc.frame = ++rig.frame;
        render::RenderGraph graph(graphDesc);
        render::GraphTexture written[MaxViews]{};
        render::GraphTexture displays[MaxViews]{};
        // 사슬 모드 설정(j — TAA Main, 나머지는 기본)이다. AddPostChainPasses 동안만 읽는다.
        render::PostSettings chainSettings;
        chainSettings.antiAliasing = render::AntiAliasingMethod::TemporalAA;
        chainSettings.temporalUpsampling = false;
        for (usize index = 0; ok && index < views.Size(); ++index) {
            const TaaFrameInputs& view = views[index];
            render::UpscaleInputs inputs;
            auto scene = graph.ImportTexture(created[index][0], "TaaTestScene");
            auto depth = graph.ImportTexture(created[index][1], "TaaTestDepth");
            ok = scene.IsOk() && depth.IsOk();
            inputs.color = scene ? scene.Value() : render::GraphTexture{};
            inputs.depth = depth ? depth.Value() : render::GraphTexture{};
            if (ok && !created[index][2].IsNull()) {
                auto velocity = graph.ImportTexture(created[index][2], "TaaTestVelocity");
                ok = velocity.IsOk();
                inputs.motion = velocity ? velocity.Value() : render::GraphTexture{};
            }

            if (ok && !created[index][3].IsNull()) {
                auto exposure = graph.ImportTexture(created[index][3], "TaaTestExposure");
                ok = exposure.IsOk();
                inputs.exposure = exposure ? exposure.Value() : render::GraphTexture{};
            }

            if (ok && !created[index][4].IsNull()) {
                auto stencil = graph.ImportTexture(created[index][4], "TaaTestStencil");
                auto stencilView =
                    stencil ? graph.CreateTextureView(stencil.Value(), graphics::TextureViewDesc{})
                            : Result<render::GraphTextureView>::Failure(stencil.Error());
                ok = stencilView.IsOk();
                inputs.stencil = stencilView ? stencilView.Value() : render::GraphTextureView{};
            }

            if (ok && !view.historyHandle.IsNull()) {
                auto history = graph.ImportTexture(view.historyHandle, "TaaTestHistory");
                ok = history.IsOk();
                inputs.history = history ? history.Value() : render::GraphTexture{};
                inputs.historySize = IntVec2(view.history->width, view.history->height);
                inputs.historyPreExposure = view.historyPreExposure;
            }

            inputs.colorRectMin = view.viewMin;
            inputs.colorExtent = IntVec2(view.scene->width, view.scene->height);
            inputs.renderSize = view.renderSize;
            inputs.outputSize = view.outputSize;
            inputs.jitter = view.jitter;
            inputs.clipToPrevClip = view.clipToPrevClip;
            inputs.preExposure = view.preExposure;
            inputs.frameIndex = view.frameIndex;
            inputs.resetHistory = view.reset;
            inputs.propagateAlpha = view.propagateAlpha;
            if (ok && view.chainOutputSize.x > 0) {
                // 사슬 전체(j): TAA Main → 노출·bloom·tone map → spatial upscale.
                graphics::TextureDesc displayDesc;
                displayDesc.width = static_cast<uint32>(view.chainOutputSize.x);
                displayDesc.height = static_cast<uint32>(view.chainOutputSize.y);
                displayDesc.format = render::RendererDisplayFormat;
                displayDesc.usage = graphics::TextureUsage::RenderTarget;
                auto display = graph.CreateTexture(displayDesc, "TaaTestDisplay");
                ok = display.IsOk();
                render::PostChainInputs chainInputs;
                chainInputs.sceneColor = inputs.color;
                chainInputs.sceneColorExtent = inputs.colorExtent;
                chainInputs.viewRectMin = view.viewMin;
                chainInputs.renderSize = view.renderSize;
                chainInputs.settings = &chainSettings;
                chainInputs.preExposure = view.preExposure;
                chainInputs.outputTexture = display ? display.Value() : render::GraphTexture{};
                chainInputs.outputSize = view.chainOutputSize;
                chainInputs.frameIndex = view.frameIndex;
                chainInputs.temporal.depth = inputs.depth;
                chainInputs.temporal.velocity = inputs.motion;
                chainInputs.temporal.stencil = inputs.stencil;
                chainInputs.temporal.exposure = inputs.exposure;
                chainInputs.temporal.history = inputs.history;
                chainInputs.temporal.historySize = inputs.historySize;
                chainInputs.temporal.historyPreExposure = inputs.historyPreExposure;
                chainInputs.temporal.clipToPrevClip = view.clipToPrevClip;
                chainInputs.temporal.jitter = view.jitter;
                chainInputs.temporal.reset = view.reset;
                auto chained =
                    ok ? render::AddPostChainPasses(graph, rig.cache, rig.post, chainInputs)
                       : Result<render::PostChainOutputs>::Failure(ErrorCode::InvalidArgument);
                ok = chained.IsOk();
                TaaCheck(ok && chained.Value().temporalHistorySize == view.renderSize,
                         "(j) the chain keeps the Main TAA history at the render size");
                written[index] = ok ? chained.Value().temporalHistory : render::GraphTexture{};
                displays[index] = ok ? display.Value() : render::GraphTexture{};
            } else if (ok) {
                render::TemporalUpscaler upscaler(
                    view.upsampling ? rig.post.temporal : rig.post.temporalMain, view.upsampling);
                auto output = upscaler.AddPasses(graph, rig.cache, inputs);
                ok = output.IsOk();
                written[index] = output ? output.Value() : render::GraphTexture{};
            }
        }

        TaaCheck(ok, "the TAA passes are added");
        render::RenderHandle shown[MaxViews]{};
        for (usize index = 0; ok && index < views.Size(); ++index) {
            auto exported = graph.ExportTexture(written[index]);
            ok = exported.IsOk();
            outputs[index] = exported ? exported.Value() : render::RenderHandle{};
            if (ok && !displays[index].IsNull()) {
                // 사슬 출력도 export해 그래프가 사슬 끝까지 돈다(크기 확인 뒤 버린다).
                auto display = graph.ExportTexture(displays[index]);
                ok = display.IsOk();
                shown[index] = display ? display.Value() : render::RenderHandle{};
            }
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        TaaCheck(executed.IsOk(), "the TAA graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
        for (usize index = 0; index < views.Size(); ++index) {
            displayHandles[index] = shown[index];
        }
    }

    TaaCheck(rig.device.WaitIdle().IsOk(), "the device finishes the TAA frame");
    // 사슬 출력(j): spatial upscale이 render 사각형(출력의 절반) 밖까지 출력 전체를 썼다 — 오른쪽
    // 아래 모서리가 clear 검정이 아니다(장면 그 자리는 대각 띠 0.8·0.3·0.15).
    for (usize index = 0; index < views.Size(); ++index) {
        if (displayHandles[index].IsNull()) {
            continue;
        }

        const IntVec2 size = views[index].chainOutputSize;
        Array<uint8> texels(rig.allocator);
        auto texture = rig.handles.Texture(displayHandles[index]);
        const bool read =
            ok && texture &&
            texels.TryResize(static_cast<usize>(size.x) * static_cast<usize>(size.y) * 4) &&
            rig.device.ReadTexture(texture.Value(), 0, 0, Span<uint8>(texels.Data(), texels.Size()))
                .IsOk();
        const usize corner = (static_cast<usize>(size.y - 1) * static_cast<usize>(size.x) +
                              static_cast<usize>(size.x - 1)) *
                             4;
        TaaCheck(read && texels[corner] > TaaDisplayClearLimit,
                 "(j) the post chain upscales the Main TAA output over the whole display");
        rig.Retire(displayHandles[index]);
    }

    for (usize index = 0; ok && index < views.Size(); ++index) {
        ok = ReadHistory(rig, outputs[index], views[index].outputSize, *images[index]);
    }

    TaaCheck(ok, "the TAA outputs read back");
    for (usize index = 0; index < views.Size(); ++index) {
        for (const render::RenderHandle handle : created[index]) {
            rig.Retire(handle);
        }
    }

    return ok;
}

// 알파는 표지(0·1)면 정확히, 알파 전파면 색과 같은 허용으로 본다.
bool PixelMatches(const TaaImage& gpu, int32 x, int32 y, const float (&expected)[4],
                  bool blendedAlpha) noexcept {
    bool same = gpu.At(x, y, 3) == expected[3];
    if (blendedAlpha) {
        const float reference = TaaRoundHalf(expected[3]);
        same = TaaAbsF(gpu.At(x, y, 3) - reference) <=
               TaaAbsoluteTolerance + TaaRelativeTolerance * TaaAbsF(reference);
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        const float reference = TaaRoundHalf(expected[channel]);
        const float actual = gpu.At(x, y, channel);
        same = same && TaaAbsF(actual - reference) <=
                           TaaAbsoluteTolerance + TaaRelativeTolerance * TaaAbsF(reference);
    }

    return same;
}

// GPU 출력 = CPU 이식(rgb 허용, 알파 정확 — antighost 동점은 두 갈래)인지 본다.
void CheckTaa(const TaaFrameInputs& in, const TaaImage& gpu, const char* what) noexcept {
    uint32 mismatches = 0;
    for (int32 y = 0; y < in.outputSize.y; ++y) {
        for (int32 x = 0; x < in.outputSize.x; ++x) {
            float expected[4];
            bool tie = false;
            CpuTemporalPixel(in, x, y, false, tie, expected);
            bool same = PixelMatches(gpu, x, y, expected, in.propagateAlpha);
            if (!same && tie) {
                float flipped[4];
                CpuTemporalPixel(in, x, y, true, tie, flipped);
                same = PixelMatches(gpu, x, y, flipped, in.propagateAlpha);
            }

            if (!same) {
                if (mismatches == 0) {
                    printf(
                        "    (%d, %d) GPU (%.6f, %.6f, %.6f, %.1f) CPU (%.6f, %.6f, %.6f, %.1f)\n",
                        x, y, gpu.At(x, y, 0), gpu.At(x, y, 1), gpu.At(x, y, 2), gpu.At(x, y, 3),
                        expected[0], expected[1], expected[2], expected[3]);
                }

                ++mismatches;
            }
        }
    }

    if (mismatches != 0) {
        printf("    %u of %d pixels differ\n", mismatches, in.outputSize.x * in.outputSize.y);
    }

    TaaCheck(mismatches == 0, what);
}

// 합성 장면 값이다: 결 무늬(0.05–0.25), 밝은 사각형 2.0, 대각 가장자리 0.8(색 띠). preExposure를
// 곱하고 half로 반올림한다.
void BuildTaaScene(TaaImage& scene, int32 width, int32 height, float preExposure,
                   int32 rectOffset) noexcept {
    (void)scene.Reset(width, height);
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            float rgb[3];
            const float grain = 0.05f + 0.02f * static_cast<float>((x * 7 + y * 13) % 11);
            rgb[0] = grain;
            rgb[1] = grain * 0.8f + 0.01f;
            rgb[2] = grain * 0.6f + 0.02f;
            if (x >= 20 + rectOffset && x < 34 + rectOffset && y >= 12 && y < 26) {
                rgb[0] = 2.0f;
                rgb[1] = 1.6f;
                rgb[2] = 1.2f;
            } else if (3 * x + 2 * y > 2 * width + height) {
                rgb[0] = 0.8f;
                rgb[1] = 0.3f;
                rgb[2] = 0.15f;
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                scene.Set(x, y, channel, TaaRoundHalf(rgb[channel] * preExposure));
            }

            scene.Set(x, y, 3, TaaRoundHalf(1.0f));
        }
    }
}

// 깊이: 바탕 0.25(먼), 사각형 0.75(가까운 — reversed Z)다.
void BuildTaaDepth(TaaImage& depth, int32 width, int32 height, int32 rectOffset) noexcept {
    (void)depth.Reset(width, height);
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const bool near = x >= 20 + rectOffset && x < 34 + rectOffset && y >= 12 && y < 26;
            depth.Set(x, y, 0, near ? 0.75f : 0.25f);
        }
    }
}

// 하늘의 해: jitter만큼 옮겨 찍은 반경 3픽셀 원반(60000)과 하늘 0.5, 깊이는 모두 0(먼 평면)이다.
void BuildTaaSun(TaaImage& scene, TaaImage& depth, IntVec2 size, Vec2 jitter) noexcept {
    (void)scene.Reset(size.x, size.y);
    (void)depth.Reset(size.x, size.y);
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const float dx =
                static_cast<float>(x) + 0.5f - jitter.x - static_cast<float>(size.x) * 0.5f;
            const float dy =
                static_cast<float>(y) + 0.5f - jitter.y - static_cast<float>(size.y) * 0.5f;
            const float value =
                dx * dx + dy * dy < TaaSunRadius * TaaSunRadius ? TaaSunLuminance : TaaSkyLuminance;
            for (uint32 channel = 0; channel < 3; ++channel) {
                scene.Set(x, y, channel, TaaRoundHalf(value));
            }

            scene.Set(x, y, 3, TaaRoundHalf(1.0f));
        }
    }
}

// 녹색 합 ÷ 해 휘도(픽셀 수)다.
float TaaSunPixels(const TaaImage& image) noexcept {
    float sum = 0.0f;
    for (int32 y = 0; y < image.height; ++y) {
        for (int32 x = 0; x < image.width; ++x) {
            sum += image.At(x, y, 1);
        }
    }

    return sum / TaaSunLuminance;
}

// velocity: 사각형(x0..x1, y0..y1)만 (vx, vy), 나머지는 표지다.
void BuildTaaVelocity(TaaImage& velocity, int32 width, int32 height, int32 x0, int32 x1, int32 y0,
                      int32 y1, float vx, float vy) noexcept {
    (void)velocity.Reset(width, height);
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const bool moving = x >= x0 && x < x1 && y >= y0 && y < y1;
            velocity.Set(x, y, 0,
                         moving ? TaaRoundHalf(vx) : render::RendererVelocityNotWrittenMarker);
            velocity.Set(x, y, 1, moving ? TaaRoundHalf(vy) : 0.0f);
        }
    }
}

Vec2 TaaJitter(uint32 index, IntVec2 renderSize, IntVec2 outputSize) noexcept {
    const uint32 count = render::TemporalSampleCount(true, static_cast<double>(renderSize.x) /
                                                               static_cast<double>(outputSize.x));
    const Vec2d jitter = render::TemporalJitterPixels(index % count, true, true);
    return Vec2(static_cast<float>(jitter.x), static_cast<float>(jitter.y));
}

// Main jitter(Gaussian, 표본 8)다.
Vec2 TaaMainJitter(uint32 index) noexcept {
    const Vec2d jitter =
        render::TemporalJitterPixels(index % render::TemporalAABaseSampleCount, false, true);
    return Vec2(static_cast<float>(jitter.x), static_cast<float>(jitter.y));
}

// 이어 쓰는 history 사슬 하나(handle·CPU 사본·preExposure)다.
struct TaaChain {
    explicit TaaChain(Allocator& allocator) noexcept : image(allocator), next(allocator) {
    }

    render::RenderHandle handle;
    TaaImage image;
    TaaImage next;
    float preExposure = 1.0f;
};

// view 하나의 프레임을 돌려 대조하고 history를 잇는다.
bool StepTaa(TaaRig& rig, TaaChain& chain, TaaFrameInputs in, const char* what) noexcept {
    if (!chain.handle.IsNull()) {
        in.history = &chain.image;
        in.historyHandle = chain.handle;
        in.historyPreExposure = chain.preExposure;
    }

    render::RenderHandle output;
    TaaImage* images[] = {&chain.next};
    const bool ok = RunTaaGraph(rig, Span<const TaaFrameInputs>(&in, 1), &output, images);
    if (ok) {
        CheckTaa(in, chain.next, what);
    }

    rig.Retire(chain.handle);
    chain.handle = output;
    chain.preExposure = in.preExposure;
    (void)chain.image.Reset(0, 0);
    if (ok) {
        (void)chain.image.Reset(chain.next.width, chain.next.height);
        for (usize index = 0; index < chain.next.values.Size(); ++index) {
            chain.image.values[index] = chain.next.values[index];
        }
    }

    return ok;
}

bool AllAlphaZero(const TaaImage& image) noexcept {
    for (int32 y = 0; y < image.height; ++y) {
        for (int32 x = 0; x < image.width; ++x) {
            if (image.At(x, y, 3) != 0.0f) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

uint32 RunTemporalAAChecks(const char* name, graphics::Device& device,
                           Allocator& allocator) noexcept {
    taaFailures = 0;
    taaBackendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        TaaCheck(false, "the active engine shader set is ready");
        return taaFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        TaaRig rig(device, allocator);
        TaaCheck(render::OpenPostChain(allocator, *set, rig.cache, rig.post).IsOk(),
                 "the post chain (TAA) opens with the engine shader set");
        const IntVec2 Size(64, 48);
        TaaImage scene(allocator);
        TaaImage depth(allocator);
        TaaImage still(allocator);
        BuildTaaScene(scene, Size.x, Size.y, 1.0f, 0);
        BuildTaaDepth(depth, Size.x, Size.y, 0);
        BuildTaaVelocity(still, Size.x, Size.y, 0, 0, 0, 0, 0.0f, 0.0f);
        TaaChain chain(allocator);
        TaaFrameInputs base;
        base.scene = &scene;
        base.depth = &depth;
        base.viewMin = IntVec2(0, 0);
        base.renderSize = Size;
        base.outputSize = Size;

        // (a) reset 프레임: history·velocity·노출 없음.
        TaaFrameInputs frame = base;
        frame.jitter = TaaJitter(0, Size, Size);
        frame.reset = true;
        frame.frameIndex = 0;
        StepTaa(rig, chain, frame, "(a) the reset frame equals the CPU TAA without history");

        // (b) 정지 네 프레임(jitter 1–4, 노출 lookup 1.5).
        for (uint32 step = 1; step <= 4; ++step) {
            frame = base;
            frame.velocity = &still;
            frame.hasExposure = true;
            frame.exposure = 1.5f;
            frame.jitter = TaaJitter(step, Size, Size);
            frame.frameIndex = step;
            frame.reset = false;
            if (StepTaa(rig, chain, frame,
                        "(b) a static frame equals the CPU TAA one step from the GPU history")) {
                TaaCheck(AllAlphaZero(chain.image), "(b) a static frame writes alpha 0");
            }
        }

        // (c) 깊이에 따른 정수 픽셀 카메라 이동: 이전 clip x = x + z ÷ 8(먼 0.25 → 1 픽셀, 가까운
        // 0.75 → 3 픽셀).
        frame = base;
        frame.velocity = &still;
        frame.hasExposure = true;
        frame.exposure = 1.5f;
        frame.jitter = TaaJitter(5, Size, Size);
        frame.frameIndex = 5;
        frame.reset = false;
        frame.clipToPrevClip = Mat4d::Identity();
        frame.clipToPrevClip.At(2, 0) = 0.125;
        StepTaa(rig, chain, frame,
                "(c) the depth-dependent camera move reprojects the history like the CPU");

        // (c) 분수 픽셀 카메라 이동(오른쪽 0.3·위 0.45 픽셀): history 표본이 texel 사이에 떨어져
        // Catmull-Rom 가중 넷·축 전치·가장자리 옆 표본 clamp를 CPU와 대조한다(수동 bilinear라
        // 하드웨어 subtexel 가중이 없다).
        frame.clipToPrevClip = Mat4d::Identity();
        frame.clipToPrevClip.At(3, 0) = TaaFractionalMoveX * 2.0 / Size.x;
        frame.clipToPrevClip.At(3, 1) = TaaFractionalMoveY * 2.0 / Size.y;
        StepTaa(rig, chain, frame,
                "(c) a fractional camera move filters the history like the CPU (Catmull-Rom)");

        // (d) 동적 velocity(사각형 왼쪽으로 1 픽셀)와 antighost(다음 프레임 정적).
        TaaImage moving(allocator);
        BuildTaaVelocity(moving, Size.x, Size.y, 20, 34, 12, 26, -1.0f / 64.0f, 0.0f);
        frame = base;
        frame.velocity = &moving;
        frame.hasExposure = true;
        frame.exposure = 1.5f;
        frame.jitter = TaaJitter(6, Size, Size);
        frame.frameIndex = 6;
        frame.reset = false;
        if (StepTaa(rig, chain, frame, "(d) dynamic velocity reprojects like the CPU")) {
            TaaCheck(chain.image.At(25, 18, 3) == 1.0f && chain.image.At(2, 2, 3) == 0.0f,
                     "(d) the output alpha marks the dynamic pixels");
        }

        frame.velocity = &still;
        frame.jitter = TaaJitter(7, Size, Size);
        frame.frameIndex = 7;
        StepTaa(rig, chain, frame, "(d) antighost drops the history of previously dynamic pixels");

        // (d2) 반응 AA(53.8절 FU8): 5×3 바둑판의 반만 bit를 켠다. 장면을 옮겨 그 화소에서 이번
        // 프레임이 더 섞이는 차이가 드러난다.
        TaaImage responsive(allocator);
        (void)responsive.Reset(Size.x, Size.y);
        for (int32 y = 0; y < Size.y; ++y) {
            for (int32 x = 0; x < Size.x; ++x) {
                responsive.Set(x, y, 0, ((x / 5 + y / 3) & 1) != 0 ? 1.0f : 0.0f);
            }
        }

        frame.responsive = &responsive;
        frame.jitter = TaaJitter(3, Size, Size);
        frame.frameIndex = 3;
        StepTaa(rig, chain, frame,
                "(d2) responsive pixels take a quarter of the current frame like the CPU");
        {
            // CPU 식에서 표시를 빼면 다른 결과가 나와야 시험이 표시를 본 것이다.
            TaaFrameInputs plain = frame;
            plain.responsive = nullptr;
            plain.history = &chain.image;
            uint32 changed = 0;
            for (int32 y = 0; y < Size.y; ++y) {
                for (int32 x = 0; x < Size.x; ++x) {
                    TaaFrameInputs marked = plain;
                    marked.responsive = &responsive;
                    bool tie = false;
                    float with[4];
                    float without[4];
                    CpuTemporalPixel(marked, x, y, false, tie, with);
                    CpuTemporalPixel(plain, x, y, false, tie, without);
                    changed += TaaAbsF(with[1] - without[1]) > TaaAbsoluteTolerance ? 1u : 0u;
                }
            }

            TaaCheck(changed > 0, "(d2) the responsive stencil changes the blend");
        }

        frame.upsampling = false;
        frame.jitter = TaaMainJitter(4);
        frame.frameIndex = 4;
        StepTaa(rig, chain, frame, "(d2) the Main pass reads the responsive stencil too");
        frame.reset = true;
        StepTaa(rig, chain, frame, "(d2) a cut frame ignores the responsive stencil");

        // (e) preExposure 2(장면 값도 2배) — history preExposure 1 보정.
        TaaImage brighter(allocator);
        BuildTaaScene(brighter, Size.x, Size.y, 2.0f, 0);
        frame = base;
        frame.scene = &brighter;
        frame.velocity = &still;
        frame.hasExposure = true;
        frame.exposure = 1.5f;
        frame.jitter = TaaJitter(8, Size, Size);
        frame.frameIndex = 8;
        frame.preExposure = 2.0f;
        frame.reset = false;
        StepTaa(rig, chain, frame, "(e) the pre-exposure change corrects the history");

        // (l) 하늘의 해 원반(MainUpsampling·Main): CPU와 같고, 두 jitter 주기 동안 총 밝기가 원반
        // 넓이 근처다(HDR 가중이 남으면 1/3로 줄고 주기마다 출렁인다).
        const bool sunUpsampling[] = {true, false};
        for (const bool upsampling : sunUpsampling) {
            TaaImage sun(allocator);
            TaaImage sky(allocator);
            TaaChain sunChain(allocator);
            bool steady = true;
            for (uint32 step = 0; step < TaaSunFrameCount; ++step) {
                frame = base;
                frame.upsampling = upsampling;
                frame.jitter = upsampling ? TaaJitter(step, Size, Size) : TaaMainJitter(step);
                BuildTaaSun(sun, sky, Size, frame.jitter);
                frame.scene = &sun;
                frame.depth = &sky;
                frame.velocity = step == 0 ? nullptr : &still;
                frame.hasExposure = true;
                frame.exposure = 0.3f;
                frame.frameIndex = step;
                frame.reset = step == 0;
                const bool ok =
                    StepTaa(rig, sunChain, frame,
                            upsampling ? "(l) MainUpsampling of the sun disk equals the CPU TAA"
                                       : "(l) Main of the sun disk equals the CPU TAA");
                const float pixels = ok ? TaaSunPixels(sunChain.image) : 0.0f;
                const float area = math::Pi<float> * TaaSunRadius * TaaSunRadius;
                const float error = TaaAbsF(pixels / area - 1.0f);
                if (step >= render::TemporalAABaseSampleCount && !(error < TaaSunPixelTolerance)) {
                    printf("    frame %u keeps %.2f of %.2f sun pixels\n", step,
                           static_cast<double>(pixels), static_cast<double>(area));
                    steady = false;
                }
            }

            TaaCheck(steady,
                     upsampling
                         ? "(l) MainUpsampling keeps the sun luminance over the jitter period"
                         : "(l) Main keeps the sun luminance over the jitter period");
            rig.Retire(sunChain.handle);
        }

        // (f) cut 잔상 0: 정상 history와 쓰레기 history(NaN·65504)로 같은 cut 프레임.
        {
            TaaImage garbage(allocator);
            (void)garbage.Reset(Size.x, Size.y);
            for (int32 y = 0; y < Size.y; ++y) {
                for (int32 x = 0; x < Size.x; ++x) {
                    for (uint32 channel = 0; channel < 4; ++channel) {
                        garbage.Set(x, y, channel, ((x + y) & 1) != 0 ? TaaMaxHalf : 1.0f);
                    }
                }
            }

            Array<uint16> nanTexels(allocator);
            const bool built = nanTexels.TryResize(static_cast<usize>(Size.x) * Size.y * 4).IsOk();
            for (usize index = 0; built && index < nanTexels.Size(); ++index) {
                nanTexels[index] = ((index / 4) % 3) == 0
                                       ? static_cast<uint16>(0x7E00u)
                                       : platform::PlatformMath::FloatToHalf(garbage.values[index]);
            }

            graphics::TextureDesc desc;
            desc.width = static_cast<uint32>(Size.x);
            desc.height = static_cast<uint32>(Size.y);
            desc.format = graphics::PixelFormat::RGBA16Float;
            desc.usage = graphics::TextureUsage::Sampled;
            const render::RenderHandle garbageHandle =
                built
                    ? rig.Create(desc,
                                 Span<const uint8>(reinterpret_cast<const uint8*>(nanTexels.Data()),
                                                   nanTexels.Size() * sizeof(uint16)))
                    : render::RenderHandle{};
            TaaCheck(!garbageHandle.IsNull(), "(f) the garbage history is created");
            frame = base;
            frame.velocity = nullptr;
            frame.hasExposure = true;
            frame.exposure = 1.5f;
            frame.jitter = TaaJitter(0, Size, Size);
            frame.frameIndex = 9;
            frame.reset = true;
            frame.history = &chain.image;
            frame.historyHandle = chain.handle;
            TaaFrameInputs garbageFrame = frame;
            garbageFrame.history = &garbage;
            garbageFrame.historyHandle = garbageHandle;
            TaaImage normal(allocator);
            TaaImage dirty(allocator);
            render::RenderHandle outputs[2];
            TaaImage* normalImages[] = {&normal};
            TaaImage* dirtyImages[] = {&dirty};
            const bool first =
                RunTaaGraph(rig, Span<const TaaFrameInputs>(&frame, 1), &outputs[0], normalImages);
            const bool second = !garbageHandle.IsNull() &&
                                RunTaaGraph(rig, Span<const TaaFrameInputs>(&garbageFrame, 1),
                                            &outputs[1], dirtyImages);
            if (first && second) {
                CheckTaa(frame, normal, "(f) the cut frame equals the CPU TAA without history");
                bool same = normal.halves.Size() == dirty.halves.Size();
                for (usize index = 0; same && index < normal.halves.Size(); ++index) {
                    same = normal.halves[index] == dirty.halves[index];
                }

                TaaCheck(same, "(f) the cut frame is bit-identical with a garbage history");
            }

            rig.Retire(outputs[0]);
            rig.Retire(outputs[1]);
            rig.Retire(garbageHandle);
        }

        // (g) 비율: 50%(32×24 → 64×48), 홀수(45×37 → 64×48), 150%(96×72 → 64×48 downsample), 출력
        // 크기 바뀜(64×48 history → 80×60). 장면은 render 크기 사각형(view (0, 0))이다.
        {
            struct RatioStep {
                IntVec2 render;
                IntVec2 output;
                bool reset;
                const char* what;
            };
            const RatioStep steps[] = {
                {IntVec2(32, 24), IntVec2(64, 48), true, "(g) the 50% reset frame equals the CPU"},
                {IntVec2(32, 24), IntVec2(64, 48), false, "(g) the 50% frame equals the CPU"},
                {IntVec2(45, 37), IntVec2(64, 48), false, "(g) the odd ratio frame equals the CPU"},
                {IntVec2(96, 72), IntVec2(64, 48), false,
                 "(g) the 150% downsample frame equals the CPU"},
                {IntVec2(64, 48), IntVec2(80, 60), false,
                 "(g) the resized output reuses the history like the CPU"}};
            uint32 index = 0;
            for (const RatioStep& step : steps) {
                TaaImage ratioScene(allocator);
                TaaImage ratioDepth(allocator);
                TaaImage ratioStill(allocator);
                BuildTaaScene(ratioScene, step.render.x, step.render.y, 1.0f, 0);
                BuildTaaDepth(ratioDepth, step.render.x, step.render.y, 0);
                BuildTaaVelocity(ratioStill, step.render.x, step.render.y, 0, 0, 0, 0, 0.0f, 0.0f);
                frame = TaaFrameInputs{};
                frame.scene = &ratioScene;
                frame.depth = &ratioDepth;
                frame.velocity = step.reset ? nullptr : &ratioStill;
                frame.hasExposure = true;
                frame.exposure = 1.5f;
                frame.renderSize = step.render;
                frame.outputSize = step.output;
                frame.jitter = TaaJitter(index + 1, step.render, step.output);
                frame.frameIndex = 10 + index;
                frame.reset = step.reset;
                StepTaa(rig, chain, frame, step.what);
                ++index;
            }
        }

        // (h) 한 그래프의 view 둘: 장면 100×80, view A (5, 3) 40×30 → 40×30, view B (50, 40)
        // 30×20 → 45×30. reset 프레임과 이어지는 프레임이다.
        {
            const IntVec2 Extent(100, 80);
            TaaImage wideScene(allocator);
            TaaImage wideDepth(allocator);
            TaaImage wideStill(allocator);
            BuildTaaScene(wideScene, Extent.x, Extent.y, 1.0f, 3);
            BuildTaaDepth(wideDepth, Extent.x, Extent.y, 3);
            BuildTaaVelocity(wideStill, Extent.x, Extent.y, 0, 0, 0, 0, 0.0f, 0.0f);
            TaaChain chainA(allocator);
            TaaChain chainB(allocator);
            for (uint32 step = 0; step < 2; ++step) {
                TaaFrameInputs views[2];
                for (TaaFrameInputs& view : views) {
                    view.scene = &wideScene;
                    view.depth = &wideDepth;
                    view.velocity = step == 0 ? nullptr : &wideStill;
                    view.hasExposure = step != 0;
                    view.exposure = 1.5f;
                    view.frameIndex = step;
                    view.reset = step == 0;
                }

                views[0].viewMin = IntVec2(5, 3);
                views[0].renderSize = IntVec2(40, 30);
                views[0].outputSize = IntVec2(40, 30);
                views[1].viewMin = IntVec2(50, 40);
                views[1].renderSize = IntVec2(30, 20);
                views[1].outputSize = IntVec2(45, 30);
                TaaChain* chains[] = {&chainA, &chainB};
                for (uint32 view = 0; view < 2; ++view) {
                    views[view].jitter =
                        TaaJitter(step, views[view].renderSize, views[view].outputSize);
                    if (!chains[view]->handle.IsNull()) {
                        views[view].history = &chains[view]->image;
                        views[view].historyHandle = chains[view]->handle;
                    }
                }

                render::RenderHandle outputs[2];
                TaaImage* images[] = {&chainA.next, &chainB.next};
                const bool ok =
                    RunTaaGraph(rig, Span<const TaaFrameInputs>(views, 2), outputs, images);
                if (ok) {
                    CheckTaa(views[0], chainA.next, "(h) the first view equals the CPU TAA");
                    CheckTaa(views[1], chainB.next, "(h) the second view equals the CPU TAA");
                }

                for (uint32 view = 0; view < 2; ++view) {
                    TaaChain& target = *chains[view];
                    rig.Retire(target.handle);
                    target.handle = outputs[view];
                    (void)target.image.Reset(target.next.width, target.next.height);
                    for (usize index = 0; ok && index < target.next.values.Size(); ++index) {
                        target.image.values[index] = target.next.values[index];
                    }
                }
            }

            rig.Retire(chainA.handle);
            rig.Retire(chainB.handle);
        }

        // (i) Main(RS6d2): reset, 정지 둘(Gaussian jitter), 분수 카메라 이동, 동적 velocity,
        // antighost를 render = 출력 크기로 대조한다.
        {
            TaaChain mainChain(allocator);
            TaaFrameInputs mainBase = base;
            mainBase.upsampling = false;
            mainBase.hasExposure = true;
            mainBase.exposure = 1.5f;
            frame = mainBase;
            frame.hasExposure = false;
            frame.jitter = TaaMainJitter(0);
            frame.reset = true;
            StepTaa(rig, mainChain, frame, "(i) the Main reset frame equals the CPU");
            for (uint32 step = 1; step <= 2; ++step) {
                frame = mainBase;
                frame.velocity = &still;
                frame.jitter = TaaMainJitter(step);
                frame.frameIndex = step;
                frame.reset = false;
                StepTaa(rig, mainChain, frame, "(i) a static Main frame equals the CPU");
            }

            frame = mainBase;
            frame.velocity = &still;
            frame.jitter = TaaMainJitter(3);
            frame.frameIndex = 3;
            frame.reset = false;
            frame.clipToPrevClip.At(3, 0) = TaaFractionalMoveX * 2.0 / Size.x;
            frame.clipToPrevClip.At(3, 1) = TaaFractionalMoveY * 2.0 / Size.y;
            StepTaa(rig, mainChain, frame, "(i) a fractional camera move in Main equals the CPU");

            TaaImage mainMoving(allocator);
            BuildTaaVelocity(mainMoving, Size.x, Size.y, 20, 34, 12, 26, -1.0f / 64.0f, 0.0f);
            frame = mainBase;
            frame.velocity = &mainMoving;
            frame.jitter = TaaMainJitter(4);
            frame.frameIndex = 4;
            frame.reset = false;
            StepTaa(rig, mainChain, frame, "(i) dynamic velocity in Main equals the CPU");
            frame.velocity = &still;
            frame.jitter = TaaMainJitter(5);
            frame.frameIndex = 5;
            StepTaa(rig, mainChain, frame, "(i) antighost in Main equals the CPU");
            rig.Retire(mainChain.handle);
        }

        // (j) Main + 화면 비율 50%: render 32×24 → 출력 64×48을 사슬 전체로 돌린다(reset·이어지는
        // 프레임). TAA history는 render 크기이고 CPU와 같다(노출 없음 — lookup 1).
        {
            const IntVec2 Render(32, 24);
            TaaImage halfScene(allocator);
            TaaImage halfDepth(allocator);
            TaaImage halfStill(allocator);
            BuildTaaScene(halfScene, Render.x, Render.y, 1.0f, 0);
            BuildTaaDepth(halfDepth, Render.x, Render.y, 0);
            BuildTaaVelocity(halfStill, Render.x, Render.y, 0, 0, 0, 0, 0.0f, 0.0f);
            TaaChain halfChain(allocator);
            for (uint32 step = 0; step < 2; ++step) {
                frame = TaaFrameInputs{};
                frame.scene = &halfScene;
                frame.depth = &halfDepth;
                frame.velocity = step == 0 ? nullptr : &halfStill;
                frame.renderSize = Render;
                frame.outputSize = Render;
                frame.chainOutputSize = Size;
                frame.upsampling = false;
                frame.jitter = TaaMainJitter(step);
                frame.frameIndex = step;
                frame.reset = step == 0;
                StepTaa(rig, halfChain, frame,
                        "(j) the Main TAA inside the post chain equals the CPU");
            }

            rig.Retire(halfChain.handle);
        }

        // (k) 알파 전파(46.4절 HO1 — UE TAA_ALPHA_CHANNEL): 사각형(불투명)의 장면 a 0, 바탕 1.
        // MainUpsampling reset·정지·동적 velocity·다음 정적(antighost가 없어 history 알파가 장면
        // a로 남는다), Main reset·정지를 CPU와 대조하고, 안쪽 a ≈ 0·바탕 a ≈ 1을 본다.
        {
            TaaImage alphaScene(allocator);
            BuildTaaScene(alphaScene, Size.x, Size.y, 1.0f, 0);
            for (int32 y = 12; y < 26; ++y) {
                for (int32 x = 20; x < 34; ++x) {
                    alphaScene.Set(x, y, 3, 0.0f);
                }
            }

            constexpr float AlphaInsideMaximum = 0.01f;
            constexpr float AlphaOutsideMinimum = 0.99f;
            const bool upsamplingModes[] = {true, false};
            for (const bool upsampling : upsamplingModes) {
                TaaChain alphaChain(allocator);
                const uint32 steps = upsampling ? 4u : 2u;
                for (uint32 step = 0; step < steps; ++step) {
                    frame = base;
                    frame.scene = &alphaScene;
                    frame.propagateAlpha = true;
                    frame.upsampling = upsampling;
                    frame.velocity = step == 2 ? &moving : &still;
                    frame.hasExposure = true;
                    frame.exposure = 1.5f;
                    frame.jitter = upsampling ? TaaJitter(step, Size, Size) : TaaMainJitter(step);
                    frame.frameIndex = step;
                    frame.reset = step == 0;
                    StepTaa(rig, alphaChain, frame,
                            upsampling ? "(k) MainUpsampling with alpha equals the CPU TAA"
                                       : "(k) Main with alpha equals the CPU TAA");
                }

                const bool read = alphaChain.image.width == Size.x;
                TaaCheck(read && alphaChain.image.At(27, 19, 3) <= AlphaInsideMaximum &&
                             alphaChain.image.At(2, 2, 3) >= AlphaOutsideMinimum,
                         "(k) the history alpha carries the scene alpha (inside 0, outside 1)");
                rig.Retire(alphaChain.handle);
            }
        }

        rig.Retire(chain.handle);
        TaaCheck(device.WaitIdle().IsOk(), "the device finishes the TAA cleanup");
        for (const render::RenderHandle handle : rig.removals) {
            TaaCheck(rig.handles.Remove(handle).IsOk(),
                     "retired TAA handles are removed after GPU completion");
        }

        TaaCheck(rig.handles.Count() == 0, "the handle table is empty after the TAA checks");
    }

    TaaCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return taaFailures;
}

} // namespace sandbox
