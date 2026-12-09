#include "DemoCapture.h"
#include "DemoLog.h"
#include "SurfaceSelfTest.h"
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>

// 배경 흐림 품질 self-test다(Docs/Design/UiToolkit 18.9절 6 — Dual Kawase BQ1). 검정·흰색 경계 위에
// 흐림 상자를 그려 실제 장치(D3D11 WARP)에서 읽고, 경계를 가로지르는 줄이 계단 없이 매끄럽게
// 바뀌는지, 둥근 모서리가 안티에일리어싱으로 섞이는지 본다.
namespace rocks::ui {

namespace {

constexpr uint32 BlurTestWidth = 64;
constexpr uint32 BlurTestHeight = 32;
// 검정·흰색 경계 x다(왼쪽 반 검정).
constexpr float BlurTestEdge = 32.0f;
constexpr LinearColor BlurTestClear{0, 0, 0, 1};
constexpr LinearColor BlurTestWhite{1, 1, 1, 1};
constexpr LinearColor BlurTestBlack{0, 0, 0, 1};

// 매끄러움 검사: 세기 6(σ ≈ 6픽셀)의 흐림 상자 [8, 56) x [4, 28), 가운데 줄을 본다.
constexpr float SmoothStrength = 6.0f;
constexpr float SmoothLeft = 8.0f;
constexpr float SmoothRight = 56.0f;
constexpr float BoxTop = 4.0f;
constexpr float BoxBottom = 28.0f;
constexpr uint32 ProbeRow = 16;
// 이웃 픽셀 차이 상한이다(sRGB byte). 가우스 σ 6의 최대 기울기는 sRGB로 약 12다. 옛 5×5 성긴
// 표본(간격 = 세기)은 한 칸에 100 가까이 뛰었다.
constexpr int32 MaxNeighborStep = 40;
// 단조 증가 허용 오차(반올림)와 중간 톤으로 볼 범위, 그 최소 픽셀 수다.
constexpr int32 MonotonicSlack = 2;
constexpr uint8 MidToneLow = 16;
constexpr uint8 MidToneHigh = 239;
constexpr uint32 MinMidTones = 10;
// 흐림 상자 밖 픽셀이 원본 그대로인지 보는 허용 오차다.
constexpr int32 OriginalSlack = 2;

// 둥근 모서리 검사: 세기 16, 상자 [20, 44) x [4, 28), 반경 10. 오른쪽 위 모서리 칸(반경 x 반경)
// 에서 모서리 픽셀은 원본(흰색)이고, 호를 따라 원본과 흐림이 섞인 픽셀이 있는지 본다.
constexpr float CornerStrength = 16.0f;
constexpr float CornerLeft = 20.0f;
constexpr float CornerRight = 44.0f;
constexpr float CornerRadius = 10.0f;
constexpr uint32 CornerX = 43;
constexpr uint32 CornerY = 4;
constexpr uint32 CornerCells = 10;
// 덮임 비율로 볼 최소 흐림 차이(byte)와 섞임으로 볼 비율 범위다.
constexpr int32 MinBlurDifference = 12;
constexpr float MixLow = 0.15f;
constexpr float MixHigh = 0.85f;
constexpr float CornerOriginal = 0.1f;

enum BlurQualityFailure : int {
    BlurSetupFailed = 130,
    BlurRenderFailed = 131,
    BlurOutsideChanged = 132,
    BlurNotMonotonic = 133,
    BlurStaircase = 134,
    BlurTooNarrow = 135,
    BlurCornerNotOriginal = 136,
    BlurCornerNotBlended = 137,
    BlurInsideMismatch = 138
};

int32 Red(const Array<uint8>& rgba, uint32 x, uint32 y) noexcept {
    return rgba[(static_cast<usize>(y) * BlurTestWidth + x) * 4];
}

// 왼쪽 검정·오른쪽 흰색 위에 흐림 상자 하나를 그린 batch를 만든다.
bool BuildBlurQualityBatch(PaintList& list, DrawBatch& batch, float left, float right,
                           float strength, float radius) noexcept {
    list.Clear();
    const PaintBox black{Geometry::Root({BlurTestEdge, static_cast<float>(BlurTestHeight)}, {}),
                         BlurTestBlack, 0};
    const PaintBox white{Geometry::Root({static_cast<float>(BlurTestWidth) - BlurTestEdge,
                                         static_cast<float>(BlurTestHeight)},
                                        {1, 0, 0, 1, BlurTestEdge, 0}),
                         BlurTestWhite, 0};
    PaintBox blur{Geometry::Root({right - left, BoxBottom - BoxTop}, {1, 0, 0, 1, left, BoxTop}),
                  {1, 1, 1, 1},
                  1};
    blur.operation = PaintOperation::BlurBackdrop;
    blur.blurRadius = strength;
    blur.cornerRadius = {radius, radius, radius, radius};
    return list.TryAddBox(black) && list.TryAddBox(white) && list.TryAddBox(blur) &&
           batch.Build(list);
}

} // namespace

int VerifyBlurQuality(Allocator& allocator, LaneUiRenderer& renderer) noexcept {
    auto target =
        renderer.CreateRenderTarget(BlurTestWidth, BlurTestHeight, UiTextureSampling::Image);
    if (!target) {
        return BlurSetupFailed;
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    PaintList list(allocator);
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    Array<uint8> pixels(allocator);
    const auto render = [&](float left, float right, float strength, float radius) noexcept {
        return BuildBlurQualityBatch(list, batch, left, right, strength, radius) &&
               DrawAndCapture(renderer, buffer, target.Value(), BlurTestWidth, BlurTestHeight,
                              BlurTestClear, batch, pixels) &&
               pixels.Size() == static_cast<usize>(BlurTestWidth) * BlurTestHeight * 4;
    };

    // 1. 매끄러움: 경계를 가로지르는 줄이 단조 증가이고, 한 칸에 크게 뛰지 않으며, 중간 톤이 넓다.
    if (!render(SmoothLeft, SmoothRight, SmoothStrength, 0.0f)) {
        return BlurRenderFailed;
    }

    if (Red(pixels, 2, ProbeRow) > OriginalSlack ||
        Red(pixels, BlurTestWidth - 3, ProbeRow) < 255 - OriginalSlack) {
        Log::Error(LogUiDemo, "Blur quality: pixels outside the blur box changed ({Left}, {Right})",
                   Red(pixels, 2, ProbeRow), Red(pixels, BlurTestWidth - 3, ProbeRow));
        return BlurOutsideChanged;
    }

    int32 largestStep = 0;
    uint32 midTones = 0;
    const auto first = static_cast<uint32>(SmoothLeft);
    const auto last = static_cast<uint32>(SmoothRight) - 1;
    for (uint32 x = first; x <= last; ++x) {
        const int32 value = Red(pixels, x, ProbeRow);
        midTones += value >= MidToneLow && value <= MidToneHigh ? 1 : 0;
        if (x == first) {
            continue;
        }

        const int32 step = value - Red(pixels, x - 1, ProbeRow);
        if (step < -MonotonicSlack) {
            Log::Error(LogUiDemo, "Blur quality: the row drops by {Step} at x {X}", -step, x);
            return BlurNotMonotonic;
        }

        largestStep = step > largestStep ? step : largestStep;
    }

    if (largestStep > MaxNeighborStep) {
        Log::Error(LogUiDemo, "Blur quality: a {Step} byte jump between neighbors (limit {Limit})",
                   largestStep, MaxNeighborStep);
        return BlurStaircase;
    }

    if (midTones < MinMidTones) {
        Log::Error(LogUiDemo, "Blur quality: only {Count} mid tones across the edge (need {Need})",
                   midTones, MinMidTones);
        return BlurTooNarrow;
    }

    // 2. 둥근 모서리: 같은 상자를 반경 0(A)과 반경 10(B)으로 그려 대각선의 덮임 비율을 본다.
    if (!render(CornerLeft, CornerRight, CornerStrength, 0.0f)) {
        return BlurRenderFailed;
    }

    Array<uint8> square(allocator);
    if (!square.TryAppend(pixels.View())) {
        return BlurSetupFailed;
    }

    if (!render(CornerLeft, CornerRight, CornerStrength, CornerRadius)) {
        return BlurRenderFailed;
    }

    // 모서리 칸은 흰색 위다(원본 255). 덮임 = (원본 - B) / (원본 - A)다.
    const auto coverageAt = [&](uint32 x, uint32 y, float& coverage) noexcept {
        const int32 difference = 255 - Red(square, x, y);
        if (difference < MinBlurDifference) {
            return false;
        }

        coverage = static_cast<float>(255 - Red(pixels, x, y)) / static_cast<float>(difference);
        return true;
    };
    float corner = 0.0f;
    if (!coverageAt(CornerX, CornerY, corner) || corner > CornerOriginal) {
        Log::Error(LogUiDemo, "Blur quality: the rounded corner pixel is blurred ({Coverage})",
                   corner);
        return BlurCornerNotOriginal;
    }

    bool blended = false;
    for (uint32 dy = 0; dy < CornerCells; ++dy) {
        for (uint32 dx = 0; dx < CornerCells; ++dx) {
            float coverage = 0.0f;
            if (coverageAt(CornerX - dx, CornerY + dy, coverage)) {
                blended |= coverage > MixLow && coverage < MixHigh;
            }
        }
    }

    if (!blended) {
        Log::Error(LogUiDemo, "Blur quality: the rounded corner has no anti-aliased pixel");
        return BlurCornerNotBlended;
    }

    const uint32 insideX = static_cast<uint32>((CornerLeft + CornerRight) * 0.5f);
    const int32 inside = Red(pixels, insideX, ProbeRow) - Red(square, insideX, ProbeRow);
    if (inside > OriginalSlack || inside < -OriginalSlack) {
        return BlurInsideMismatch;
    }

    return 0;
}

} // namespace rocks::ui
