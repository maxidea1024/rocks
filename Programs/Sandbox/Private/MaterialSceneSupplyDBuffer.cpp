#include "MaterialSceneSupplyDBuffer.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Renderer/SceneSupply.h>
#include <stdio.h>

#include "MaterialSceneMsaa.h"

namespace sandbox {

namespace {

// probe 결과 허용이다: 0.003 + 0.5%(Unlit 불투명 — 표본은 point, half 저장만 남는다 — 28.7.2절).
constexpr double DBufferProbeAbsoluteTolerance = 0.003;
constexpr double DBufferProbeRelativeTolerance = 0.005;
// 비공허 최소 픽셀 수다(28.7.2절).
constexpr rocks::uint32 DBufferProbeMinimumPixels = 64;
// 어긋난 픽셀 가운데 출력하는 수다.
constexpr rocks::uint32 DBufferProbeMaxPrinted = 4;
// view 가장자리에서 빼는 픽셀 수다.
constexpr rocks::int32 DBufferProbeViewEdge = 1;
// DBuffer 색인이다(MaterialSceneSupplyDBuffer.h — A·B·C).
constexpr rocks::uint32 DBufferProbeIndexColor = 0;
constexpr rocks::uint32 DBufferProbeIndexNormal = 1;
constexpr rocks::uint32 DBufferProbeIndexSurface = 2;
// sRGB 해독을 빠뜨린 판이 쓰는 byte 배율이다(RGBA8Unorm으로 읽음).
constexpr double DBufferProbeByteScale = 255.0;

// 틀린 조회 판이다(28.7.2절 개정 249).
enum DBufferProbeAlternative : rocks::uint32 {
    DBufferWrongFlipY,
    DBufferWrongXMinus,
    DBufferWrongXPlus,
    DBufferWrongYMinus,
    DBufferWrongYPlus,
    DBufferWrongColorNotDecoded,
    DBufferWrongSwapAB,
    DBufferWrongViewRectMin,
    DBufferProbeAlternativeCount
};

constexpr const char* DBufferProbeAlternativeNames[DBufferProbeAlternativeCount] = {
    "y flip", "x - 1",          "x + 1",           "y - 1",
    "y + 1",  "A without sRGB", "A and B swapped", "missing viewRectMin"};

constexpr const char* DBufferProbeNames[SceneSupplyDBufferProbeCount] = {"", "color", "normal",
                                                                         "surface", "alpha"};

struct DBufferProbeTotals {
    rocks::uint32 alternatives[DBufferProbeAlternativeCount] = {};
    // Forward+ view 합의 probe별 덮인 픽셀(값이 clear 조회와 다르다)과 clear 픽셀이다.
    rocks::uint32 covered[SceneSupplyDBufferProbeCount] = {};
    rocks::uint32 clear[SceneSupplyDBufferProbeCount] = {};
    // Deferred view의 probe별 대조 픽셀이다.
    rocks::uint32 deferred[SceneSupplyDBufferProbeCount] = {};
};

rocks::usize DBufferProbeTexel(const SceneSupplyViewReadback& view, rocks::int32 x,
                               rocks::int32 y) noexcept {
    return static_cast<rocks::usize>(y) * view.bufferSize.x + x;
}

bool DBufferProbeInside(const SceneSupplyViewReadback& view, rocks::int32 x,
                        rocks::int32 y) noexcept {
    return x >= view.viewRectMin.x + DBufferProbeViewEdge &&
           y >= view.viewRectMin.y + DBufferProbeViewEdge &&
           x < view.viewRectMin.x + view.renderSize.x - DBufferProbeViewEdge &&
           y < view.viewRectMin.y + view.renderSize.y - DBufferProbeViewEdge;
}

// texel의 DBuffer 표본이다(readback이 비면 clear 값 — Deferred view). 버퍼 밖 texel은 가장자리로
// 자른다(틀린 판만 밖을 가리킨다).
rocks::render::SceneDBufferSample DBufferProbeSampleAt(const SceneSupplyViewReadback& view,
                                                       rocks::IntVec2 texel) noexcept {
    if (view.dbufferA.IsEmpty()) {
        return rocks::render::SceneDBufferSample{};
    }

    const rocks::int32 x = rocks::math::Clamp(texel.x, 0, view.bufferSize.x - 1);
    const rocks::int32 y = rocks::math::Clamp(texel.y, 0, view.bufferSize.y - 1);
    const rocks::usize at = DBufferProbeTexel(view, x, y) * 4;
    rocks::render::SceneDBufferTexels texels;
    for (rocks::uint32 channel = 0; channel < 4; ++channel) {
        texels.a[channel] = view.dbufferA[at + channel];
        texels.b[channel] = view.dbufferB[at + channel];
        texels.c[channel] = view.dbufferC[at + channel];
    }

    return rocks::render::SceneDBufferSampleOf(texels);
}

// Alpha probe가 읽는 texel이다(ScreenPosition.ViewportUV → DBufferUvFromViewportUv: buffer uv로
// 바꿔 bilinear 창으로 자른 뒤 point texel). withRectMin이 거짓이면 viewRectMin을 빠뜨린 판이다.
rocks::IntVec2 DBufferProbeViewportTexel(const SceneSupplyViewReadback& view, rocks::int32 x,
                                         rocks::int32 y, bool withRectMin) noexcept {
    rocks::render::SceneSupplyView supply;
    supply.renderSize = rocks::Vec2d(view.renderSize.x, view.renderSize.y);
    supply.viewRectMin = rocks::Vec2d(view.viewRectMin.x, view.viewRectMin.y);
    supply.bufferSize = rocks::Vec2d(view.bufferSize.x, view.bufferSize.y);
    const rocks::Vec2d viewportUv((x + 0.5 - view.viewRectMin.x) / view.renderSize.x,
                                  (y + 0.5 - view.viewRectMin.y) / view.renderSize.y);
    const rocks::Vec2d bufferUv =
        withRectMin ? rocks::render::SceneViewportUvToBufferUv(viewportUv, supply)
                    : rocks::Vec2d(viewportUv.x * supply.renderSize.x / supply.bufferSize.x,
                                   viewportUv.y * supply.renderSize.y / supply.bufferSize.y);
    return rocks::render::ScenePointTexel(
        rocks::render::SceneClampToBufferBilinear(bufferUv, supply), view.bufferSize);
}

// probe 하나의 emissive(preExposure 전)다. receives가 거짓이면 조회가 (0, 0, 0, 1)이다(Deferred
// view — 공급 없음과 같은 값).
void DBufferProbeValues(rocks::uint8 probe, const rocks::render::SceneDBufferSample& sample,
                        bool receives, double (&out)[3]) noexcept {
    const auto lookup = [&](rocks::uint32 index) noexcept {
        return rocks::render::SceneDBufferLookupValue(index, sample, receives);
    };
    if (probe == SceneSupplyDBufferColorProbe) {
        const rocks::Vec4d color = lookup(DBufferProbeIndexColor);
        out[0] = color.x;
        out[1] = color.y;
        out[2] = color.z;
    } else if (probe == SceneSupplyDBufferNormalProbe) {
        const rocks::Vec4d normal = lookup(DBufferProbeIndexNormal);
        out[0] = normal.x * SceneSupplyDBufferNormalScale + SceneSupplyDBufferNormalBias;
        out[1] = normal.y * SceneSupplyDBufferNormalScale + SceneSupplyDBufferNormalBias;
        out[2] = normal.z * SceneSupplyDBufferNormalScale + SceneSupplyDBufferNormalBias;
    } else if (probe == SceneSupplyDBufferSurfaceProbe) {
        const rocks::Vec4d surface = lookup(DBufferProbeIndexSurface);
        out[0] = surface.x;
        out[1] = surface.y;
        out[2] = surface.z;
    } else {
        out[0] = lookup(DBufferProbeIndexColor).w;
        out[1] = lookup(DBufferProbeIndexNormal).w;
        out[2] = lookup(DBufferProbeIndexSurface).w;
    }
}

bool DBufferProbeWithin(double actual, double expected) noexcept {
    return rocks::math::Abs(actual - expected) <=
           DBufferProbeAbsoluteTolerance +
               DBufferProbeRelativeTolerance * rocks::math::Abs(expected);
}

bool DBufferProbeSame(const double (&actual)[3], const double (&expected)[3]) noexcept {
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (!DBufferProbeWithin(actual[channel], expected[channel])) {
            return false;
        }
    }

