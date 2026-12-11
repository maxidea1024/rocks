#include "MaterialSceneSupply.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RenderView.h>
#include <Renderer/SceneSupply.h>
#include <stdio.h>

#include "MaterialSceneMsaa.h"
#include "MaterialSceneSupplyGBuffer.h"

namespace sandbox {

namespace {

// 색 복사 byte 허용이다(UNORM 반올림과 half 저장 차이 — 28.7절).
constexpr rocks::int32 SupplyCopyByteTolerance = 1;
constexpr double SupplyByteScale = 255.0;
// 투명 결과 허용이다: 4/255 + 기대 값의 3%(bilinear 가중 정밀도·half 저장 — 28.7절).
constexpr double SupplyResultAbsoluteTolerance = 4.0 / 255.0;
constexpr double SupplyResultRelativeTolerance = 0.03;
// probe 결과 허용이다: 0.003 + 0.5%(Unlit·opacity 1 — 블렌드가 정확하고 깊이는 point 표본, half
// 저장만 남는다 — 28.7절 개정 226).
constexpr double SupplyProbeAbsoluteTolerance = 0.003;
constexpr double SupplyProbeRelativeTolerance = 0.005;
// bilinear 네 texel의 부호화 값 퍼짐이 이보다 크면 경계로 보고 대조하지 않는다.
constexpr double SupplyBilinearSpreadLimit = 0.25;
// DepthFade opacity가 이 범위 밖(0·1에 붙음)이면 비공허 수에 넣지 않는다.
constexpr double SupplyFadeOpenLow = 0.02;
constexpr double SupplyFadeOpenHigh = 0.98;
// DepthFade 하한(UE UE_DELTA — LowerScene DepthFadeMinimumDistance와 같다)이다.
constexpr double SupplyFadeMinimumDistance = 0.00001;
// 불투명 면과 투명 plane의 깊이 차가 이보다 작으면 가림이 모호하다(cm — 래스터 깊이 정밀도).
constexpr double SupplyOcclusionMargin = 0.5;
// viewport uv point 표본의 texel 안 위치가 이 범위 밖이면 경계 모호다.
constexpr double SupplyPointFractionLow = 0.1;
constexpr double SupplyPointFractionHigh = 0.9;
// 비공허 최소 픽셀 수다(28.7절).
constexpr rocks::uint32 SupplyMinimumPixels = 64;
// 어긋난 픽셀 가운데 출력하는 수다(진단 — 나머지는 수만 센다).
constexpr rocks::uint32 SupplyMaxPrinted = 4;
// view 가장자리에서 빼는 픽셀 수다.
constexpr rocks::int32 SupplyViewEdge = 1;
// SceneTextureLookup id다(UE ESceneTextureId — MaterialSchema SceneTextureId).
constexpr rocks::uint32 SupplySceneDepthId = 1;
constexpr rocks::uint32 SupplyAmbientOcclusionId = 24;
constexpr rocks::uint32 SupplySeparateTranslucencyId = 9;
constexpr rocks::uint32 SupplyCustomDepthId = 13;
// custom depth가 없을 때의 device Z다(UE DepthDummy — Shared/SceneSupplyLayout.h와 같다).
constexpr float SupplyCustomDepthDummyDeviceZ = 0.0f;

// 틀린 조회 판이다(28.7절 개정 226). 판마다 결과를 허용 오차보다 크게 바꾼 픽셀을 센다.
enum SupplyAlternative : rocks::uint32 {
    FadeTexelXPlus,
    FadeTexelXMinus,
    FadeTexelYPlus,
    FadeTexelYMinus,
    FadeFlipY,
    FadeNoViewOrigin,
    FadeNoPreExposure,
    TintFlipOffsetY,
    TintFlipOffsetX,
    TintNoPreExposure,
    ProbeTexelXPlus,
    ProbeTexelXMinus,
    ProbeTexelYPlus,
    ProbeTexelYMinus,
    ProbeFlipY,
    ProbePairFlipY,
    ProbePairNoViewOrigin,
    ProbePairNoClamp,
    VertexProbeFlipY,
    SupplyAlternativeCount
};

constexpr const char* SupplyAlternativeNames[SupplyAlternativeCount] = {
    "depth fade x+1",
    "depth fade x-1",
    "depth fade y+1",
    "depth fade y-1",
    "depth fade y flip",
    "depth fade no view origin",
    "depth fade no pre-exposure",
    "scene color offset -y",
    "scene color offset -x",
    "scene color no pre-exposure",
    "probe x+1",
    "probe x-1",
    "probe y+1",
    "probe y-1",
    "probe y flip",
    "probe pair y flip",
    "probe pair no view origin",
    "probe pair no clamp",
    "vertex probe screen uv y flip"};

struct SupplyTotals {
    rocks::uint32 alternatives[SupplyAlternativeCount] = {};
    rocks::uint32 fadeOpen = 0;
    rocks::uint32 tintOffsetMatters = 0;
    rocks::uint32 tintNonZero = 0;
    rocks::uint32 probePixels = 0;
    rocks::uint32 vertexProbePixels = 0;
};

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

// 버퍼 texel의 view 깊이(cm)다. 버퍼 밖 좌표는 가장자리로 자른다(틀린 조회 판이 버퍼 밖을 가리킬
// 때).
double SupplySceneDepth(const SceneSupplyViewReadback& view, rocks::int32 x,
                        rocks::int32 y) noexcept {
    const rocks::int32 cx = rocks::math::Clamp(x, 0, view.bufferSize.x - 1);
    const rocks::int32 cy = rocks::math::Clamp(y, 0, view.bufferSize.y - 1);
    const rocks::Vec4 invDeviceZ(view.invDeviceZToWorldZ[0], view.invDeviceZToWorldZ[1],
                                 view.invDeviceZToWorldZ[2], view.invDeviceZToWorldZ[3]);
    return rocks::render::ConvertFromDeviceZ(MsaaSceneFloat(view.depth, SupplyTexel(view, cx, cy)),
                                             invDeviceZ);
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

bool SupplyProbeWithin(double actual, double expected) noexcept {
    return rocks::math::Abs(actual - expected) <=
           SupplyProbeAbsoluteTolerance + SupplyProbeRelativeTolerance * rocks::math::Abs(expected);
}

// 세 채널이 모두 허용 안인가다(probe면 probe 허용).
bool SupplySame(const double (&actual)[3], const double (&expected)[3], bool probe) noexcept {
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        const bool within = probe ? SupplyProbeWithin(actual[channel], expected[channel])
                                  : SupplyWithin(actual[channel], expected[channel]);
        if (!within) {
            return false;
        }
    }

    return true;
}

double SupplySaturate(double value) noexcept {
    return rocks::math::Clamp(value, 0.0, 1.0);
}

// view 안 y 뒤집기 texel 행이다.
rocks::int32 SupplyFlipY(const SceneSupplyViewReadback& view, rocks::int32 y) noexcept {
    return view.viewRectMin.y + (view.renderSize.y - 1 - (y - view.viewRectMin.y));
}

// viewport uv의 point 표본 texel이다(BufferUvFromViewportUv·SceneTextureUvFromViewportUv — 같은
// 식). withOrigin이 거짓이면 viewRectMin 누락 판, clamped가 거짓이면 BufferBilinearUVMinMax clamp
// 누락 판이다. 경계 모호(texel 안 위치가 가장자리)면 ambiguous다.
rocks::IntVec2 SupplyViewportTexel(const SceneSupplyViewReadback& view, rocks::Vec2d viewportUv,
                                   bool withOrigin, bool clamped, bool& ambiguous) noexcept {
    rocks::render::SceneSupplyView supply = SupplyViewOf(view);
    if (!withOrigin) {
        supply.viewRectMin = rocks::Vec2d(0.0, 0.0);
    }

    const rocks::Vec2d unclamped = rocks::render::SceneViewportUvToBufferUv(viewportUv, supply);
    const rocks::Vec2d buffer =
        clamped ? rocks::render::SceneClampToBufferBilinear(unclamped, supply) : unclamped;
    const double px = buffer.x * view.bufferSize.x;
    const double py = buffer.y * view.bufferSize.y;
    const double fx = px - rocks::math::Floor(px);
    const double fy = py - rocks::math::Floor(py);
    ambiguous = fx < SupplyPointFractionLow || fx > SupplyPointFractionHigh ||
                fy < SupplyPointFractionLow || fy > SupplyPointFractionHigh;
    return rocks::render::ScenePointTexel(buffer, view.bufferSize);
}

// probe G 값(preExposure 전)이다: 세 점(A·B·C)의 SceneDepth 합의 창이다.
double SupplyProbePair(const SceneSupplyViewReadback& view, bool flipY, bool withOrigin,
                       bool clamped, bool& ambiguous) noexcept {
    const auto at = [&](const double (&uv)[2]) noexcept {
        bool edge = false;
        const rocks::IntVec2 texel = SupplyViewportTexel(
            view, rocks::Vec2d(uv[0], flipY ? 1.0 - uv[1] : uv[1]), withOrigin, clamped, edge);
        ambiguous = ambiguous || edge;
        rocks::render::SceneTextureLookupInputs inputs;
        inputs.sceneDepth = SupplySceneDepth(view, texel.x, texel.y);
        return rocks::render::SceneTextureLookupValue(SupplySceneDepthId, inputs).x;
    };
    ambiguous = false;
    const double pair = at(SceneSupplyProbeViewportA) + at(SceneSupplyProbeViewportB) +
                        at(SceneSupplyProbeViewportC);
    return SupplySaturate((pair - SceneSupplyProbePairLow) / SceneSupplyProbePairWidth);
}

// probe R 값(preExposure 전)이다: 깊이 texel의 SceneDepth × AO id 값이다(이 view들은 화면 AO를
// 끄므로 AO는 흰 1×1 값 1이다).
double SupplyProbeRed(const SceneSupplyViewReadback& view, rocks::int32 x, rocks::int32 y,
                      double customDepth) noexcept {
    rocks::render::SceneTextureLookupInputs inputs;
    inputs.sceneDepth = SupplySceneDepth(view, x, y);
    inputs.customDepth = customDepth;
    const double occlusion =
        rocks::render::SceneTextureLookupValue(SupplyAmbientOcclusionId, inputs).x;
    const double scene = rocks::render::SceneTextureLookupValue(SupplySceneDepthId, inputs).x;
    return SupplySaturate((scene * occlusion - SceneSupplyProbeDepthLow) /
                          SceneSupplyProbeDepthWidth);
}

// DepthFade 결과다(장면 깊이 sceneDepth, plane 픽셀 깊이 pixelDepth, emissive 배율 exposure).
void SupplyFadeColor(double sceneDepth, double pixelDepth, double exposure,
                     const rocks::LinearColor& before, double (&out)[3],
                     double* opacityOut = nullptr) noexcept {
    const double opacity =
        SupplySaturate((sceneDepth - pixelDepth) /
                       rocks::math::Max(SceneSupplyFadeDistance, SupplyFadeMinimumDistance));
    const double beforeRgb[3] = {before.r, before.g, before.b};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = SceneSupplyDepthFadeEmissive[channel] * exposure * opacity +
                       beforeRgb[channel] * (1.0 - opacity);
    }

