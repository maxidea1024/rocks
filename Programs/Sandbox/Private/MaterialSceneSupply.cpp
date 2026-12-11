#include "MaterialSceneSupply.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RenderView.h>
#include <Renderer/SceneSupply.h>
#include <stdio.h>

#include "MaterialSceneMsaa.h"

namespace sandbox {

namespace {

// 색 복사 byte 허용이다(UNORM 반올림과 half 저장 차이 — 28.7절).
constexpr rocks::int32 SupplyCopyByteTolerance = 1;
constexpr double SupplyByteScale = 255.0;
// 투명 결과 허용이다: 4/255 + 기대 값의 3%(bilinear 가중 정밀도·half 저장 — 28.7절).
constexpr double SupplyResultAbsoluteTolerance = 4.0 / 255.0;
constexpr double SupplyResultRelativeTolerance = 0.03;
// bilinear 네 texel의 부호화 값 퍼짐이 이보다 크면 경계로 보고 대조하지 않는다.
constexpr double SupplyBilinearSpreadLimit = 0.25;
// DepthFade opacity가 이 범위 밖(0·1에 붙음)이면 비공허 수에 넣지 않는다.
constexpr double SupplyFadeOpenLow = 0.02;
constexpr double SupplyFadeOpenHigh = 0.98;
// DepthFade 하한(UE UE_DELTA — LowerScene DepthFadeMinimumDistance와 같다)이다.
constexpr double SupplyFadeMinimumDistance = 0.00001;
// 비공허 최소 픽셀 수다(28.7절).
constexpr rocks::uint32 SupplyMinimumPixels = 64;
// 어긋난 픽셀 가운데 출력하는 수다(진단 — 나머지는 수만 센다).
constexpr rocks::uint32 SupplyMaxPrinted = 4;
// view 가장자리에서 빼는 픽셀 수다.
constexpr rocks::int32 SupplyViewEdge = 1;

rocks::render::SceneSupplyView SupplyViewOf(const SceneSupplyViewReadback& view) noexcept {
    rocks::render::SceneSupplyView supply;
    supply.renderSize = rocks::Vec2d(view.renderSize.x, view.renderSize.y);
    supply.viewRectMin = rocks::Vec2d(view.viewRectMin.x, view.viewRectMin.y);
    supply.bufferSize = rocks::Vec2d(view.bufferSize.x, view.bufferSize.y);
    return supply;
}

rocks::usize SupplyTexel(const SceneSupplyViewReadback& view, rocks::int32 x,
                         rocks::int32 y) noexcept {
    return static_cast<rocks::usize>(y) * view.bufferSize.x + x;
}

// 복사본 texel 하나의 부호화 값(byte ÷ 255)이다.
rocks::Vec4d SupplyCopyTexel(const SceneSupplyViewReadback& view, rocks::int32 x,
                             rocks::int32 y) noexcept {
    const rocks::uint8* bytes = view.copy.Data() + SupplyTexel(view, x, y) * 4;
    return rocks::Vec4d(bytes[0] / SupplyByteScale, bytes[1] / SupplyByteScale,
                        bytes[2] / SupplyByteScale, bytes[3] / SupplyByteScale);
}

bool InsideViewRect(const SceneSupplyViewReadback& view, rocks::int32 x, rocks::int32 y,
                    rocks::int32 margin) noexcept {
    return x >= view.viewRectMin.x + margin && y >= view.viewRectMin.y + margin &&
           x < view.viewRectMin.x + view.renderSize.x - margin &&
           y < view.viewRectMin.y + view.renderSize.y - margin;
}

// 복사본의 bilinear clamp 표본(부호화 값)이다. spread는 네 texel rgb 퍼짐의 최댓값, outside는
// texel 하나라도 view 사각형 밖(정의하지 않은 값)인가다.
rocks::Vec4d SupplyBilinearCopy(const SceneSupplyViewReadback& view, const rocks::Vec2d& uv,
                                double& spread, bool& outside) noexcept {
    const double px = uv.x * view.bufferSize.x - 0.5;
    const double py = uv.y * view.bufferSize.y - 0.5;
    const double fx0 = rocks::math::Floor(px);
    const double fy0 = rocks::math::Floor(py);
    const double fx = px - fx0;
    const double fy = py - fy0;
    const rocks::int32 xs[2] = {
        rocks::math::Clamp(static_cast<rocks::int32>(fx0), 0, view.bufferSize.x - 1),
        rocks::math::Clamp(static_cast<rocks::int32>(fx0) + 1, 0, view.bufferSize.x - 1)};
    const rocks::int32 ys[2] = {
        rocks::math::Clamp(static_cast<rocks::int32>(fy0), 0, view.bufferSize.y - 1),
        rocks::math::Clamp(static_cast<rocks::int32>(fy0) + 1, 0, view.bufferSize.y - 1)};
    const double weights[2][2] = {{(1.0 - fx) * (1.0 - fy), fx * (1.0 - fy)},
                                  {(1.0 - fx) * fy, fx * fy}};
    rocks::Vec4d sum(0.0, 0.0, 0.0, 0.0);
    double low[3] = {1.0, 1.0, 1.0};
    double high[3] = {0.0, 0.0, 0.0};
    outside = false;
    for (rocks::uint32 row = 0; row < 2; ++row) {
        for (rocks::uint32 column = 0; column < 2; ++column) {
            const rocks::Vec4d texel = SupplyCopyTexel(view, xs[column], ys[row]);
            sum = sum + texel * weights[row][column];
            const double channels[3] = {texel.x, texel.y, texel.z};
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                low[channel] = rocks::math::Min(low[channel], channels[channel]);
                high[channel] = rocks::math::Max(high[channel], channels[channel]);
            }

            outside = outside || !InsideViewRect(view, xs[column], ys[row], 0);
        }
    }