    return true;
}

// 픽셀이 읽는 texel이다(기본 좌표 probe는 픽셀 자신, Alpha probe는 viewport uv).
rocks::IntVec2 DBufferProbeReadTexel(const SceneSupplyViewReadback& view, rocks::uint8 probe,
                                     rocks::int32 x, rocks::int32 y) noexcept {
    return probe == SceneSupplyDBufferAlphaProbe ? DBufferProbeViewportTexel(view, x, y, true)
                                                 : rocks::IntVec2(x, y);
}

// 틀린 판의 값(preExposure 전)이다. 판이 이 probe·view에 해당하지 않으면 거짓이다.
bool DBufferProbeWrong(DBufferProbeAlternative alternative, rocks::uint8 probe,
                       const SceneSupplyViewReadback& view, rocks::int32 x, rocks::int32 y,
                       double (&out)[3]) noexcept {
    const rocks::IntVec2 texel = DBufferProbeReadTexel(view, probe, x, y);
    const auto at = [&](rocks::int32 dx, rocks::int32 dy) noexcept {
        DBufferProbeValues(probe,
                           DBufferProbeSampleAt(view, rocks::IntVec2(texel.x + dx, texel.y + dy)),
                           true, out);
        return true;
    };
    switch (alternative) {
    case DBufferWrongFlipY: {
        const rocks::int32 flipped =
            view.viewRectMin.y + (view.renderSize.y - 1 - (y - view.viewRectMin.y));
        DBufferProbeValues(
            probe, DBufferProbeSampleAt(view, DBufferProbeReadTexel(view, probe, x, flipped)), true,
            out);
        return true;
    }
    case DBufferWrongXMinus:
        return at(-1, 0);
    case DBufferWrongXPlus:
        return at(1, 0);
    case DBufferWrongYMinus:
        return at(0, -1);
    case DBufferWrongYPlus:
        return at(0, 1);
    case DBufferWrongColorNotDecoded: {
        if (probe != SceneSupplyDBufferColorProbe || view.dbufferA.IsEmpty()) {
            return false;
        }

        // A rgb byte를 sRGB 해독 없이 ÷ 255로 읽는다.
        const rocks::int32 cx = rocks::math::Clamp(texel.x, 0, view.bufferSize.x - 1);
        const rocks::int32 cy = rocks::math::Clamp(texel.y, 0, view.bufferSize.y - 1);
        const rocks::usize base = DBufferProbeTexel(view, cx, cy) * 4;
        rocks::render::SceneDBufferSample sample = DBufferProbeSampleAt(view, texel);
        sample.a = rocks::Vec4d(view.dbufferA[base] / DBufferProbeByteScale,
                                view.dbufferA[base + 1] / DBufferProbeByteScale,
                                view.dbufferA[base + 2] / DBufferProbeByteScale, sample.a.w);
        DBufferProbeValues(probe, sample, true, out);
        return true;
    }
    case DBufferWrongSwapAB: {
        rocks::render::SceneDBufferSample sample = DBufferProbeSampleAt(view, texel);
        const rocks::Vec4d a = sample.a;
        sample.a = sample.b;
        sample.b = a;
        DBufferProbeValues(probe, sample, true, out);
        return true;
    }
    case DBufferWrongViewRectMin:
        if (probe != SceneSupplyDBufferAlphaProbe ||
            (view.viewRectMin.x == 0 && view.viewRectMin.y == 0)) {
            return false;
        }

        DBufferProbeValues(probe,
                           DBufferProbeSampleAt(view, DBufferProbeViewportTexel(view, x, y, false)),
                           true, out);
        return true;
    default:
        return false;
    }
}

// view 하나다.
void CheckSceneSupplyDBufferView(const char* label, rocks::uint32 samples, rocks::uint32 index,
                                 const SceneSupplyViewReadback& view, DBufferProbeTotals& totals,
                                 SceneSupplyCheck check) noexcept {
    const char* name = index == SceneSupplyDBufferForwardView    ? "dbuffer forward"
                       : index == SceneSupplyDBufferDeferredView ? "dbuffer deferred"
                                                                 : "dbuffer offset forward";
    const bool deferred = index == SceneSupplyDBufferDeferredView;
    const rocks::usize pixels =
        static_cast<rocks::usize>(view.bufferSize.x) * static_cast<rocks::usize>(view.bufferSize.y);
    const bool dbufferSized =
        deferred ? view.dbufferA.IsEmpty() && view.dbufferB.IsEmpty() && view.dbufferC.IsEmpty()
                 : view.dbufferA.Size() == pixels * 4 && view.dbufferB.Size() == pixels * 4 &&
                       view.dbufferC.Size() == pixels * 4;
    const bool sized = view.present && view.result.Size() == pixels * 4 * sizeof(rocks::uint16) &&
                       view.dbufferProbes.Size() == pixels && dbufferSized;
    check(sized, "the DBuffer probe view reads back its color, DBuffer and probe marks");
    if (!sized) {
        printf("    %s scene supply %ux %s view: no readback\n", label, samples, name);
        return;
    }

    rocks::uint32 checked[SceneSupplyDBufferProbeCount] = {};
    rocks::uint32 failed[SceneSupplyDBufferProbeCount] = {};
    rocks::uint32 ambiguous = 0;
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize texel = DBufferProbeTexel(view, x, y);
            const rocks::uint8 probe = view.dbufferProbes[texel];
            if (probe == SceneSupplyNoPlane) {
                continue;
            }

            if (probe >= SceneSupplyDBufferProbeCount || !DBufferProbeInside(view, x, y)) {
                ++ambiguous;
                continue;
            }

            const rocks::IntVec2 read = DBufferProbeReadTexel(view, probe, x, y);
            const rocks::render::SceneDBufferSample sample = DBufferProbeSampleAt(view, read);
            double values[3] = {};
            DBufferProbeValues(probe, sample, !deferred, values);
            const double expected[3] = {values[0] * view.preExposure, values[1] * view.preExposure,
                                        values[2] * view.preExposure};
            const rocks::LinearColor actual = MsaaSceneColor(view.result, texel);
            const double actualRgb[3] = {actual.r, actual.g, actual.b};
            ++checked[probe];
            if (!DBufferProbeSame(actualRgb, expected)) {
                if (failed[probe] < DBufferProbeMaxPrinted) {
                    printf("    %s scene supply %ux %s %s (%d, %d): (%.4f, %.4f, %.4f), expected "
                           "(%.4f, %.4f, %.4f), A (%.3f, %.3f, %.3f, %.3f), B (%.3f, %.3f, %.3f, "
                           "%.3f), C (%.3f, %.3f, %.3f, %.3f)\n",
                           label, samples, name, DBufferProbeNames[probe], x, y, actualRgb[0],
                           actualRgb[1], actualRgb[2], expected[0], expected[1], expected[2],
                           sample.a.x, sample.a.y, sample.a.z, sample.a.w, sample.b.x, sample.b.y,
                           sample.b.z, sample.b.w, sample.c.x, sample.c.y, sample.c.z, sample.c.w);
                }

                ++failed[probe];
            }

            if (deferred) {
                ++totals.deferred[probe];
                continue;
            }

            // 덮인 픽셀(조회 값이 clear 조회와 다르다)과 clear 픽셀이다.
            double clearValues[3] = {};
            DBufferProbeValues(probe, rocks::render::SceneDBufferSample{}, true, clearValues);
            const bool covered = !DBufferProbeSame(values, clearValues);
            totals.covered[probe] += covered ? 1u : 0u;
            totals.clear[probe] += covered ? 0u : 1u;
            for (rocks::uint32 alternative = 0; alternative < DBufferProbeAlternativeCount;
                 ++alternative) {
                double wrong[3] = {};
                if (!DBufferProbeWrong(static_cast<DBufferProbeAlternative>(alternative), probe,
                                       view, x, y, wrong)) {
                    continue;
                }

                const double wrongScaled[3] = {wrong[0] * view.preExposure,
                                               wrong[1] * view.preExposure,
                                               wrong[2] * view.preExposure};
                totals.alternatives[alternative] +=
                    DBufferProbeSame(wrongScaled, expected) ? 0u : 1u;
            }
        }
    }

    printf(
        "    %s scene supply %ux %s: color %u (%u off), normal %u (%u off), surface %u (%u off), "
        "alpha %u (%u off), %u ambiguous\n",
        label, samples, name, checked[SceneSupplyDBufferColorProbe],
        failed[SceneSupplyDBufferColorProbe], checked[SceneSupplyDBufferNormalProbe],
        failed[SceneSupplyDBufferNormalProbe], checked[SceneSupplyDBufferSurfaceProbe],
        failed[SceneSupplyDBufferSurfaceProbe], checked[SceneSupplyDBufferAlphaProbe],
        failed[SceneSupplyDBufferAlphaProbe], ambiguous);
    bool allSame = true;
    bool allCovered = true;
    for (rocks::uint8 probe = SceneSupplyDBufferColorProbe; probe < SceneSupplyDBufferProbeCount;
         ++probe) {
        allSame = allSame && failed[probe] == 0;
        allCovered = allCovered && checked[probe] >= DBufferProbeMinimumPixels;
    }

    check(allSame, deferred ? "Deferred DBuffer lookups read (0, 0, 0, 1)"
                            : "Forward+ DBuffer lookups match the decoded DBuffer readback");
    check(allCovered, "every DBuffer probe covers at least 64 checked pixels in each view");
}

} // namespace