    if (opacityOut != nullptr) {
        *opacityOut = opacity;
    }
}

// SceneColorTint 결과다. 표본이 view 사각형 밖이거나 bilinear 경계면 거짓이다.
bool SupplyTintColor(const SceneSupplyViewReadback& view, rocks::int32 x, rocks::int32 y,
                     const rocks::Vec2d& offset, double oneOverPreExposure,
                     double (&out)[3]) noexcept {
    const rocks::Vec2d uv = rocks::render::SceneScreenUvFromOffsetFraction(
        SupplyPixelClip(view, x, y), offset, SupplyViewOf(view));
    double spread = 0.0;
    bool outside = false;
    const rocks::Vec4d sampled = SupplyBilinearCopy(view, uv, spread, outside);
    if (outside || spread > SupplyBilinearSpreadLimit) {
        return false;
    }

    const rocks::Vec4d decoded = rocks::render::DecodeSceneColorCopy(sampled, oneOverPreExposure);
    const double decodedRgb[3] = {decoded.x, decoded.y, decoded.z};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = decodedRgb[channel] * SceneSupplyTint[channel] * view.preExposure;
    }

    return true;
}

// 틀린 판의 결과가 기대와 허용 오차보다 크게 다르면 센다.
void SupplyCountAlternative(SupplyTotals& totals, SupplyAlternative alternative,
                            const double (&wrong)[3], const double (&expected)[3],
                            bool probe) noexcept {
    if (!SupplySame(wrong, expected, probe)) {
        ++totals.alternatives[alternative];
    }
}