    spread = 0.0;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        spread = rocks::math::Max(spread, high[channel] - low[channel]);
    }

    return sum;
}

// 픽셀 중심 clip 위치(w = 1)다.
rocks::Vec4d SupplyPixelClip(const SceneSupplyViewReadback& view, rocks::int32 x,
                             rocks::int32 y) noexcept {
    const double ndcX = (x + 0.5 - view.viewRectMin.x) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5 - view.viewRectMin.y) / view.renderSize.y * 2.0;
    return rocks::Vec4d(ndcX, ndcY, 0.0, 1.0);
}

bool SupplyWithin(double actual, double expected) noexcept {
    return rocks::math::Abs(actual - expected) <=
           SupplyResultAbsoluteTolerance +
               SupplyResultRelativeTolerance * rocks::math::Abs(expected);
}

// 대조 view 하나다.
void CheckSceneSupplyView(const char* label, rocks::uint32 samples, rocks::uint32 index,
                          const SceneSupplyViewReadback& view, SceneSupplyCheck check) noexcept {
    const char* const names[SceneSupplyCheckedViewCount] = {"forward", "deferred", "offset rect"};
    const char* name = names[index];
    const rocks::usize pixels =
        static_cast<rocks::usize>(view.bufferSize.x) * static_cast<rocks::usize>(view.bufferSize.y);
    const bool sized = view.present && view.baseline.Size() == pixels * 4 * sizeof(rocks::uint16) &&
                       view.result.Size() == pixels * 4 * sizeof(rocks::uint16) &&
                       view.copy.Size() == pixels * 4 &&
                       view.depth.Size() == pixels * sizeof(float) &&
                       view.planes.Size() == pixels && view.pixelDepth.Size() == pixels;
    check(sized, "the scene supply view reads back its colors, copy, depth and references");
    if (!sized) {
        printf("    %s scene supply %ux %s view: no readback\n", label, samples, name);
        return;
    }

    check(view.preExposure != 1.0f,
          "the scene supply view pre-exposure is not 1 (the decode divides by it)");
    check(!view.copyWithoutPlanes,
          "the scene supply view has no scene color copy before the scene reading planes");
    check(view.copyWithPlanes,
          "the scene supply view copies the scene color when it draws a scene reading material");
    const rocks::render::SceneSupplyView supply = SupplyViewOf(view);
    const double oneOverPreExposure = 1.0 / view.preExposure;
    const rocks::Vec4 invDeviceZ(view.invDeviceZToWorldZ[0], view.invDeviceZToWorldZ[1],
                                 view.invDeviceZToWorldZ[2], view.invDeviceZToWorldZ[3]);

    // 색 복사(view 사각형 안 모든 픽셀): 판 없는 프레임 장면 색의 부호화와 byte ±1이다.
    rocks::uint32 copyChecked = 0;
    rocks::uint32 copyFailed = 0;
    rocks::uint32 copyNonZero = 0;
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize texel = SupplyTexel(view, x, y);
            const rocks::LinearColor scene = MsaaSceneColor(view.baseline, texel);
            const rocks::Vec4d encoded = rocks::render::EncodeSceneColorCopy(
                rocks::Vec4d(scene.r, scene.g, scene.b, scene.a));
            const double expected[4] = {encoded.x, encoded.y, encoded.z, encoded.w};
            const rocks::uint8* stored = view.copy.Data() + texel * 4;
            bool same = true;
            for (rocks::uint32 channel = 0; channel < 4; ++channel) {
                const rocks::int32 byte = static_cast<rocks::int32>(
                    rocks::math::Floor(expected[channel] * SupplyByteScale + 0.5));
                same =
                    same && rocks::math::Abs(byte - static_cast<rocks::int32>(stored[channel])) <=
                                SupplyCopyByteTolerance;
            }

            ++copyChecked;
            copyNonZero += stored[0] != 0 || stored[1] != 0 || stored[2] != 0 ? 1u : 0u;
            if (!same) {
                if (copyFailed < SupplyMaxPrinted) {
                    printf("    %s scene supply %ux %s copy (%d, %d): stored (%u, %u, %u, %u), "
                           "scene (%.4f, %.4f, %.4f, %.4f) encodes (%.4f, %.4f, %.4f, %.4f)\n",
                           label, samples, name, x, y, stored[0], stored[1], stored[2], stored[3],
                           scene.r, scene.g, scene.b, scene.a, expected[0] * SupplyByteScale,
                           expected[1] * SupplyByteScale, expected[2] * SupplyByteScale,
                           expected[3] * SupplyByteScale);
                }

                ++copyFailed;
            }
        }
    }

    printf("    %s scene supply %ux %s copy: %u pixels, %u differ, %u non-zero\n", label, samples,
           name, copyChecked, copyFailed, copyNonZero);
    check(copyFailed == 0,
          "the scene color copy is the encoded scene color before translucency (byte +-1)");
    check(copyNonZero >= SupplyMinimumPixels, "the scene color copy is not empty");

    // 투명 결과다.
    rocks::uint32 tintChecked = 0;
    rocks::uint32 tintFailed = 0;
    rocks::uint32 tintOffsetMatters = 0;
    rocks::uint32 tintNonZero = 0;
    rocks::uint32 fadeChecked = 0;
    rocks::uint32 fadeFailed = 0;
    rocks::uint32 fadeOpen = 0;
    rocks::uint32 ambiguous = 0;
    double fadeLow = 1e300;
    double fadeHigh = -1e300;
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize texel = SupplyTexel(view, x, y);
            const rocks::uint8 plane = view.planes[texel];
            if (plane == SceneSupplyNoPlane) {
                continue;
            }

            if (plane == SceneSupplySilhouette || !InsideViewRect(view, x, y, SupplyViewEdge)) {
                ++ambiguous;
                continue;
            }

            const rocks::LinearColor actual = MsaaSceneColor(view.result, texel);
            const double actualRgb[3] = {actual.r, actual.g, actual.b};
            double expected[3] = {};
            if (plane == SceneSupplyColorTintPlane) {
                const rocks::Vec2d uv = rocks::render::SceneScreenUvFromOffsetFraction(
                    SupplyPixelClip(view, x, y),
                    rocks::Vec2d(SceneSupplyOffsetFraction[0], SceneSupplyOffsetFraction[1]),
                    supply);
                double spread = 0.0;
                bool outside = false;
                const rocks::Vec4d sampled = SupplyBilinearCopy(view, uv, spread, outside);
                if (outside || spread > SupplyBilinearSpreadLimit) {
                    ++ambiguous;
                    continue;
                }

                const rocks::Vec4d decoded =
                    rocks::render::DecodeSceneColorCopy(sampled, oneOverPreExposure);
                const double decodedRgb[3] = {decoded.x, decoded.y, decoded.z};
                // offset 없이 제 픽셀을 읽었을 때 값(offset이 결과를 바꿨는지 — 비공허)이다.
                const rocks::Vec4d own = rocks::render::DecodeSceneColorCopy(
                    SupplyCopyTexel(view, x, y), oneOverPreExposure);
                const double ownRgb[3] = {own.x, own.y, own.z};
                bool offsetMatters = false;
                bool nonZero = false;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    expected[channel] =
                        decodedRgb[channel] * SceneSupplyTint[channel] * view.preExposure;
                    const double withoutOffset =
                        ownRgb[channel] * SceneSupplyTint[channel] * view.preExposure;
                    offsetMatters =
                        offsetMatters || !SupplyWithin(withoutOffset, expected[channel]);
                    nonZero = nonZero || expected[channel] > SupplyResultAbsoluteTolerance;
                }

                ++tintChecked;
                tintOffsetMatters += offsetMatters ? 1u : 0u;
                tintNonZero += nonZero ? 1u : 0u;
            } else {
                const double sceneDepth = rocks::render::ConvertFromDeviceZ(
                    MsaaSceneFloat(view.depth, texel), invDeviceZ);
                const double difference = sceneDepth - view.pixelDepth[texel];
                const double opacity =
                    rocks::math::Clamp(difference / rocks::math::Max(SceneSupplyFadeDistance,
                                                                     SupplyFadeMinimumDistance),
                                       0.0, 1.0);
                const rocks::LinearColor before = MsaaSceneColor(view.baseline, texel);
                const double beforeRgb[3] = {before.r, before.g, before.b};
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    expected[channel] =
                        SceneSupplyDepthFadeEmissive[channel] * view.preExposure * opacity +
                        beforeRgb[channel] * (1.0 - opacity);
                }

                ++fadeChecked;
                fadeOpen += opacity > SupplyFadeOpenLow && opacity < SupplyFadeOpenHigh ? 1u : 0u;
                fadeLow = rocks::math::Min(fadeLow, difference);
                fadeHigh = rocks::math::Max(fadeHigh, difference);
            }

            bool same = true;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                same = same && SupplyWithin(actualRgb[channel], expected[channel]);
            }

            if (same) {
                continue;
            }

            rocks::uint32& failed = plane == SceneSupplyColorTintPlane ? tintFailed : fadeFailed;
            if (failed < SupplyMaxPrinted) {
                printf("    %s scene supply %ux %s %s (%d, %d): (%.4f, %.4f, %.4f), expected "
                       "(%.4f, %.4f, %.4f)\n",
                       label, samples, name,
                       plane == SceneSupplyColorTintPlane ? "scene color" : "depth fade", x, y,
                       actualRgb[0], actualRgb[1], actualRgb[2], expected[0], expected[1],
                       expected[2]);
            }

            ++failed;
        }
    }

    printf("    %s scene supply %ux %s: scene color %u pixels (%u differ, %u offset matters, %u "
           "non-zero), depth fade %u pixels (%u differ, %u open, depth difference %.2f..%.2f "
           "cm), %u ambiguous\n",
           label, samples, name, tintChecked, tintFailed, tintOffsetMatters, tintNonZero,
           fadeChecked, fadeFailed, fadeOpen, fadeChecked > 0 ? fadeLow : 0.0,
           fadeChecked > 0 ? fadeHigh : 0.0, ambiguous);
    check(tintFailed == 0,
          "the SceneColor material reads the decoded copy at the offset fraction uv");
    check(fadeFailed == 0, "the DepthFade material fades by the scene depth minus the pixel depth");
    check(tintOffsetMatters >= SupplyMinimumPixels && tintNonZero >= SupplyMinimumPixels,
          "the SceneColor plane covers pixels whose offset read changes the result");
    check(fadeOpen >= SupplyMinimumPixels, "the DepthFade plane covers pixels with a partial fade");
}

} // namespace

