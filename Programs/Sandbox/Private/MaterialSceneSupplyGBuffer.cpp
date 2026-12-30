#include "MaterialSceneSupplyGBuffer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RenderView.h>
#include <Renderer/SceneSupply.h>
#include <stdio.h>

#include "MaterialSceneMsaa.h"

namespace sandbox {

namespace {

// probe 결과 허용이다: 0.003 + 0.5%(Unlit·opacity 1 — 블렌드가 정확하고 표본은 point, half 저장만
// 남는다 — 28.7.1절).
constexpr double GBufferProbeAbsoluteTolerance = 0.003;
constexpr double GBufferProbeRelativeTolerance = 0.005;
// 비공허 최소 픽셀 수다(28.7.1절).
constexpr rocks::uint32 GBufferProbeMinimumPixels = 64;
// 어긋난 픽셀 가운데 출력하는 수다.
constexpr rocks::uint32 GBufferProbeMaxPrinted = 4;
// view 가장자리에서 빼는 픽셀 수다.
constexpr rocks::int32 GBufferProbeViewEdge = 1;
// 불투명 면과 probe 깊이 차가 이보다 작으면 가림이 모호하다(cm).
constexpr double GBufferProbeOcclusionMargin = 0.5;
// 이보다 먼 장면 깊이(cm)는 배경(불투명 면 없음 — GBuffer clear 0)이다.
constexpr double GBufferProbeBackgroundDepth = 1.0e5;
// AO가 이보다 작으면 가린 픽셀로 센다(28.7.1절 Misc 조건).
constexpr double GBufferProbeOccludedBelow = 0.99;
// Derived 조건의 metallic 범위다(28.7.1절).
constexpr double GBufferProbeMetallicLow = 0.1;
constexpr double GBufferProbeMetallicHigh = 0.9;
// ShadingModelID 배율 판이 쓰는 틀린 배율이다(B.a를 4 bit UNORM으로 읽음 — 올바른 해독은 × 255).
constexpr double GBufferProbeWrongShadingModelScale = 15.0;
// 화면 AO byte 배율이다(RGBA8Unorm).
constexpr double GBufferProbeByteScale = 255.0;

constexpr rocks::uint32 GBufferProbeId(rocks::material::SceneTextureId id) noexcept {
    return static_cast<rocks::uint32>(id);
}

constexpr rocks::uint32 GBufferProbeModel(rocks::ShadingModel model) noexcept {
    return static_cast<rocks::uint32>(model);
}

// 틀린 해독 판이다(28.7.1절 개정 228).
enum GBufferProbeAlternative : rocks::uint32 {
    GBufferWrongNormalized,
    GBufferWrongDiffuseIgnoresMetallic,
    GBufferWrongF0Unscaled,
    GBufferWrongSubsurfaceUnsquared,
    GBufferWrongSwapAB,
    GBufferWrongFlipY,
    GBufferWrongShadingModelScale,
    GBufferWrongWhiteOcclusion,
    GBufferProbeAlternativeCount
};

constexpr const char* GBufferProbeAlternativeNames[GBufferProbeAlternativeCount] = {
    "normalized world normal", "diffuse ignores metallic", "F0 without 0.08",
    "subsurface not squared",  "GBuffer A and B swapped",  "y flip",
    "shading model id scale",  "white ambient occlusion"};

constexpr const char* GBufferProbePlaneNames[SceneSupplyPlaneMarkCount] = {
    "", "", "", "", "", "normal", "surface", "color", "misc", "derived", "custom"};

struct GBufferProbeTotals {
    rocks::uint32 alternatives[GBufferProbeAlternativeCount] = {};
    rocks::uint32 normalUnlitOpaque = 0;
    rocks::uint32 derivedPartialMetallic = 0;
    rocks::uint32 customSubsurface = 0;
    rocks::uint32 customClearCoat = 0;
    rocks::uint32 miscMaterialOccluded = 0;
};

rocks::usize GBufferProbeTexel(const SceneSupplyViewReadback& view, rocks::int32 x,
                               rocks::int32 y) noexcept {
    return static_cast<rocks::usize>(y) * view.bufferSize.x + x;
}

bool GBufferProbeInside(const SceneSupplyViewReadback& view, rocks::int32 x, rocks::int32 y,
                        rocks::int32 margin) noexcept {
    return x >= view.viewRectMin.x + margin && y >= view.viewRectMin.y + margin &&
           x < view.viewRectMin.x + view.renderSize.x - margin &&
           y < view.viewRectMin.y + view.renderSize.y - margin;
}

// 픽셀 texel의 scene 조회 입력이다: GBuffer readback(Forward+ view는 비어 있어 0 — 검정 1×1),
// 화면 AO(AO를 끈 view는 1 — 흰 1×1), 장면 깊이다.
rocks::render::SceneTextureLookupInputs
GBufferProbeInputs(const SceneSupplyViewReadback& view, rocks::int32 x, rocks::int32 y) noexcept {
    rocks::render::SceneTextureLookupInputs inputs;
    const rocks::usize texel = GBufferProbeTexel(view, x, y);
    const rocks::Vec4 invDeviceZ(view.invDeviceZToWorldZ[0], view.invDeviceZToWorldZ[1],
                                 view.invDeviceZToWorldZ[2], view.invDeviceZToWorldZ[3]);
    inputs.sceneDepth =
        rocks::render::ConvertFromDeviceZ(MsaaSceneFloat(view.depth, texel), invDeviceZ);
    if (!view.ambientOcclusion.IsEmpty()) {
        inputs.ambientOcclusion = view.ambientOcclusion[texel * 4] / GBufferProbeByteScale;
    }

    if (!view.gbufferA.IsEmpty()) {
        rocks::render::GBufferTexels texels;
        const rocks::uint8* a = view.gbufferA.Data() + texel * 4;
        texels.a = static_cast<rocks::uint32>(a[0]) | static_cast<rocks::uint32>(a[1]) << 8 |
                   static_cast<rocks::uint32>(a[2]) << 16 | static_cast<rocks::uint32>(a[3]) << 24;
        for (rocks::uint32 channel = 0; channel < 4; ++channel) {
            texels.b[channel] = view.gbufferB[texel * 4 + channel];
            texels.c[channel] = view.gbufferC[texel * 4 + channel];
            texels.d[channel] =
                view.gbufferD.IsEmpty() ? rocks::uint8{0} : view.gbufferD[texel * 4 + channel];
        }

        inputs.gbuffer = rocks::render::SceneGBufferSampleOf(texels);
    }

    return inputs;
}

rocks::Vec4d GBufferProbeLookup(rocks::material::SceneTextureId id,
                                const rocks::render::SceneTextureLookupInputs& inputs) noexcept {
    return rocks::render::SceneTextureLookupValue(GBufferProbeId(id), inputs);
}

// probe 하나의 emissive(preExposure 전)다.
void GBufferProbeValues(rocks::uint8 plane, const rocks::render::SceneTextureLookupInputs& inputs,
                        double (&out)[3]) noexcept {
    using rocks::material::SceneTextureId;
    const auto lookup = [&](SceneTextureId id) noexcept { return GBufferProbeLookup(id, inputs); };
    if (plane == SceneSupplyGBufferNormalPlane) {
        const rocks::Vec4d normal = lookup(SceneTextureId::WorldNormal);
        out[0] = normal.x * SceneSupplyGBufferNormalScale + SceneSupplyGBufferNormalBias;
        out[1] = normal.y * SceneSupplyGBufferNormalScale + SceneSupplyGBufferNormalBias;
        out[2] = normal.z * SceneSupplyGBufferNormalScale + SceneSupplyGBufferNormalBias;
    } else if (plane == SceneSupplyGBufferSurfacePlane) {
        out[0] = lookup(SceneTextureId::Roughness).x;
        out[1] = lookup(SceneTextureId::Metallic).x;
        out[2] = lookup(SceneTextureId::Specular).x;
    } else if (plane == SceneSupplyGBufferColorPlane) {
        const rocks::Vec4d base = lookup(SceneTextureId::BaseColor);
        out[0] = base.x;
        out[1] = base.y;
        out[2] = base.z;
    } else if (plane == SceneSupplyGBufferMiscPlane) {
        out[0] = lookup(SceneTextureId::ShadingModelID).x * SceneSupplyGBufferShadingModelIdScale;
        out[1] = lookup(SceneTextureId::MaterialAO).x;
        out[2] = lookup(SceneTextureId::AmbientOcclusion).x;
    } else if (plane == SceneSupplyGBufferDerivedPlane) {
        out[0] = lookup(SceneTextureId::DiffuseColor).y;
        out[1] = lookup(SceneTextureId::SpecularColor).y;
        out[2] = lookup(SceneTextureId::ShadingModelColor).y;
    } else {
        const rocks::Vec4d subsurface = lookup(SceneTextureId::SubsurfaceColor);
        out[0] = subsurface.y;
        out[1] = subsurface.w;
        out[2] = lookup(SceneTextureId::Opacity).x;
    }
}

bool GBufferProbeWithin(double actual, double expected) noexcept {
    return rocks::math::Abs(actual - expected) <=
           GBufferProbeAbsoluteTolerance +
               GBufferProbeRelativeTolerance * rocks::math::Abs(expected);
}

bool GBufferProbeSame(const double (&actual)[3], const double (&expected)[3]) noexcept {
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (!GBufferProbeWithin(actual[channel], expected[channel])) {
            return false;
        }
    }