// view 하나다.
void CheckSceneSupplyView(const char* label, rocks::uint32 samples, rocks::uint32 index,
                          const SceneSupplyViewReadback& view, SupplyTotals& totals,
                          SceneSupplyCheck check) noexcept {
    const char* const names[SceneSupplyMainViewCount] = {"forward", "deferred", "offset forward",
                                                         "offset deferred", "away"};
    const char* name = names[index];
    const bool away = index == SceneSupplyAwayView;
    const bool offsetView =
        index == SceneSupplyOffsetForwardView || index == SceneSupplyOffsetDeferredView;
    const rocks::usize pixels =
        static_cast<rocks::usize>(view.bufferSize.x) * static_cast<rocks::usize>(view.bufferSize.y);
    const bool sized = view.present && view.baseline.Size() == pixels * 4 * sizeof(rocks::uint16) &&
                       view.result.Size() == pixels * 4 * sizeof(rocks::uint16) &&
                       (!view.copyWithPlanes || view.copy.Size() == pixels * 4) &&
                       view.depth.Size() == pixels * sizeof(float) &&
                       view.planes.Size() == pixels && view.pixelDepth.Size() == pixels &&
                       view.vertexProbeWeights.Size() == pixels * SceneSupplyVertexProbeCorners;
    check(sized, "the scene supply view reads back its colors, copy, depth and references");
    if (!sized) {
        printf("    %s scene supply %ux %s view: no readback\n", label, samples, name);
        return;
    }

    check(view.preExposure != 1.0f,
          "the scene supply view pre-exposure is not 1 (the decode divides by it)");
    check(!view.copyWithoutPlanes,
          "the scene supply view has no scene color copy before the scene reading planes");
    if (away) {
        // 정점 문맥 Scene만 있는 view는 색 복사가 없고 검정 복사를 묶는다(28.7절).
        check(!view.copyWithPlanes,
              "a view whose translucency reads the scene only in the vertex stage has no scene "
              "color copy");
    } else {
        check(view.copyWithPlanes,
              "the scene supply view copies the scene color when it draws a scene reading "
              "material");
    }

    const double oneOverPreExposure = 1.0 / view.preExposure;
    const rocks::Vec4 invDeviceZ(view.invDeviceZToWorldZ[0], view.invDeviceZToWorldZ[1],
                                 view.invDeviceZToWorldZ[2], view.invDeviceZToWorldZ[3]);
    const double customDepth =
        rocks::render::ConvertFromDeviceZ(SupplyCustomDepthDummyDeviceZ, invDeviceZ);

    // 색 복사(view 사각형 안 모든 픽셀): 판 없는 프레임 장면 색의 부호화와 byte ±1이다.
    if (view.copyWithPlanes) {
        rocks::uint32 copyChecked = 0;
        rocks::uint32 copyFailed = 0;
        rocks::uint32 copyNonZero = 0;
        for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
            for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x;
                 ++x) {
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
                    same = same &&
                           rocks::math::Abs(byte - static_cast<rocks::int32>(stored[channel])) <=
                               SupplyCopyByteTolerance;
                }

                ++copyChecked;
                copyNonZero += stored[0] != 0 || stored[1] != 0 || stored[2] != 0 ? 1u : 0u;
                if (!same) {
                    if (copyFailed < SupplyMaxPrinted) {
                        printf("    %s scene supply %ux %s copy (%d, %d): stored (%u, %u, %u, "
                               "%u), scene (%.4f, %.4f, %.4f, %.4f) encodes (%.4f, %.4f, %.4f, "
                               "%.4f)\n",
                               label, samples, name, x, y, stored[0], stored[1], stored[2],
                               stored[3], scene.r, scene.g, scene.b, scene.a,
                               expected[0] * SupplyByteScale, expected[1] * SupplyByteScale,
                               expected[2] * SupplyByteScale, expected[3] * SupplyByteScale);
                    }

                    ++copyFailed;
                }
            }
        }

        printf("    %s scene supply %ux %s copy: %u pixels, %u differ, %u non-zero\n", label,
               samples, name, copyChecked, copyFailed, copyNonZero);
        check(copyFailed == 0,
              "the scene color copy is the encoded scene color before translucency (byte +-1)");
        check(copyNonZero >= SupplyMinimumPixels, "the scene color copy is not empty");
    }

    // probe G는 view마다 하나다(viewport uv 세 point 표본).
    bool pairAmbiguous = false;
    const double pair = SupplyProbePair(view, false, true, true, pairAmbiguous);
    bool flipAmbiguous = false;
    const double pairFlipped = SupplyProbePair(view, true, true, true, flipAmbiguous);
    bool originAmbiguous = false;
    const double pairNoOrigin = SupplyProbePair(view, false, false, true, originAmbiguous);
    bool clampAmbiguous = false;
    const double pairNoClamp = SupplyProbePair(view, false, true, false, clampAmbiguous);
    check(!pairAmbiguous, "the probe viewport uv points sample texel centers");
    rocks::render::SceneTextureLookupInputs farInputs;
    farInputs.customDepth = customDepth;
    const double probeBlue =
        SupplySaturate(rocks::render::SceneTextureLookupValue(SupplyCustomDepthId, farInputs).x *
                       SceneSupplyProbeCustomDepthScale) *
            SceneSupplyProbeCustomDepthWeight +
        view.renderSize.x * SceneSupplyProbeSizeScale;
    const double probeOpacity =
        rocks::render::SceneTextureLookupValue(SupplySeparateTranslucencyId, farInputs).x;
    check(probeOpacity == 1.0, "the probe opacity (SeparateTranslucency) is 1");

    // 정점 probe 정점 값이다: 정점마다 그 화면 정렬 uv texel의 깊이 창(기운 벽이라 정점마다
    // 다르다 — 28.7.1절 RS5f2a)이고, 픽셀 값은 삼각형 무게중심 보간이다. flipped는 정점 단계 화면
    // 정렬 uv의 y 뒤집기 판이다.
    double vertexValues[SceneSupplyVertexProbeCorners] = {};
    double vertexFlipped[SceneSupplyVertexProbeCorners] = {};
    if (view.vertexProbeProjected) {
        for (rocks::uint32 corner = 0; corner < SceneSupplyVertexProbeCorners; ++corner) {
            const rocks::IntVec2 texel = view.vertexProbeTexels[corner];
            const auto value = [&](double depth) noexcept {
                return SupplySaturate((depth - SceneSupplyVertexProbeDepthLow) /
                                      SceneSupplyVertexProbeDepthWidth) *
                       view.preExposure;
            };
            const double depth = SupplySceneDepth(view, texel.x, texel.y);
            vertexValues[corner] = value(depth);
            vertexFlipped[corner] =
                value(SupplySceneDepth(view, texel.x, SupplyFlipY(view, texel.y)));
            printf("    %s scene supply %ux %s vertex probe corner %u: texel (%d, %d), depth "
                   "%.3f cm, value %.4f\n",
                   label, samples, name, corner, texel.x, texel.y, depth, vertexValues[corner]);
        }
    }

    check(view.vertexProbeProjected == away,
          "only the away view sees the vertex probe in front of its camera");

    rocks::uint32 checked[5] = {};
    rocks::uint32 failed[5] = {};
    rocks::uint32 ambiguous = 0;
    rocks::uint32 occluded = 0;
    double fadeLow = 1e300;
    double fadeHigh = -1e300;
    const char* const planeNames[5] = {"", "depth fade", "scene color", "probe", "vertex probe"};
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize texel = SupplyTexel(view, x, y);
            const rocks::uint8 plane = view.planes[texel];
            if (plane == SceneSupplyNoPlane) {
                continue;
            }

            // GBuffer probe(옆 view만 본다)는 MaterialSceneSupplyGBuffer가 대조한다.
            if (plane == SceneSupplySilhouette || plane > SceneSupplyVertexProbePlane ||
                !InsideViewRect(view, x, y, SupplyViewEdge)) {
                ++ambiguous;
                continue;
            }

            const rocks::LinearColor actual = MsaaSceneColor(view.result, texel);
            const double actualRgb[3] = {actual.r, actual.g, actual.b};
            const rocks::LinearColor before = MsaaSceneColor(view.baseline, texel);
            const double sceneDepth = SupplySceneDepth(view, x, y);
            const double pixelDepth = view.pixelDepth[texel];
            double expected[3] = {};
            bool probe = false;
            if (rocks::math::Abs(sceneDepth - pixelDepth) < SupplyOcclusionMargin) {
                ++ambiguous;
                continue;
            }

            if (sceneDepth < pixelDepth) {
                // 불투명 면이 plane보다 앞이라 깊이 시험이 그리지 않는다(틀린 조회도 결과를 바꾸지
                // 못하므로 판을 세지 않는다).
                expected[0] = before.r;
                expected[1] = before.g;
                expected[2] = before.b;
                ++occluded;
            } else if (plane == SceneSupplyColorTintPlane) {
                const rocks::Vec2d offset(SceneSupplyOffsetFraction[0],
                                          SceneSupplyOffsetFraction[1]);
                if (!SupplyTintColor(view, x, y, offset, oneOverPreExposure, expected)) {
                    ++ambiguous;
                    continue;
                }

                // offset 없이 제 픽셀을 읽었을 때 값(offset이 결과를 바꿨는지 — 비공허)이다.
                const rocks::Vec4d own = rocks::render::DecodeSceneColorCopy(
                    SupplyCopyTexel(view, x, y), oneOverPreExposure);
                const double ownRgb[3] = {own.x, own.y, own.z};
                bool offsetMatters = false;
                bool nonZero = false;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    const double withoutOffset =
                        ownRgb[channel] * SceneSupplyTint[channel] * view.preExposure;
                    offsetMatters =
                        offsetMatters || !SupplyWithin(withoutOffset, expected[channel]);
                    nonZero = nonZero || expected[channel] > SupplyResultAbsoluteTolerance;
                }

                totals.tintOffsetMatters += offsetMatters ? 1u : 0u;
                totals.tintNonZero += nonZero ? 1u : 0u;
                double wrong[3] = {};
                if (SupplyTintColor(view, x, y, rocks::Vec2d(offset.x, -offset.y),
                                    oneOverPreExposure, wrong)) {
                    SupplyCountAlternative(totals, TintFlipOffsetY, wrong, expected, false);
                }

                if (SupplyTintColor(view, x, y, rocks::Vec2d(-offset.x, offset.y),
                                    oneOverPreExposure, wrong)) {
                    SupplyCountAlternative(totals, TintFlipOffsetX, wrong, expected, false);
                }

                if (SupplyTintColor(view, x, y, offset, 1.0, wrong)) {
                    SupplyCountAlternative(totals, TintNoPreExposure, wrong, expected, false);
                }
            } else if (plane == SceneSupplyDepthFadePlane) {
                double opacity = 0.0;
                SupplyFadeColor(sceneDepth, pixelDepth, view.preExposure, before, expected,
                                &opacity);
                totals.fadeOpen +=
                    opacity > SupplyFadeOpenLow && opacity < SupplyFadeOpenHigh ? 1u : 0u;
                fadeLow = rocks::math::Min(fadeLow, sceneDepth - pixelDepth);
                fadeHigh = rocks::math::Max(fadeHigh, sceneDepth - pixelDepth);
                const struct {
                    SupplyAlternative alternative;
                    rocks::int32 x;
                    rocks::int32 y;
                } texels[] = {{FadeTexelXPlus, x + 1, y},
                              {FadeTexelXMinus, x - 1, y},
                              {FadeTexelYPlus, x, y + 1},
                              {FadeTexelYMinus, x, y - 1},
                              {FadeFlipY, x, SupplyFlipY(view, y)}};
                double wrong[3] = {};
                for (const auto& shifted : texels) {
                    SupplyFadeColor(SupplySceneDepth(view, shifted.x, shifted.y), pixelDepth,
                                    view.preExposure, before, wrong);
                    SupplyCountAlternative(totals, shifted.alternative, wrong, expected, false);
                }

                if (offsetView) {
                    SupplyFadeColor(
                        SupplySceneDepth(view, x - view.viewRectMin.x, y - view.viewRectMin.y),
                        pixelDepth, view.preExposure, before, wrong);
                    SupplyCountAlternative(totals, FadeNoViewOrigin, wrong, expected, false);
                }

                SupplyFadeColor(sceneDepth, pixelDepth, 1.0, before, wrong);
                SupplyCountAlternative(totals, FadeNoPreExposure, wrong, expected, false);
            } else if (plane == SceneSupplyProbePlane) {
                probe = true;
                ++totals.probePixels;
                const double values[3] = {SupplyProbeRed(view, x, y, customDepth), pair, probeBlue};
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    expected[channel] = values[channel] * view.preExposure;
                }

                const struct {
                    SupplyAlternative alternative;
                    rocks::int32 x;
                    rocks::int32 y;
                } texels[] = {{ProbeTexelXPlus, x + 1, y},
                              {ProbeTexelXMinus, x - 1, y},
                              {ProbeTexelYPlus, x, y + 1},
                              {ProbeTexelYMinus, x, y - 1},
                              {ProbeFlipY, x, SupplyFlipY(view, y)}};
                for (const auto& shifted : texels) {
                    const double wrong[3] = {
                        SupplyProbeRed(view, shifted.x, shifted.y, customDepth) * view.preExposure,
                        expected[1], expected[2]};
                    SupplyCountAlternative(totals, shifted.alternative, wrong, expected, true);
                }

                const double flipped[3] = {expected[0], pairFlipped * view.preExposure,
                                           expected[2]};
                SupplyCountAlternative(totals, ProbePairFlipY, flipped, expected, true);
                if (offsetView) {
                    const double noOrigin[3] = {expected[0], pairNoOrigin * view.preExposure,
                                                expected[2]};
                    SupplyCountAlternative(totals, ProbePairNoViewOrigin, noOrigin, expected, true);
                    const double noClamp[3] = {expected[0], pairNoClamp * view.preExposure,
                                               expected[2]};
                    SupplyCountAlternative(totals, ProbePairNoClamp, noClamp, expected, true);
                }
            } else if (plane == SceneSupplyVertexProbePlane && view.vertexProbeProjected) {
                probe = true;
                ++totals.vertexProbePixels;
                const float* weights =
                    view.vertexProbeWeights.Data() + texel * SceneSupplyVertexProbeCorners;
                double value = 0.0;
                double flipped = 0.0;
                for (rocks::uint32 corner = 0; corner < SceneSupplyVertexProbeCorners; ++corner) {
                    value += weights[corner] * vertexValues[corner];
                    flipped += weights[corner] * vertexFlipped[corner];
                }

                expected[0] = value;
                expected[1] = value;
                expected[2] = value;
                const double wrong[3] = {flipped, flipped, flipped};
                SupplyCountAlternative(totals, VertexProbeFlipY, wrong, expected, true);
            } else {
                ++ambiguous;
                continue;
            }

            ++checked[plane];
            if (SupplySame(actualRgb, expected, probe)) {
                continue;
            }

            if (failed[plane] < SupplyMaxPrinted) {
                printf("    %s scene supply %ux %s %s (%d, %d): (%.4f, %.4f, %.4f), expected "
                       "(%.4f, %.4f, %.4f), scene depth %.3f, plane depth %.3f\n",
                       label, samples, name, planeNames[plane], x, y, actualRgb[0], actualRgb[1],
                       actualRgb[2], expected[0], expected[1], expected[2], sceneDepth, pixelDepth);
            }

            ++failed[plane];
        }
    }

    printf("    %s scene supply %ux %s: scene color %u (%u differ), depth fade %u (%u differ, "
           "depth difference %.2f..%.2f cm), probe %u (%u differ, pair %.4f), vertex probe %u "
           "(%u differ), %u occluded, %u ambiguous\n",
           label, samples, name, checked[SceneSupplyColorTintPlane],
           failed[SceneSupplyColorTintPlane], checked[SceneSupplyDepthFadePlane],
           failed[SceneSupplyDepthFadePlane],
           checked[SceneSupplyDepthFadePlane] > 0 ? fadeLow : 0.0,
           checked[SceneSupplyDepthFadePlane] > 0 ? fadeHigh : 0.0, checked[SceneSupplyProbePlane],
           failed[SceneSupplyProbePlane], pair, checked[SceneSupplyVertexProbePlane],
           failed[SceneSupplyVertexProbePlane], occluded, ambiguous);
    check(failed[SceneSupplyColorTintPlane] == 0,
          "the SceneColor material reads the decoded copy at the offset fraction uv");
    check(failed[SceneSupplyDepthFadePlane] == 0,
          "the DepthFade material fades by the scene depth minus the pixel depth");
    check(failed[SceneSupplyProbePlane] == 0,
          "the probe material reads SceneTexture ids, view size and viewport uv scene depth");
    check(failed[SceneSupplyVertexProbePlane] == 0,
          "the vertex probe reads the scene depth in the vertex stage");
    if (away) {
        check(checked[SceneSupplyVertexProbePlane] >= SupplyMinimumPixels,
              "the vertex probe covers pixels in the away view");
    } else {
        check(checked[SceneSupplyColorTintPlane] >= SupplyMinimumPixels &&
                  checked[SceneSupplyDepthFadePlane] >= SupplyMinimumPixels &&
                  checked[SceneSupplyProbePlane] >= SupplyMinimumPixels,
              "the scene supply view covers the scene color, depth fade and probe planes");
    }
}

} // namespace

