#include "DemoCapture.h"
#include "DemoLog.h"
#include "SurfaceSelfTest.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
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
    BlurInsideMismatch = 138,
    BlurChainInputWrong = 139,
    BlurBufferNotRestored = 140,
    BlurChainCheckWeak = 141
};

// 사슬 검사(리뷰 반영 — 18.9절 1): 한 batch 안 둘째 흐림 B [24, 40) x 세기 2는 앞 흐림의 합성
// 결과를 입력으로 읽는다. B 안 줄이 "B만 그린 것"보다 "A만 그린 것"에 ChainCloserRatio배 이상
// 가까워야 한다(σ6 위 σ2는 σ6.3이라 A와 조금 다르다 — sRGB 어두운 쪽에서 15 byte 정도). 원본
// 경계를 읽었다면 "B만 그린 것"과 같아진다. 두 기준의 차이가 ChainMinContrast 이상이어야 검사가
// 뜻을 갖는다. BlurToBuffer 뒤 복원은 원본과 같아야 하므로 절대 허용 차 ChainSlack으로 본다.
constexpr float SecondLeft = 24.0f;
constexpr float SecondRight = 40.0f;
constexpr float SecondStrength = 2.0f;
constexpr int32 ChainSlack = 10;
constexpr int32 ChainCloserRatio = 3;
constexpr int32 ChainMinContrast = 24;

// 흐림 상자 하나다(BlurToBuffer면 resource가 결과 버퍼).
struct BlurBoxSpec {
    float left = 0;
    float right = 0;
    float strength = 0;
    float radius = 0;
    PaintOperation operation = PaintOperation::BlurBackdrop;
    SlotHandle resource{};
};

int32 Red(const Array<uint8>& rgba, uint32 x, uint32 y) noexcept {
    return rgba[(static_cast<usize>(y) * BlurTestWidth + x) * 4];
}

// 왼쪽 검정·오른쪽 흰색 위에 흐림 상자들을 차례로 그린 batch를 만든다.
bool BuildBlurQualityBatch(PaintList& list, DrawBatch& batch,
                           Span<const BlurBoxSpec> boxes) noexcept {
    list.Clear();
    const PaintBox black{Geometry::Root({BlurTestEdge, static_cast<float>(BlurTestHeight)}, {}),
                         BlurTestBlack, 0};
    const PaintBox white{Geometry::Root({static_cast<float>(BlurTestWidth) - BlurTestEdge,
                                         static_cast<float>(BlurTestHeight)},
                                        {1, 0, 0, 1, BlurTestEdge, 0}),
                         BlurTestWhite, 0};
    if (!list.TryAddBox(black) || !list.TryAddBox(white)) {
        return false;
    }

    for (const BlurBoxSpec& spec : boxes) {
        PaintBox blur{Geometry::Root({spec.right - spec.left, BoxBottom - BoxTop},
                                     {1, 0, 0, 1, spec.left, BoxTop}),
                      {1, 1, 1, 1},
                      1};
        blur.operation = spec.operation;
        blur.resource = spec.resource;
        blur.blurStrength = spec.strength;
        blur.cornerRadius = {spec.radius, spec.radius, spec.radius, spec.radius};
        if (!list.TryAddBox(blur)) {
            return false;
        }
    }

    return batch.Build(list).IsOk();
}

// 줄 ProbeRow의 [left, right) 구간에서 두 그림 차이의 최댓값이다.
int32 LargestRowDifference(const Array<uint8>& a, const Array<uint8>& b, float left,
                           float right) noexcept {
    int32 largest = 0;
    for (auto x = static_cast<uint32>(left); x < static_cast<uint32>(right); ++x) {
        largest = math::Max(largest, math::Abs(Red(a, x, ProbeRow) - Red(b, x, ProbeRow)));
    }

    return largest;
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
    const auto renderBoxes = [&](Span<const BlurBoxSpec> boxes) noexcept {
        return BuildBlurQualityBatch(list, batch, boxes) &&
               DrawAndCapture(renderer, buffer, target.Value(), BlurTestWidth, BlurTestHeight,
                              BlurTestClear, batch, pixels) &&
               pixels.Size() == static_cast<usize>(BlurTestWidth) * BlurTestHeight * 4;
    };
    const auto render = [&](float left, float right, float strength, float radius) noexcept {
        const BlurBoxSpec box{left, right, strength, radius};
        return renderBoxes(Span<const BlurBoxSpec>(&box, 1));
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

        largestStep = math::Max(largestStep, step);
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
    if (math::Abs(Red(pixels, insideX, ProbeRow) - Red(square, insideX, ProbeRow)) >
        OriginalSlack) {
        return BlurInsideMismatch;
    }

    // 3. 한 batch의 흐림 둘: 둘째 사슬은 앞 흐림의 합성 결과를 읽는다(구간 끝 배경 복사 — 18.9절
    // 1).
    Array<uint8> onlyFirst(allocator);
    Array<uint8> onlySecond(allocator);
    if (!render(SmoothLeft, SmoothRight, SmoothStrength, 0.0f) ||
        !onlyFirst.TryAppend(pixels.View()) ||
        !render(SecondLeft, SecondRight, SecondStrength, 0.0f) ||
        !onlySecond.TryAppend(pixels.View())) {
        return BlurRenderFailed;
    }

    const int32 contrast = LargestRowDifference(onlyFirst, onlySecond, SecondLeft, SecondRight);
    if (contrast < ChainMinContrast) {
        Log::Error(LogUiDemo, "Blur quality: the chain check cannot tell its inputs apart ({Diff})",
                   contrast);
        return BlurChainCheckWeak;
    }

    const BlurBoxSpec chained[] = {{SmoothLeft, SmoothRight, SmoothStrength, 0.0f},
                                   {SecondLeft, SecondRight, SecondStrength, 0.0f}};
    if (!renderBoxes(chained)) {
        return BlurRenderFailed;
    }

    const int32 toFirst = LargestRowDifference(pixels, onlyFirst, SecondLeft, SecondRight);
    const int32 toSecond = LargestRowDifference(pixels, onlySecond, SecondLeft, SecondRight);
    if (toFirst * ChainCloserRatio > toSecond) {
        Log::Error(LogUiDemo,
                   "Blur quality: the second blur did not read the first blur's result (difference "
                   "to the first-only image {First}, to the second-only image {Second})",
                   toFirst, toSecond);
        return BlurChainInputWrong;
    }

    // 4. BlurToBuffer 뒤 흐림: 결과를 버퍼에 옮긴 뒤 대상은 원본으로 되돌아가므로, 뒤 흐림은 원본
    // 경계를 읽어 "B만 그린 것"과 같다.
    auto post =
        renderer.CreateRenderTarget(BlurTestWidth, BlurTestHeight, UiTextureSampling::Image);
    if (!post) {
        return BlurSetupFailed;
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(post.Value());
    };
    const BlurBoxSpec buffered[] = {
        {SmoothLeft, SmoothRight, SmoothStrength, 0.0f, PaintOperation::BlurToBuffer, post.Value()},
        {SecondLeft, SecondRight, SecondStrength, 0.0f}};
    if (!renderBoxes(buffered)) {
        return BlurRenderFailed;
    }

    if (const int32 drift =
            LargestRowDifference(pixels, onlySecond, 0.0f, static_cast<float>(BlurTestWidth));
        drift > ChainSlack) {
        Log::Error(LogUiDemo,
                   "Blur quality: the target was not restored after a blur to buffer ({Diff})",
                   drift);
        return BlurBufferNotRestored;
    }

    return 0;
}

} // namespace rocks::ui