    return true;
}

void GBufferProbeScale(double (&values)[3], double scale) noexcept {
    for (double& value : values) {
        value *= scale;
    }
}

// 틀린 판의 값(preExposure 전)이다. 판이 이 probe에 해당하지 않으면 거짓이다.
bool GBufferProbeWrong(GBufferProbeAlternative alternative, rocks::uint8 plane,
                       const SceneSupplyViewReadback& view, rocks::int32 x, rocks::int32 y,
                       const rocks::render::SceneTextureLookupInputs& inputs,
                       const double (&expected)[3], double (&out)[3]) noexcept {
    using rocks::material::SceneTextureId;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = expected[channel];
    }

    const auto lookup = [&](SceneTextureId id) noexcept { return GBufferProbeLookup(id, inputs); };
    switch (alternative) {
    case GBufferWrongNormalized: {
        if (plane != SceneSupplyGBufferNormalPlane) {
            return false;
        }

        const rocks::Vec4d normal = lookup(SceneTextureId::WorldNormal);
        const double length =
            rocks::math::Sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
        if (length <= 0.0) {
            return false;
        }

        out[0] = normal.x / length * SceneSupplyGBufferNormalScale + SceneSupplyGBufferNormalBias;
        out[1] = normal.y / length * SceneSupplyGBufferNormalScale + SceneSupplyGBufferNormalBias;
        out[2] = normal.z / length * SceneSupplyGBufferNormalScale + SceneSupplyGBufferNormalBias;
        return true;
    }
    case GBufferWrongDiffuseIgnoresMetallic:
        if (plane != SceneSupplyGBufferDerivedPlane) {
            return false;
        }

        out[0] = lookup(SceneTextureId::BaseColor).y;
        return true;
    case GBufferWrongF0Unscaled: {
        if (plane != SceneSupplyGBufferDerivedPlane) {
            return false;
        }

        const double specular = lookup(SceneTextureId::Specular).x;
        const double metallic = lookup(SceneTextureId::Metallic).x;
        out[1] = specular + (lookup(SceneTextureId::BaseColor).y - specular) * metallic;
        return true;
    }
    case GBufferWrongSubsurfaceUnsquared: {
        if (plane != SceneSupplyGBufferCustomPlane) {
            return false;
        }

        const rocks::uint32 model =
            static_cast<rocks::uint32>(lookup(SceneTextureId::ShadingModelID).x);
        out[0] = rocks::render::ShadingModelUsesGBufferD(model) ? inputs.gbuffer.d.y : 0.0;
        return true;
    }
    case GBufferWrongSwapAB: {
        rocks::render::SceneTextureLookupInputs swapped = inputs;
        swapped.gbuffer.a = inputs.gbuffer.b;
        swapped.gbuffer.b = inputs.gbuffer.a;
        GBufferProbeValues(plane, swapped, out);
        return true;
    }
    case GBufferWrongFlipY: {
        const rocks::int32 flipped =
            view.viewRectMin.y + (view.renderSize.y - 1 - (y - view.viewRectMin.y));
        GBufferProbeValues(plane, GBufferProbeInputs(view, x, flipped), out);
        return true;
    }
    case GBufferWrongShadingModelScale: {
        if (plane != SceneSupplyGBufferMiscPlane) {
            return false;
        }

        const rocks::uint32 model =
            static_cast<rocks::uint32>(
                rocks::math::Floor(inputs.gbuffer.b.w * GBufferProbeWrongShadingModelScale + 0.5)) &
            rocks::render::GBufferShadingModelMask;
        out[0] = model * SceneSupplyGBufferShadingModelIdScale;
        return true;
    }
    case GBufferWrongWhiteOcclusion:
        if (plane != SceneSupplyGBufferMiscPlane) {
            return false;
        }

        out[2] = 1.0;
        return true;
    default:
        return false;
    }
}