void CheckSceneSupplyScene(const char* label, const SceneSupplyReadback& run,
                           SceneSupplyCheck check) noexcept {
    SupplyTotals totals;
    for (rocks::uint32 index = 0; index < SceneSupplyMainViewCount; ++index) {
        CheckSceneSupplyView(label, run.requestedSamples, index, run.views[index], totals, check);
    }

    CheckSceneSupplyGBufferViews(label, run, check);

    // 비공허(대조 view 합)다.
    printf("    %s scene supply %ux: depth fade %u open, scene color %u offset matters (%u "
           "non-zero), probe %u, vertex probe %u\n",
           label, run.requestedSamples, totals.fadeOpen, totals.tintOffsetMatters,
           totals.tintNonZero, totals.probePixels, totals.vertexProbePixels);
    check(totals.fadeOpen >= SupplyMinimumPixels,
          "the DepthFade plane covers pixels with a partial fade");
    check(totals.tintOffsetMatters >= SupplyMinimumPixels &&
              totals.tintNonZero >= SupplyMinimumPixels,
          "the SceneColor plane covers pixels whose offset read changes the result");
    bool alternativesSeen = true;
    for (rocks::uint32 alternative = 0; alternative < SupplyAlternativeCount; ++alternative) {
        printf("    %s scene supply %ux wrong lookup %s: %u pixels differ\n", label,
               run.requestedSamples, SupplyAlternativeNames[alternative],
               totals.alternatives[alternative]);
        alternativesSeen =
            alternativesSeen && totals.alternatives[alternative] >= SupplyMinimumPixels;
    }

    check(alternativesSeen, "every wrong scene lookup changes at least 64 checked pixels");

    // MSAA 실행은 Forward+ view가 표본 수를 받아야 복사 PS MSAA 판을 덮는다(장치가 낮추면 사유를
    // 출력한다 — RunMsaaScene과 같다). Deferred view는 1표본이다.
    if (run.requestedSamples > 1) {
        const rocks::uint32 forwardViews[] = {SceneSupplyForwardView, SceneSupplyOffsetForwardView,
                                              SceneSupplyAwayView, SceneSupplySideForwardView};
        const rocks::uint32 deferredViews[] = {SceneSupplyDeferredView,
                                               SceneSupplyOffsetDeferredView,
                                               SceneSupplySideDeferredView,
                                               SceneSupplySideOffsetDeferredView};
        bool forwardTake = true;
        for (const rocks::uint32 index : forwardViews) {
            forwardTake = forwardTake && run.views[index].sampleCount == run.deviceSamples;
        }

        bool deferredSingle = true;
        for (const rocks::uint32 index : deferredViews) {
            deferredSingle = deferredSingle && run.views[index].sampleCount == 1;
        }

        printf("    %s scene supply %ux: device takes %u, forward views take %u, %u, %u and %u "
               "samples, deferred %u, %u, %u and %u\n",
               label, run.requestedSamples, run.deviceSamples,
               run.views[SceneSupplyForwardView].sampleCount,
               run.views[SceneSupplyOffsetForwardView].sampleCount,
               run.views[SceneSupplyAwayView].sampleCount,
               run.views[SceneSupplySideForwardView].sampleCount,
               run.views[SceneSupplyDeferredView].sampleCount,
               run.views[SceneSupplyOffsetDeferredView].sampleCount,
               run.views[SceneSupplySideDeferredView].sampleCount,
               run.views[SceneSupplySideOffsetDeferredView].sampleCount);
        check(forwardTake, "the scene supply forward views take the device sample count");
        check(deferredSingle, "the scene supply deferred views are single sampled");
    }
}

} // namespace sandbox