void CheckSceneSupplyScene(const char* label, const SceneSupplyReadback& run,
                           SceneSupplyCheck check) noexcept {
    check(run.awayPresent, "the scene supply away view renders");
    check(run.awayPresent && !run.awayCopy,
          "a view without scene reading translucency has no scene color copy");
    for (rocks::uint32 index = 0; index < SceneSupplyCheckedViewCount; ++index) {
        CheckSceneSupplyView(label, run.requestedSamples, index, run.views[index], check);
    }

    // MSAA 실행은 Forward+ 두 view가 표본 수를 받아야 복사 PS MSAA 판을 덮는다(장치가 낮추면
    // 사유를 출력한다 — RunMsaaScene과 같다).
    if (run.requestedSamples > 1) {
        const SceneSupplyViewReadback& forward = run.views[SceneSupplyForwardView];
        const SceneSupplyViewReadback& offset = run.views[SceneSupplyOffsetView];
        printf("    %s scene supply %ux: device takes %u, forward views take %u and %u samples, "
               "deferred %u\n",
               label, run.requestedSamples, run.deviceSamples, forward.sampleCount,
               offset.sampleCount, run.views[SceneSupplyDeferredView].sampleCount);
        check(forward.sampleCount == run.deviceSamples && offset.sampleCount == run.deviceSamples,
              "the scene supply forward views take the device sample count");
        check(run.views[SceneSupplyDeferredView].sampleCount == 1,
              "the scene supply deferred view is single sampled");
    }
}

} // namespace sandbox