// view 하나다.
void CheckSceneSupplyGBufferView(const char* label, rocks::uint32 samples, rocks::uint32 index,
                                 const SceneSupplyViewReadback& view, bool expectsD,
                                 GBufferProbeTotals& totals, SceneSupplyCheck check) noexcept {
    const char* name = index == SceneSupplySideForwardView    ? "side forward"
                       : index == SceneSupplySideDeferredView ? "side deferred"
                                                              : "side offset deferred";
    const bool deferred = index != SceneSupplySideForwardView;
    const rocks::usize pixels =
        static_cast<rocks::usize>(view.bufferSize.x) * static_cast<rocks::usize>(view.bufferSize.y);
    const bool gbufferSized =
        deferred ? view.gbufferA.Size() == pixels * 4 && view.gbufferB.Size() == pixels * 4 &&
                       view.gbufferC.Size() == pixels * 4 &&
                       (view.gbufferD.IsEmpty() || view.gbufferD.Size() == pixels * 4)
                 : view.gbufferA.IsEmpty() && view.gbufferB.IsEmpty() && view.gbufferC.IsEmpty() &&
                       view.gbufferD.IsEmpty();
    const bool sized = view.present && view.result.Size() == pixels * 4 * sizeof(rocks::uint16) &&
                       view.depth.Size() == pixels * sizeof(float) &&
                       view.planes.Size() == pixels && view.pixelDepth.Size() == pixels &&
                       gbufferSized &&
                       (view.ambientOcclusionOn ? view.ambientOcclusion.Size() == pixels * 4
                                                : view.ambientOcclusion.IsEmpty());
    check(sized, "the GBuffer probe view reads back its color, depth, GBuffer and screen AO");
    if (!sized) {
        printf("    %s scene supply %ux %s view: no readback\n", label, samples, name);
        return;
    }

    check(view.copyWithPlanes,
          "the GBuffer probe view copies the scene color for its pixel scene reads");
    // 형식이 GBuffer D를 받지 않으면(GLES — 결정 RN4) Deferred view는 D 모델 패치를 그리지 않는다.
    // 그때는 D 모델 픽셀이 하나도 없어야 한다. 기대는 readback이 아니라 형식 성질이다.
    if (deferred) {
        check(
            view.gbufferD.IsEmpty() != expectsD,
            "the GBuffer probe Deferred view has a GBuffer D exactly when the shader format takes "
            "it (decision RN4)");
    }

    const bool withoutD = deferred && !expectsD;

    rocks::uint32 dModelPixels = 0;
    rocks::uint32 checked[SceneSupplyPlaneMarkCount] = {};
    rocks::uint32 failed[SceneSupplyPlaneMarkCount] = {};
    rocks::uint32 ambiguous = 0;
    rocks::uint32 background = 0;
    rocks::uint32 screenOccluded = 0;
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize texel = GBufferProbeTexel(view, x, y);
            const rocks::uint8 plane = view.planes[texel];
            if (plane == SceneSupplyNoPlane) {
                continue;
            }

            if (plane < SceneSupplyGBufferNormalPlane || plane >= SceneSupplyPlaneMarkCount ||
                !GBufferProbeInside(view, x, y, GBufferProbeViewEdge)) {
                ++ambiguous;
                continue;
            }

            const rocks::render::SceneTextureLookupInputs inputs = GBufferProbeInputs(view, x, y);
            if (inputs.sceneDepth < view.pixelDepth[texel] + GBufferProbeOcclusionMargin) {
                ++ambiguous;
                continue;
            }

            double values[3] = {};
            GBufferProbeValues(plane, inputs, values);
            double expected[3] = {values[0], values[1], values[2]};
            GBufferProbeScale(expected, view.preExposure);
            const rocks::LinearColor actual = MsaaSceneColor(view.result, texel);
            const double actualRgb[3] = {actual.r, actual.g, actual.b};
            ++checked[plane];
            if (!GBufferProbeSame(actualRgb, expected)) {
                if (failed[plane] < GBufferProbeMaxPrinted) {
                    const rocks::render::SceneGBufferSample& sample = inputs.gbuffer;
                    printf("    %s scene supply %ux %s %s (%d, %d): (%.4f, %.4f, %.4f), expected "
                           "(%.4f, %.4f, %.4f), A (%.3f, %.3f, %.3f, %.3f), B (%.3f, %.3f, %.3f, "
                           "%.3f), AO %.3f\n",
                           label, samples, name, GBufferProbePlaneNames[plane], x, y, actualRgb[0],
                           actualRgb[1], actualRgb[2], expected[0], expected[1], expected[2],
                           sample.a.x, sample.a.y, sample.a.z, sample.a.w, sample.b.x, sample.b.y,
                           sample.b.z, sample.b.w, inputs.ambientOcclusion);
                }

                ++failed[plane];
            }

            const bool opaque = inputs.sceneDepth < GBufferProbeBackgroundDepth;
            background += opaque ? 0u : 1u;
            if (plane == SceneSupplyGBufferMiscPlane && view.ambientOcclusionOn &&
                inputs.ambientOcclusion < GBufferProbeOccludedBelow) {
                ++screenOccluded;
            }

            // 조건(28.7.1절 — Deferred view의 저장 값)이다.
            using rocks::material::SceneTextureId;
            const rocks::uint32 model = static_cast<rocks::uint32>(
                GBufferProbeLookup(SceneTextureId::ShadingModelID, inputs).x);
            if (deferred && opaque) {
                dModelPixels += rocks::render::ShadingModelUsesGBufferD(model) ? 1u : 0u;
                totals.normalUnlitOpaque +=
                    plane == SceneSupplyGBufferNormalPlane &&
                            model == GBufferProbeModel(rocks::ShadingModel::Unlit)
                        ? 1u
                        : 0u;
                const double metallic = GBufferProbeLookup(SceneTextureId::Metallic, inputs).x;
                totals.derivedPartialMetallic += plane == SceneSupplyGBufferDerivedPlane &&
                                                         metallic > GBufferProbeMetallicLow &&
                                                         metallic < GBufferProbeMetallicHigh
                                                     ? 1u
                                                     : 0u;
                const bool subsurface =
                    model == GBufferProbeModel(rocks::ShadingModel::Subsurface) ||
                    model == GBufferProbeModel(rocks::ShadingModel::TwoSidedFoliage);
                totals.customSubsurface +=
                    plane == SceneSupplyGBufferCustomPlane && subsurface ? 1u : 0u;
                totals.customClearCoat +=
                    plane == SceneSupplyGBufferCustomPlane &&
                            model == GBufferProbeModel(rocks::ShadingModel::ClearCoat)
                        ? 1u
                        : 0u;
                totals.miscMaterialOccluded +=
                    plane == SceneSupplyGBufferMiscPlane &&
                            GBufferProbeLookup(SceneTextureId::MaterialAO, inputs).x <
                                GBufferProbeOccludedBelow
                        ? 1u
                        : 0u;
            }

            for (rocks::uint32 alternative = 0; alternative < GBufferProbeAlternativeCount;
                 ++alternative) {
                double wrong[3] = {};
                if (!GBufferProbeWrong(static_cast<GBufferProbeAlternative>(alternative), plane,
                                       view, x, y, inputs, values, wrong)) {
                    continue;
                }

                GBufferProbeScale(wrong, view.preExposure);
                if (!GBufferProbeSame(wrong, expected)) {
                    ++totals.alternatives[alternative];
                }
            }
        }
    }

    printf("    %s scene supply %ux %s: normal %u (%u differ), surface %u (%u differ), color %u "
           "(%u differ), misc %u (%u differ, %u screen occluded), derived %u (%u differ), custom "
           "%u (%u differ), %u background, %u ambiguous\n",
           label, samples, name, checked[SceneSupplyGBufferNormalPlane],
           failed[SceneSupplyGBufferNormalPlane], checked[SceneSupplyGBufferSurfacePlane],
           failed[SceneSupplyGBufferSurfacePlane], checked[SceneSupplyGBufferColorPlane],
           failed[SceneSupplyGBufferColorPlane], checked[SceneSupplyGBufferMiscPlane],
           failed[SceneSupplyGBufferMiscPlane], screenOccluded,
           checked[SceneSupplyGBufferDerivedPlane], failed[SceneSupplyGBufferDerivedPlane],
           checked[SceneSupplyGBufferCustomPlane], failed[SceneSupplyGBufferCustomPlane],
           background, ambiguous);
    bool allSame = true;
    bool allCovered = true;
    for (rocks::uint8 plane = SceneSupplyGBufferNormalPlane; plane < SceneSupplyPlaneMarkCount;
         ++plane) {
        allSame = allSame && failed[plane] == 0;
        allCovered = allCovered && checked[plane] >= GBufferProbeMinimumPixels;
    }

    check(allSame, deferred ? "the GBuffer probes read the decoded GBuffer and screen AO"
                            : "the GBuffer probes in a Forward+ view read the black GBuffer "
                              "decode and the screen AO");
    check(allCovered, "every GBuffer probe covers pixels in the side view");
    if (deferred) {
        check(background >= GBufferProbeMinimumPixels,
              "the GBuffer probes cover background pixels (the cleared GBuffer decode)");
    }

    if (view.ambientOcclusionOn) {
        check(screenOccluded >= GBufferProbeMinimumPixels,
              "the misc GBuffer probe covers pixels the screen AO darkens");
    }

    if (withoutD) {
        printf("    %s scene supply %ux %s: no GBuffer D, %u GBuffer D model pixels\n", label,
               samples, name, dModelPixels);
        check(dModelPixels == 0, "a Deferred view without GBuffer D draws no GBuffer D shading "
                                 "model under the GBuffer probes");
    }
}

} // namespace

