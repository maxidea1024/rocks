#include "DemoCapture.h"
#include "DemoLog.h"
#include "SurfaceSelfTest.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiRender/GlassShading.h>

// Liquid glass self-test다(Docs/Design/UiToolkit 43.6절 — LQ1, 43.7절 6 — LQ3b). 실제 장치(D3D11
// WARP)에서 유리를 그려 읽고, 가장자리 굴절이 CPU 기준(GlassShading.h)의 예측 자리와 맞는지,
// 가운데는 굴절이 없는지, 빛 쪽 반사광·안티에일리어싱·색 분산이 보이는지, 그룹 멤버가 smooth
// min으로 이어지고 떨어지는지 본다.
namespace rocks::ui {

namespace {

constexpr uint32 GlassTestWidth = 96;
constexpr uint32 GlassTestHeight = 48;
constexpr LinearColor GlassTestClear{0, 0, 0, 1};
constexpr LinearColor GlassTestWhite{1, 1, 1, 1};
constexpr LinearColor GlassTestBlack{0, 0, 0, 1};
constexpr LinearColor GlassTestGray{0.5f, 0.5f, 0.5f, 1};

// 세로 줄무늬 배경이다(폭 6, x = 0부터 검정). 폭과 유리 왼쪽 18은 턱 밀림(약 10 → 0픽셀)이 줄
// 경계에 몰리지 않아 예측 자리가 다른 줄에 떨어지는 픽셀이 여럿(6) 나오도록 고른 값이다(폭 4·왼쪽
// 16은 밀림이 주기와 맞물려 0이었다).
constexpr uint32 StripeWidth = 6;

// 유리 상자 [18, 80) x [8, 40)이다. 굴절은 가운데 줄 y 24의 왼쪽 턱(법선 (-1, 0))에서 본다.
constexpr float GlassLeft = 18.0f;
constexpr float GlassTop = 8.0f;
constexpr float GlassRight = 80.0f;
constexpr float GlassBottom = 40.0f;
constexpr uint32 ProbeRow = 24;
constexpr uint32 OutsideX = 4;
constexpr uint32 CenterX = 48;
// 예측 표본이 줄 경계에서 이만큼 떨어진 픽셀만 본다(bilinear 섞임 구간 0.5픽셀 밖).
constexpr float StripeMargin = 0.75f;
// 굴절로 원래 줄과 다른 색을 보여야 하는 픽셀의 최소 수다.
constexpr uint32 MinDisplacedPixels = 3;
// 순수 검정·흰색으로 볼 허용 오차(byte)다.
constexpr int32 ColorSlack = 48;
// 원본 그대로로 볼 허용 오차(byte)다.
constexpr int32 OriginalSlack = 2;

// 반사광 검사: 회색 바탕, 반경 12의 유리, 빛 225도(왼쪽 위). 위 가장자리가 아래보다 밝다.
constexpr float RimRadius = 12.0f;
constexpr uint32 RimTopY = 8;
constexpr uint32 RimBottomY = 39;
constexpr int32 MinRimGain = 20;
constexpr int32 MinRimContrast = 10;

// 안티에일리어싱 검사: 회색 바탕, 검정 색조(a 1) 유리의 왼쪽 위 모서리 칸(반경 x 반경)에 중간값이
// 있다.
constexpr uint32 CornerCells = 12;
constexpr float MixLow = 0.2f;
constexpr float MixHigh = 0.8f;

// 분산 검사: 줄무늬 위 분산 0.2의 왼쪽 턱에서 R·B가 크게 다른 픽셀이 있다.
constexpr float DispersionAmount = 0.2f;
constexpr int32 MinChannelSplit = 64;

enum GlassQualityFailure : int {
    GlassSetupFailed = 111,
    GlassRenderFailed = 112,
    GlassOutsideChanged = 113,
    GlassCenterRefracted = 114,
    GlassRefractionMismatch = 115,
    GlassNotDisplaced = 116,
    GlassRimMissing = 117,
    GlassEdgeNotBlended = 118,
    GlassDispersionMissing = 119,
    GlassTransparentNotPremultiplied = 198,
    GlassBlurNotSmoothed = 199
};

// premultiplied 검사(43.10절 1): 투명하게 지운 대상의 오른쪽 반만 회색이고, 색조 흰색 a 0.3과
// 반사광을 켠 유리가 두 반에 걸친다. 왼쪽 반(배경 alpha 0) 유리 픽셀의 rgb는 0이어야 한다.
constexpr LinearColor GlassTestTransparent{0, 0, 0, 0};
constexpr float TransparentSplitX = 48.0f;
constexpr LinearColor TransparentTestTint{1, 1, 1, 0.3f};
constexpr int32 TransparentSlack = 2;

// 흐림 검사(43.10절 13): 테마 기본 흐림 4의 유리 가운데 줄 [CenterX - 6, CenterX + 6)의 빨강 폭이
// 원본 줄무늬(0..255)보다 BlurredRangeLimit 아래로 줄어든다.
constexpr uint32 BlurProbeHalf = 6;
constexpr int32 BlurredRangeLimit = 160;

// 그룹 검사: 회색 바탕에 검정 색조(a 1) 유리 멤버 둘(y [12, 36))이다. 가까운 쌍은 틈 8([36, 44)),
// 먼 쌍은 틈 32([28, 60))이고 틈 가운데 x에서 본다. k 24는 가까운 틈 가운데 거리 4를 -2로 이어
// 붙이고(4 - 24 / 4), 먼 틈 가운데 16은 10으로 남긴다. 유리 픽셀은 검정, 원본은 회색이다.
constexpr float GroupTop = 12.0f;
constexpr float GroupBottom = 36.0f;
constexpr float NearLeftEnd = 36.0f;
constexpr float NearRightStart = 44.0f;
constexpr float FarLeftEnd = 28.0f;
constexpr float FarRightStart = 60.0f;
constexpr float GroupMemberWidth = 28.0f;
constexpr float GroupMergeDistance = 24.0f;
constexpr uint32 NearGapX = 40;
constexpr uint32 FarGapX = 44;
constexpr uint32 NearRightCenterX = 58;
constexpr uint32 NearLeftCenterX = 22;
constexpr GlassGroupKey GroupKey = 1;
// 유리(검정)로 볼 상한과 원본(회색)으로 볼 허용 오차(byte)다.
constexpr int32 GroupDarkLimit = 32;

enum GlassGroupFailure : int {
    GlassGroupRenderFailed = 104,
    GlassGroupNotMerged = 105,
    GlassGroupNotJoined = 106,
    GlassGroupJoinedWithoutMerge = 107,
    GlassGroupFarJoined = 108,
    GlassGroupHiddenMemberDrawn = 109
};

int32 Channel(const Array<uint8>& rgba, uint32 x, uint32 y, uint32 channel) noexcept {
    return rgba[(static_cast<usize>(y) * GlassTestWidth + x) * 4 + channel];
}

bool StripeIsWhite(float position) noexcept {
    return (static_cast<uint32>(position) / StripeWidth) % 2 == 1;
}

// 굴절만 보는 유리 값이다(흐림·색조·채도·반사광 없음).
GlassPaint PureRefraction() noexcept {
    GlassPaint glass;
    glass.style.blurStrength = 0.0f;
    glass.style.dispersion = 0.0f;
    glass.style.saturation = 1.0f;
    glass.style.brightness = 1.0f;
    glass.style.tint = {0, 0, 0, 0};
    glass.style.rimIntensity = 0.0f;
    glass.style.rimBackIntensity = 0.0f;
    return glass;
}

bool AddStripes(PaintList& list) noexcept {
    for (uint32 x = 0; x < GlassTestWidth; x += StripeWidth) {
        const PaintBox stripe{
            Geometry::Root({static_cast<float>(StripeWidth), static_cast<float>(GlassTestHeight)},
                           {1, 0, 0, 1, static_cast<float>(x), 0}),
            StripeIsWhite(static_cast<float>(x)) ? GlassTestWhite : GlassTestBlack, 0};
        if (!list.TryAddBox(stripe)) {
            return false;
        }
    }

    return true;
}

bool AddGray(PaintList& list) noexcept {
    const PaintBox gray{
        Geometry::Root({static_cast<float>(GlassTestWidth), static_cast<float>(GlassTestHeight)},
                       {}),
        GlassTestGray, 0};
    return list.TryAddBox(gray).IsOk();
}

bool AddGlass(PaintList& list, const GlassPaint& glass) noexcept {
    const Geometry geometry = Geometry::Root({GlassRight - GlassLeft, GlassBottom - GlassTop},
                                             {1, 0, 0, 1, GlassLeft, GlassTop});
    return list.TryAddGlass(geometry, glass, 1).IsOk();
}

} // namespace

int VerifyGlassQuality(Allocator& allocator, LaneUiRenderer& renderer) noexcept {
    auto target =
        renderer.CreateRenderTarget(GlassTestWidth, GlassTestHeight, UiTextureSampling::Image);
    if (!target) {
        return GlassSetupFailed;
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    PaintList list(allocator);
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    Array<uint8> pixels(allocator);
    const auto render = [&](bool stripes, const GlassPaint& glass) noexcept {
        list.Clear();
        return (stripes ? AddStripes(list) : AddGray(list)) && AddGlass(list, glass) &&
               batch.Build(list) &&
               DrawAndCapture(renderer, buffer, target.Value(), GlassTestWidth, GlassTestHeight,
                              GlassTestClear, batch, pixels) &&
               pixels.Size() == static_cast<usize>(GlassTestWidth) * GlassTestHeight * 4;
    };

    // 1. 굴절: 왼쪽 턱 픽셀이 CPU 예측 자리(x + 0.5 + 밀림)의 줄 색을 보인다.
    const GlassPaint refraction = PureRefraction();
    if (!render(true, refraction)) {
        return GlassRenderFailed;
    }

    const auto stripeValue = [](float position) noexcept {
        return StripeIsWhite(position) ? 255 : 0;
    };
    if (math::Abs(Channel(pixels, OutsideX, ProbeRow, 0) -
                  stripeValue(static_cast<float>(OutsideX) + 0.5f)) > OriginalSlack) {
        Log::Error(LogUiDemo, "Glass quality: a pixel outside the glass changed ({Value})",
                   Channel(pixels, OutsideX, ProbeRow, 0));
        return GlassOutsideChanged;
    }

    if (math::Abs(Channel(pixels, CenterX, ProbeRow, 0) -
                  stripeValue(static_cast<float>(CenterX) + 0.5f)) > OriginalSlack) {
        Log::Error(LogUiDemo, "Glass quality: the flat glass center is refracted ({Value})",
                   Channel(pixels, CenterX, ProbeRow, 0));
        return GlassCenterRefracted;
    }

    const GlassStyle& style = refraction.style;
    uint32 displaced = 0;
    for (uint32 x = static_cast<uint32>(GlassLeft); x < CenterX; ++x) {
        const float center = static_cast<float>(x) + 0.5f;
        const float distance = GlassLeft - center;
        const float sampleAt =
            center + GlassRefractionOffset(distance, style.bezelWidth, style.thickness,
                                           style.refractiveIndex);
        const float boundary = static_cast<float>(StripeWidth) *
                               math::Round(sampleAt / static_cast<float>(StripeWidth));
        if (math::Abs(sampleAt - boundary) < StripeMargin) {
            continue;
        }

        const int32 expected = stripeValue(sampleAt);
        const int32 actual = Channel(pixels, x, ProbeRow, 0);
        if (math::Abs(actual - expected) > ColorSlack) {
            Log::Error(
                LogUiDemo,
                "Glass quality: pixel {X} shows {Actual}, the refraction predicts {Expected} "
                "(sample at {Sample})",
                x, actual, expected, sampleAt);
            return GlassRefractionMismatch;
        }

        displaced += expected != stripeValue(center) ? 1 : 0;
    }

    if (displaced < MinDisplacedPixels) {
        Log::Error(LogUiDemo,
                   "Glass quality: only {Count} bezel pixels are displaced (need {Need})",
                   displaced, MinDisplacedPixels);
        return GlassNotDisplaced;
    }

    // 2. 반사광: 회색 위 둥근 유리의 위(빛 쪽) 가장자리가 바탕보다, 그리고 아래보다 밝다.
    GlassPaint rim = PureRefraction();
    rim.shape.cornerRadius = {RimRadius, RimRadius, RimRadius, RimRadius};
    rim.style.rimIntensity = DefaultGlassRimIntensity;
    rim.style.rimBackIntensity = DefaultGlassRimBackIntensity;
    if (!render(false, rim)) {
        return GlassRenderFailed;
    }

    const int32 gray = Channel(pixels, OutsideX, ProbeRow, 0);
    const int32 top = Channel(pixels, CenterX, RimTopY, 0);
    const int32 bottom = Channel(pixels, CenterX, RimBottomY, 0);
    if (top - gray < MinRimGain || top - bottom < MinRimContrast) {
        Log::Error(LogUiDemo,
                   "Glass quality: rim light top {Top}, bottom {Bottom}, background {Gray}", top,
                   bottom, gray);
        return GlassRimMissing;
    }

    // 3. 안티에일리어싱: 검정 색조 유리의 둥근 모서리 칸에 바탕과 검정이 섞인 픽셀이 있다.
    GlassPaint dark = PureRefraction();
    dark.shape.cornerRadius = {RimRadius, RimRadius, RimRadius, RimRadius};
    dark.style.tint = {0, 0, 0, 1};
    if (!render(false, dark)) {
        return GlassRenderFailed;
    }

    bool blended = false;
    const auto left = static_cast<uint32>(GlassLeft);
    const auto upper = static_cast<uint32>(GlassTop);
    for (uint32 dy = 0; dy < CornerCells; ++dy) {
        for (uint32 dx = 0; dx < CornerCells; ++dx) {
            const float ratio = static_cast<float>(Channel(pixels, left + dx, upper + dy, 0)) /
                                static_cast<float>(math::Max(gray, 1));
            blended |= ratio > MixLow && ratio < MixHigh;
        }
    }

    if (!blended) {
        Log::Error(LogUiDemo, "Glass quality: the rounded corner has no blended edge pixel");
        return GlassEdgeNotBlended;
    }

    // 4. 분산: 줄무늬 위 턱에서 빨강·파랑 표본 자리가 달라 두 채널이 크게 갈리는 픽셀이 있다.
    GlassPaint dispersion = PureRefraction();
    dispersion.style.dispersion = DispersionAmount;
    if (!render(true, dispersion)) {
        return GlassRenderFailed;
    }

    bool split = false;
    for (uint32 x = static_cast<uint32>(GlassLeft); x < CenterX; ++x) {
        split |= math::Abs(Channel(pixels, x, ProbeRow, 0) - Channel(pixels, x, ProbeRow, 2)) >=
                 MinChannelSplit;
    }

    if (!split) {
        Log::Error(LogUiDemo, "Glass quality: dispersion does not separate red and blue");
        return GlassDispersionMissing;
    }

    // 5. premultiplied: 투명한 대상 위 유리는 배경 alpha 0 자리에 색을 더하지 않는다.
    GlassPaint transparentGlass = PureRefraction();
    transparentGlass.style.tint = TransparentTestTint;
    transparentGlass.style.rimIntensity = DefaultGlassRimIntensity;
    transparentGlass.style.rimBackIntensity = DefaultGlassRimBackIntensity;
    list.Clear();
    const PaintBox half{Geometry::Root({static_cast<float>(GlassTestWidth) - TransparentSplitX,
                                        static_cast<float>(GlassTestHeight)},
                                       {1, 0, 0, 1, TransparentSplitX, 0}),
                        GlassTestGray, 0};
    if (!list.TryAddBox(half) || !AddGlass(list, transparentGlass) || !batch.Build(list) ||
        !DrawAndCapture(renderer, buffer, target.Value(), GlassTestWidth, GlassTestHeight,
                        GlassTestTransparent, batch, pixels) ||
        pixels.Size() != static_cast<usize>(GlassTestWidth) * GlassTestHeight * 4) {
        return GlassRenderFailed;
    }

    for (uint32 y = static_cast<uint32>(GlassTop); y < static_cast<uint32>(GlassBottom); ++y) {
        for (uint32 x = static_cast<uint32>(GlassLeft); x < static_cast<uint32>(TransparentSplitX);
             ++x) {
            const int32 alpha = Channel(pixels, x, y, 3);
            const int32 brightest =
                math::Max(Channel(pixels, x, y, 0),
                          math::Max(Channel(pixels, x, y, 1), Channel(pixels, x, y, 2)));
            if (alpha <= TransparentSlack && brightest > TransparentSlack) {
                Log::Error(LogUiDemo,
                           "Glass quality: glass over a transparent pixel ({X}, {Y}) wrote color "
                           "{Color} with alpha {Alpha}",
                           x, y, brightest, alpha);
                return GlassTransparentNotPremultiplied;
            }
        }
    }

    // 6. 테마 기본 흐림(4)이 가운데 줄무늬를 고르게 한다(흐림 0만 보던 빈틈 — 43.10절 13).
    GlassPaint blurred = PureRefraction();
    blurred.style.blurStrength = DefaultGlassBlurStrength;
    if (!render(true, blurred)) {
        return GlassRenderFailed;
    }

    int32 lowest = 255;
    int32 highest = 0;
    for (uint32 x = CenterX - BlurProbeHalf; x < CenterX + BlurProbeHalf; ++x) {
        lowest = math::Min(lowest, Channel(pixels, x, ProbeRow, 0));
        highest = math::Max(highest, Channel(pixels, x, ProbeRow, 0));
    }

    if (highest - lowest >= BlurredRangeLimit) {
        Log::Error(LogUiDemo,
                   "Glass quality: the default blur leaves the stripes at range {Range} (limit "
                   "{Limit})",
                   highest - lowest, BlurredRangeLimit);
        return GlassBlurNotSmoothed;
    }

    return 0;
}

int VerifyGlassGroup(Allocator& allocator, LaneUiRenderer& renderer) noexcept {
    auto target =
        renderer.CreateRenderTarget(GlassTestWidth, GlassTestHeight, UiTextureSampling::Image);
    if (!target) {
        return GlassGroupRenderFailed;
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    PaintList list(allocator);
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    Array<uint8> pixels(allocator);
    const Geometry space = Geometry::Root(
        {static_cast<float>(GlassTestWidth), static_cast<float>(GlassTestHeight)}, {});
    // 검정 색조로 덮는 멤버다(굴절·흐림·반사광 없음 — 유리 픽셀은 덮음 x 불투명도만큼 검정).
    const auto member = [&](float left, float mergeDistance, float opacity) noexcept {
        GlassPaint glass = PureRefraction();
        glass.style.tint = GlassTestBlack;
        glass.style.mergeDistance = mergeDistance;
        glass.group = GroupKey;
        glass.space = space;
        glass.shape.rect = {{left, GroupTop}, {left + GroupMemberWidth, GroupBottom}};
        glass.shape.opacity = opacity;
        const Geometry geometry = Geometry::Root({GroupMemberWidth, GroupBottom - GroupTop},
                                                 {1, 0, 0, 1, left, GroupTop});
        return list.TryAddGlass(geometry, glass, 1).IsOk();
    };
    // 왼쪽 멤버는 leftEnd에서 끝나고 오른쪽 멤버는 rightStart에서 시작한다.
    const auto render = [&](float leftEnd, float rightStart, float mergeDistance,
                            float rightOpacity) noexcept {
        list.Clear();
        return AddGray(list) && member(leftEnd - GroupMemberWidth, mergeDistance, 1) &&
               member(rightStart, mergeDistance, rightOpacity) && batch.Build(list) &&
               DrawAndCapture(renderer, buffer, target.Value(), GlassTestWidth, GlassTestHeight,
                              GlassTestClear, batch, pixels) &&
               pixels.Size() == static_cast<usize>(GlassTestWidth) * GlassTestHeight * 4;
    };
    const uint32 probeRow = static_cast<uint32>((GroupTop + GroupBottom) * 0.5f);
    const auto dark = [&](uint32 x) noexcept {
        return Channel(pixels, x, probeRow, 0) <= GroupDarkLimit;
    };

    // 1. 가까운 두 멤버(k 24)는 명령 하나이고 틈 가운데가 이어져 유리다.
    if (!render(NearLeftEnd, NearRightStart, GroupMergeDistance, 1)) {
        return GlassGroupRenderFailed;
    }

    if (batch.Glass().Size() != 1 || batch.Glass()[0].shapeCount != 2) {
        Log::Error(LogUiDemo, "Glass group: two members did not merge into one glass draw");
        return GlassGroupNotMerged;
    }

    if (!dark(NearLeftCenterX) || !dark(NearRightCenterX) || !dark(NearGapX)) {
        Log::Error(LogUiDemo,
                   "Glass group: the near pair is not joined (left {Left}, gap {Gap}, right "
                   "{Right})",
                   Channel(pixels, NearLeftCenterX, probeRow, 0),
                   Channel(pixels, NearGapX, probeRow, 0),
                   Channel(pixels, NearRightCenterX, probeRow, 0));
        return GlassGroupNotJoined;
    }

    // 2. k 0이면 같은 틈이 원본 그대로다.
    if (!render(NearLeftEnd, NearRightStart, 0, 1)) {
        return GlassGroupRenderFailed;
    }

    if (dark(NearGapX)) {
        Log::Error(LogUiDemo, "Glass group: the gap is filled although the merge distance is 0");
        return GlassGroupJoinedWithoutMerge;
    }

    // 3. 먼 두 멤버(틈 32)는 k 24에서도 떨어져 있다.
    if (!render(FarLeftEnd, FarRightStart, GroupMergeDistance, 1)) {
        return GlassGroupRenderFailed;
    }

    if (dark(FarGapX)) {
        Log::Error(LogUiDemo, "Glass group: the far pair is joined ({Value})",
                   Channel(pixels, FarGapX, probeRow, 0));
        return GlassGroupFarJoined;
    }

    // 4. 불투명도 0인 멤버 자리는 원본 그대로이고 다른 멤버는 그대로 그린다.
    if (!render(NearLeftEnd, NearRightStart, GroupMergeDistance, 0)) {
        return GlassGroupRenderFailed;
    }

    if (dark(NearRightCenterX) || !dark(NearLeftCenterX)) {
        Log::Error(LogUiDemo,
                   "Glass group: a hidden member is drawn or the visible one is missing (hidden "
                   "{Hidden}, visible {Visible})",
                   Channel(pixels, NearRightCenterX, probeRow, 0),
                   Channel(pixels, NearLeftCenterX, probeRow, 0));
        return GlassGroupHiddenMemberDrawn;
    }

    return 0;
}

} // namespace rocks::ui