void CheckSceneSupplyDBufferViews(const char* label, const SceneSupplyReadback& run,
                                  SceneSupplyCheck check) noexcept {
    printf("    %s scene supply %ux: %u Deferred DBuffer lookup warnings (log captured %s)\n",
           label, run.requestedSamples, run.deferredDBufferWarnings,
           run.warningsCaptured ? "yes" : "no");
    check(run.warningsCaptured && run.deferredDBufferWarnings == 1,
          "a Deferred view drawing DBuffer lookups warns exactly once");
    DBufferProbeTotals totals;
    const rocks::uint32 views[] = {SceneSupplyDBufferForwardView, SceneSupplyDBufferDeferredView,
                                   SceneSupplyDBufferOffsetForwardView};
    for (const rocks::uint32 index : views) {
        CheckSceneSupplyDBufferView(label, run.requestedSamples, index, run.views[index], totals,
                                    check);
    }

    bool coveredAndClear = true;
    for (rocks::uint8 probe = SceneSupplyDBufferColorProbe; probe < SceneSupplyDBufferProbeCount;
         ++probe) {
        printf("    %s scene supply %ux DBuffer %s probe: %u covered, %u clear, %u deferred\n",
               label, run.requestedSamples, DBufferProbeNames[probe], totals.covered[probe],
               totals.clear[probe], totals.deferred[probe]);
        coveredAndClear = coveredAndClear && totals.covered[probe] >= DBufferProbeMinimumPixels &&
                          totals.clear[probe] >= DBufferProbeMinimumPixels;
    }

    check(coveredAndClear,
          "every DBuffer probe covers at least 64 decal and 64 clear pixels in the Forward+ views");
    bool alternativesSeen = true;
    for (rocks::uint32 alternative = 0; alternative < DBufferProbeAlternativeCount; ++alternative) {
        printf("    %s scene supply %ux wrong DBuffer lookup %s: %u pixels differ\n", label,
               run.requestedSamples, DBufferProbeAlternativeNames[alternative],
               totals.alternatives[alternative]);
        alternativesSeen =
            alternativesSeen && totals.alternatives[alternative] >= DBufferProbeMinimumPixels;
    }

    check(alternativesSeen, "every wrong DBuffer lookup changes at least 64 checked pixels");
    // MSAA 실행은 Forward+ DBuffer view도 장치 표본 수를 받는다(DBuffer는 1표본, 조회는 픽셀
    // texel).
    if (run.requestedSamples > 1) {
        const SceneSupplyViewReadback& forward = run.views[SceneSupplyDBufferForwardView];
        const SceneSupplyViewReadback& offset = run.views[SceneSupplyDBufferOffsetForwardView];
        printf("    %s scene supply %ux: DBuffer forward views take %u and %u samples, deferred "
               "%u\n",
               label, run.requestedSamples, forward.sampleCount, offset.sampleCount,
               run.views[SceneSupplyDBufferDeferredView].sampleCount);
        check(forward.sampleCount == run.deviceSamples && offset.sampleCount == run.deviceSamples &&
                  run.views[SceneSupplyDBufferDeferredView].sampleCount == 1,
              "the DBuffer probe views take the device sample count (Deferred single sampled)");
    }
}

} // namespace sandbox