rocks::Result<void> SceneSupplyWarningSink::Write(const rocks::LogEvent& event) noexcept {
    if (event.level < rocks::LogLevel::Warning) {
        return rocks::Result<void>::Success();
    }

    printf("    [log] %.*s: %.*s\n", static_cast<int>(event.category.ByteCount()),
           event.category.Data(), static_cast<int>(event.message.ByteCount()),
           event.message.Data());
    if (event.level == rocks::LogLevel::Warning &&
        event.message.StartsWith("GBuffer scene textures are unavailable in Forward+ views")) {
        ++forwardGBufferWarnings_;
    }

    if (event.level == rocks::LogLevel::Warning &&
        event.message.StartsWith("DBuffer lookups are unavailable in Deferred GBuffer views")) {
        ++deferredDBufferWarnings_;
    }

    return rocks::Result<void>::Success();
}

void CheckSceneSupplyGBufferViews(const char* label, const SceneSupplyReadback& run,
                                  SceneSupplyCheck check) noexcept {
    printf("    %s scene supply %ux: %u Forward+ GBuffer warnings (log captured %s)\n", label,
           run.requestedSamples, run.forwardGBufferWarnings, run.warningsCaptured ? "yes" : "no");
    printf(
        "    %s scene supply %ux: %u GBuffer warnings after the Deferred-only probe frame (flushed "
        "%s), GBuffer D %s\n",
        label, run.requestedSamples, run.deferredOnlyWarnings,
        run.deferredOnlyFlushed ? "yes" : "no", run.expectsGBufferD ? "expected" : "not expected");
    check(run.warningsCaptured && run.forwardGBufferWarnings == 1,
          "a Forward+ view drawing GBuffer scene texture reads warns exactly once");
    check(run.warningsCaptured && run.deferredOnlyFlushed && run.deferredOnlyWarnings == 0,
          "Deferred views drawing GBuffer scene texture reads do not warn");
    GBufferProbeTotals totals;
    const rocks::uint32 sides[] = {SceneSupplySideForwardView, SceneSupplySideDeferredView,
                                   SceneSupplySideOffsetDeferredView};
    for (const rocks::uint32 index : sides) {
        CheckSceneSupplyGBufferView(label, run.requestedSamples, index, run.views[index],
                                    run.expectsGBufferD, totals, check);
    }

    printf("    %s scene supply %ux GBuffer probes: unlit under normal %u, partial metallic under "
           "derived %u, subsurface under custom %u, clear coat under custom %u, material AO under "
           "misc %u\n",
           label, run.requestedSamples, totals.normalUnlitOpaque, totals.derivedPartialMetallic,
           totals.customSubsurface, totals.customClearCoat, totals.miscMaterialOccluded);
    const bool withD = run.expectsGBufferD;
    check(totals.normalUnlitOpaque >= GBufferProbeMinimumPixels &&
              totals.derivedPartialMetallic >= GBufferProbeMinimumPixels &&
              totals.miscMaterialOccluded >= GBufferProbeMinimumPixels,
          "the GBuffer probes cover unlit, partially metallic and occluded surfaces");
    if (withD) {
        check(totals.customSubsurface >= GBufferProbeMinimumPixels &&
                  totals.customClearCoat >= GBufferProbeMinimumPixels,
              "the GBuffer probes cover subsurface and clear coat surfaces (GBuffer D)");
    }

    bool alternativesSeen = true;
    for (rocks::uint32 alternative = 0; alternative < GBufferProbeAlternativeCount; ++alternative) {
        printf("    %s scene supply %ux wrong GBuffer decode %s: %u pixels differ\n", label,
               run.requestedSamples, GBufferProbeAlternativeNames[alternative],
               totals.alternatives[alternative]);
        // subsurface 제곱은 GBuffer D 값에서만 갈린다.
        const bool needsD = alternative == GBufferWrongSubsurfaceUnsquared;
        alternativesSeen =
            alternativesSeen &&
            (totals.alternatives[alternative] >= GBufferProbeMinimumPixels || (needsD && !withD));
    }

    check(alternativesSeen, "every wrong GBuffer decode changes at least 64 checked pixels");
}

} // namespace sandbox
