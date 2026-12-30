#include "MaterialSceneShadingModels.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Memory.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/ScreenSpaceReflections.h>
#include <Renderer/ScreenSpaceReflectionsTemporal.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

// HZB mip 사슬 상한이다(HzbMipCountFor — 장면 크기 256이면 7).
constexpr rocks::uint32 SsrSceneMaxHzbMips = 16;
// GPU(RGBA16Float)와 CPU 참조(double)의 채널 허용 오차: 절대 + 상대(half 반올림·float 행렬 —
// 경계 픽셀은 참조가 표지해 뺀다)다.
constexpr double SsrSceneAbsoluteTolerance = 0.01;
constexpr double SsrSceneRelativeTolerance = 0.02;
// 반사가 있다고 보는 SSR alpha와 그런 픽셀·끈 판과 다른 픽셀의 하한(공허 방지)이다.
constexpr double SsrSceneTracedAlpha = 0.05;
constexpr rocks::uint32 SsrSceneMinTracedPixels = 256;
constexpr rocks::uint32 SsrSceneMinChangedPixels = 256;
// SSR 시간 필터 GPU(RGBA16Float)와 CPU 참조(float — 확률 양자화 재현)의 채널 허용 오차: 절대 +
// 상대(half 반올림 2⁻¹¹·GPU exp·나눗셈 근사)다.
constexpr double SsrTemporalAbsoluteTolerance = 1.0e-3;
constexpr double SsrTemporalRelativeTolerance = 2.0e-3;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 SsrScenePrintedMismatches = 4;

// RGBA16Float(채널 넷)·RG16Float(채널 둘) readback의 한 값이다.
double SsrSceneHalf(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel,
                    rocks::uint32 channels, rocks::uint32 channel) noexcept {
    rocks::uint16 half = 0;
    rocks::platform::MemoryCopy(
        &half, bytes.Data() + (pixel * channels + channel) * sizeof(rocks::uint16), sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Mat4d SsrSceneMatrix(const rocks::shader::ShaderFloat4x4& matrix) noexcept {
    rocks::Mat4d out;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            out.At(row, column) = matrix.m[row][column];
        }
    }

    return out;
}

// 픽셀 하나의 GBuffer 텍셀을 SSR 표면으로 해독한다(셰이더 ScreenSpaceReflectionsPixel과 같은 규칙 —
// ClearCoat는 바닥·coat roughness를 coat 비율로 섞고, Unlit은 추적하지 않는다).
rocks::render::ScreenSpaceReflectionSurface SsrSceneSurface(const ShadingModelSceneReadback& run,
                                                            rocks::usize pixel) noexcept {
    rocks::render::GBufferTexels texels;
    rocks::platform::MemoryCopy(&texels.a, run.indirectGbufferA.Data() + pixel * 4, 4);
    rocks::platform::MemoryCopy(texels.b, run.indirectGbufferB.Data() + pixel * 4, 4);
    rocks::platform::MemoryCopy(texels.c, run.indirectGbufferC.Data() + pixel * 4, 4);
    if (!run.indirectGbufferD.IsEmpty()) {
        rocks::platform::MemoryCopy(texels.d, run.indirectGbufferD.Data() + pixel * 4, 4);
    }

    const rocks::render::GBufferSurface stored =
        rocks::render::DecodeGBuffer(texels, {run.clearCoatBottomNormal, run.irisNormal});
    rocks::render::ScreenSpaceReflectionSurface surface;
    surface.normal = rocks::Vec3d(stored.normal.x, stored.normal.y, stored.normal.z);
    double roughness = stored.roughness;
    if (stored.shadingModel == static_cast<rocks::uint32>(rocks::ShadingModel::ClearCoat)) {
        roughness += (stored.customData1 - roughness) * stored.customData0;
    }

    surface.roughness = roughness;
    surface.valid = stored.shadingModel != static_cast<rocks::uint32>(rocks::ShadingModel::Unlit);
    return surface;
}

} // namespace

void CheckScreenSpaceReflectionScene(const char* label, const ShadingModelSceneReadback& on,
                                     const ShadingModelSceneReadback& off,
                                     rocks::Allocator& allocator,
                                     ShadingModelSceneCheck check) noexcept {
    using rocks::uint32;
    using rocks::usize;
    const usize pixelCount = static_cast<usize>(on.size.x) * on.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(rocks::uint16);
    const usize targetBytes = pixelCount * 4;
    const usize historyCount = static_cast<usize>(on.ssrHistorySize.x) * on.ssrHistorySize.y;
    const bool ready =
        on.present && on.ssrPresent && on.ssrHistoryPresent && off.present && off.ssrPresent &&
        historyCount > 0 && on.ssr.Size() == colorBytes &&
        on.ssrDepth.Size() == pixelCount * sizeof(float) &&
        (!on.ssrVelocityPresent ||
         on.ssrVelocity.Size() == pixelCount * 2 * sizeof(rocks::uint16)) &&
        on.ssrHistory.Size() == historyCount * 4 * sizeof(rocks::uint16) &&
        on.indirectGbufferA.Size() == targetBytes && on.indirectGbufferB.Size() == targetBytes &&
        on.indirectGbufferC.Size() == targetBytes &&
        (on.indirectGbufferD.IsEmpty() || on.indirectGbufferD.Size() == targetBytes) &&
        on.indirectDeferred.Size() == colorBytes && off.indirectDeferred.Size() == colorBytes;
    check(ready, "scene R frames read back");
    if (!ready) {
        return;
    }

    // CPU 참조 입력(GPU가 읽은 값 그대로)이다.
    rocks::Array<float> deviceZ(allocator);
    rocks::Array<rocks::render::ScreenSpaceReflectionSurface> surfaces(allocator);
    rocks::Array<rocks::Vec2> velocity(allocator);
    rocks::Array<rocks::Vec3d> history(allocator);
    rocks::Array<rocks::Vec4> expected(allocator);
    rocks::Array<rocks::uint8> ambiguous(allocator);
    bool built = deviceZ.TryResize(pixelCount) && surfaces.TryResize(pixelCount) &&
                 history.TryResize(historyCount) && expected.TryResize(pixelCount) &&
                 ambiguous.TryResize(pixelCount) &&
                 (!on.ssrVelocityPresent || velocity.TryResize(pixelCount));
    if (built) {
        rocks::platform::MemoryCopy(deviceZ.Data(), on.ssrDepth.Data(), pixelCount * sizeof(float));
        for (usize pixel = 0; pixel < pixelCount; ++pixel) {
            surfaces[pixel] = SsrSceneSurface(on, pixel);
            if (on.ssrVelocityPresent) {
                velocity[pixel] =
                    rocks::Vec2(static_cast<float>(SsrSceneHalf(on.ssrVelocity, pixel, 2, 0)),
                                static_cast<float>(SsrSceneHalf(on.ssrVelocity, pixel, 2, 1)));
            }
        }

        for (usize pixel = 0; pixel < historyCount; ++pixel) {
            history[pixel] = rocks::Vec3d(SsrSceneHalf(on.ssrHistory, pixel, 4, 0),
                                          SsrSceneHalf(on.ssrHistory, pixel, 4, 1),
                                          SsrSceneHalf(on.ssrHistory, pixel, 4, 2));
        }
    }

    rocks::render::ScreenSpaceReflectionHzbMip hzb[SsrSceneMaxHzbMips];
    const uint32 hzbMips = rocks::render::HzbMipCountFor(on.ssrHzbSize);
    usize hzbOffset = 0;
    for (uint32 mip = 0; mip < hzbMips && mip < SsrSceneMaxHzbMips; ++mip) {
        const rocks::IntVec2 size(static_cast<rocks::int32>(rocks::graphics::MipExtent(
                                      static_cast<uint32>(on.ssrHzbSize.x), mip)),
                                  static_cast<rocks::int32>(rocks::graphics::MipExtent(
                                      static_cast<uint32>(on.ssrHzbSize.y), mip)));
        const usize texels = static_cast<usize>(size.x) * size.y;
        built = built && hzbOffset + texels <= on.ssrHzb.Size();
        hzb[mip] = {size, built ? rocks::Span<const float>(on.ssrHzb.Data() + hzbOffset, texels)
                                : rocks::Span<const float>()};
        hzbOffset += texels;
    }

    built = built && hzbMips > 0 && hzbMips <= SsrSceneMaxHzbMips &&
            hzbOffset == on.ssrHzb.Size() && on.ssrHzbSize == rocks::render::HzbSizeFor(on.size);
    check(built, "scene R CPU reference inputs are built");
    if (!built) {
        return;
    }

    const rocks::render::ViewConstants& view = on.ssrConstants;
    rocks::render::ScreenSpaceReflectionReferenceInputs inputs;
    inputs.bufferSize = on.size;
    inputs.deviceZ = deviceZ.View();
    inputs.surfaces = surfaces.View();
    inputs.hzb = rocks::Span<const rocks::render::ScreenSpaceReflectionHzbMip>(hzb, hzbMips);
    inputs.velocity = velocity.View();
    inputs.historySize = on.ssrHistorySize;
    inputs.history = history.View();
    inputs.translatedWorldToView = SsrSceneMatrix(view.translatedWorldToView);
    inputs.translatedWorldToClip = SsrSceneMatrix(view.translatedWorldToClip);
    inputs.viewToClip = SsrSceneMatrix(view.viewToClip);
    inputs.clipToTranslatedWorld = SsrSceneMatrix(view.clipToTranslatedWorld);
    inputs.invDeviceZToWorldZ =
        rocks::Vec4(view.invDeviceZToWorldZTransform.x, view.invDeviceZToWorldZTransform.y,
                    view.invDeviceZToWorldZTransform.z, view.invDeviceZToWorldZTransform.w);
    inputs.noiseFrame = view.stateFrameIndex % rocks::render::ScreenSpaceReflectionNoiseCycle;
    const rocks::render::ScreenSpaceReflectionQuality quality =
        rocks::render::SelectScreenSpaceReflectionQuality(on.ssrPost, on.ssrCvarQuality);
    const float correction =
        on.ssrHistoryPreExposure > 0.0f ? on.ssrPreExposure / on.ssrHistoryPreExposure : 1.0f;
    const rocks::render::ScreenSpaceReflectionSetup setup =
        rocks::render::ComputeScreenSpaceReflectionSetup(
            quality, on.ssrPost, on.ssrClipToPrevClip, rocks::IntVec2(0, 0), on.size, on.ssrHzbSize,
            on.ssrHistorySize, rocks::IntVec2(0, 0), on.ssrHistorySize, correction,
            !on.ssrVelocityPresent);
    const bool computed = quality != rocks::render::ScreenSpaceReflectionQuality::Off &&
                          rocks::render::ComputeScreenSpaceReflectionReference(
                              setup, inputs, expected.View(), ambiguous.View());
    check(computed, "scene R CPU reference runs");
    if (!computed) {
        return;
    }

    // GPU SSR과 CPU 참조(경계 픽셀 제외)다.
    uint32 compared = 0;
    uint32 skipped = 0;
    uint32 mismatches = 0;
    uint32 traced = 0;
    uint32 expectedTraced = 0;
    double largest = 0.0;
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        const double gpu[4] = {SsrSceneHalf(on.ssr, pixel, 4, 0), SsrSceneHalf(on.ssr, pixel, 4, 1),
                               SsrSceneHalf(on.ssr, pixel, 4, 2),
                               SsrSceneHalf(on.ssr, pixel, 4, 3)};
        const rocks::Vec4& cpu = expected[pixel];
        const double want[4] = {cpu.x, cpu.y, cpu.z, cpu.w};
        traced += gpu[3] > SsrSceneTracedAlpha ? 1u : 0u;
        expectedTraced += want[3] > SsrSceneTracedAlpha ? 1u : 0u;
        if (ambiguous[pixel] != 0) {
            ++skipped;
            continue;
        }

        ++compared;
        bool same = true;
        for (uint32 channel = 0; channel < 4; ++channel) {
            const double difference = rocks::math::Abs(gpu[channel] - want[channel]);
            largest = rocks::math::Max(largest, difference);
            same = same &&
                   difference <= SsrSceneAbsoluteTolerance +
                                     SsrSceneRelativeTolerance * rocks::math::Abs(want[channel]);
        }

        if (!same) {
            if (mismatches < SsrScenePrintedMismatches) {
                printf("    %s scene R quality %u pixel (%zu, %zu): GPU (%.4f %.4f %.4f %.4f) CPU "
                       "(%.4f %.4f %.4f %.4f)\n",
                       label, on.ssrCvarQuality, pixel % static_cast<usize>(on.size.x),
                       pixel / static_cast<usize>(on.size.x), gpu[0], gpu[1], gpu[2], gpu[3],
                       want[0], want[1], want[2], want[3]);
            }

            ++mismatches;
        }
    }

    // 끈 판과의 장면 색이다: SSR이 0인 픽셀은 byte까지 같고, 다른 픽셀이 하한 이상이다.
    uint32 changed = 0;
    uint32 zeroChanged = 0;
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        const bool differs = memcmp(on.indirectDeferred.Data() + pixel * 8,
                                    off.indirectDeferred.Data() + pixel * 8, 8) != 0;
        bool zero = true;
        for (uint32 channel = 0; channel < 4; ++channel) {
            zero = zero && SsrSceneHalf(on.ssr, pixel, 4, channel) == 0.0;
        }

        changed += differs ? 1u : 0u;
        zeroChanged += differs && zero ? 1u : 0u;
    }

    printf("    %s scene R quality %u (%u): compared %u, boundary %u, mismatches %u, largest "
           "%.5f, traced %u (CPU %u), changed %u, changed without SSR %u, velocity %u\n",
           label, on.ssrCvarQuality, static_cast<uint32>(quality), compared, skipped, mismatches,
           largest, traced, expectedTraced, changed, zeroChanged, on.ssrVelocityPresent ? 1u : 0u);
    check(mismatches == 0, "scene R SSR matches the CPU reference");
    check(traced >= SsrSceneMinTracedPixels, "scene R SSR reflects enough pixels");
    check(changed >= SsrSceneMinChangedPixels, "scene R SSR changes the reflection pass output");
    check(zeroChanged == 0, "scene R pixels without SSR match the SSR-off run");
}

void CheckScreenSpaceReflectionTemporalScene(const char* label,
                                             const ShadingModelSceneReadback& run,
                                             rocks::Allocator& allocator,
                                             ShadingModelSceneCheck check) noexcept {
    using rocks::uint32;
    using rocks::usize;
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(rocks::uint16);
    const rocks::render::ScreenSpaceReflectionTemporalSetup& setup = run.ssrTemporalSetup;
    const bool cut = (setup.flags & rocks::render::ScreenSpaceReflectionTemporalFlagCut) != 0u;
    const bool exposureFlag =
        (setup.flags & rocks::render::ScreenSpaceReflectionTemporalFlagExposure) != 0u;
    const bool velocityFlag =
        (setup.flags & rocks::render::ScreenSpaceReflectionTemporalFlagNoVelocity) == 0u;
    const usize historyCount =
        static_cast<usize>(run.ssrTemporalHistoryExtent.x) * run.ssrTemporalHistoryExtent.y;
    // 마지막 프레임은 직전 프레임 출력을 이어 쓰고(cut 아님), 노출·velocity 표지가 읽은 것과 같다.
    const bool ready =
        run.present && run.ssrPresent && run.ssrTemporalPresent && run.ssrTemporalHistoryPresent &&
        !cut && exposureFlag == run.ssrExposurePresent && velocityFlag == run.ssrVelocityPresent &&
        run.ssr.Size() == colorBytes && run.ssrTemporal.Size() == colorBytes &&
        run.ssrDepth.Size() == pixelCount * sizeof(float) && historyCount > 0 &&
        run.ssrTemporalHistory.Size() == historyCount * 4 * sizeof(rocks::uint16) &&
        (!run.ssrVelocityPresent ||
         run.ssrVelocity.Size() == pixelCount * 2 * sizeof(rocks::uint16));
    check(ready, "scene R SSR temporal frames read back and continue the previous output");
    if (!ready) {
        return;
    }

    rocks::Array<rocks::Vec4> reflections(allocator);
    rocks::Array<float> deviceZ(allocator);
    rocks::Array<rocks::Vec2> velocity(allocator);
    rocks::Array<rocks::Vec4> history(allocator);
    rocks::Array<rocks::Vec4> expected(allocator);
    const bool built = reflections.TryResize(pixelCount) && deviceZ.TryResize(pixelCount) &&
                       history.TryResize(historyCount) && expected.TryResize(pixelCount) &&
                       (!run.ssrVelocityPresent || velocity.TryResize(pixelCount));
    check(built, "scene R SSR temporal CPU reference inputs are built");
    if (!built) {
        return;
    }

    rocks::platform::MemoryCopy(deviceZ.Data(), run.ssrDepth.Data(), pixelCount * sizeof(float));
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        reflections[pixel] = rocks::Vec4(static_cast<float>(SsrSceneHalf(run.ssr, pixel, 4, 0)),
                                         static_cast<float>(SsrSceneHalf(run.ssr, pixel, 4, 1)),
                                         static_cast<float>(SsrSceneHalf(run.ssr, pixel, 4, 2)),
                                         static_cast<float>(SsrSceneHalf(run.ssr, pixel, 4, 3)));
        if (run.ssrVelocityPresent) {
            velocity[pixel] =
                rocks::Vec2(static_cast<float>(SsrSceneHalf(run.ssrVelocity, pixel, 2, 0)),
                            static_cast<float>(SsrSceneHalf(run.ssrVelocity, pixel, 2, 1)));
        }
    }

    for (usize pixel = 0; pixel < historyCount; ++pixel) {
        history[pixel] =
            rocks::Vec4(static_cast<float>(SsrSceneHalf(run.ssrTemporalHistory, pixel, 4, 0)),
                        static_cast<float>(SsrSceneHalf(run.ssrTemporalHistory, pixel, 4, 1)),
                        static_cast<float>(SsrSceneHalf(run.ssrTemporalHistory, pixel, 4, 2)),
                        static_cast<float>(SsrSceneHalf(run.ssrTemporalHistory, pixel, 4, 3)));
    }

    rocks::render::ScreenSpaceReflectionTemporalReferenceInputs inputs;
    inputs.extent = run.size;
    inputs.reflections = reflections.View();
    inputs.deviceZ = deviceZ.View();
    inputs.velocity = velocity.View();
    inputs.historyExtent = run.ssrTemporalHistoryExtent;
    inputs.history = history.View();
    inputs.exposure = run.ssrExposure;
    const bool computed = rocks::render::ComputeScreenSpaceReflectionTemporalReference(
        setup, inputs, expected.View());
    check(computed, "scene R SSR temporal CPU reference runs");
    if (!computed) {
        return;
    }

    // GPU 필터 출력과 CPU 참조, 그리고 필터가 SSR과 다르게 만든 픽셀(history가 섞였다)이다.
    uint32 mismatches = 0;
    uint32 blended = 0;
    uint32 reflected = 0;
    double largest = 0.0;
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        const rocks::Vec4& cpu = expected[pixel];
        const double want[4] = {cpu.x, cpu.y, cpu.z, cpu.w};
        bool same = true;
        bool differs = false;
        for (uint32 channel = 0; channel < 4; ++channel) {
            const double gpu = SsrSceneHalf(run.ssrTemporal, pixel, 4, channel);
            const double difference = rocks::math::Abs(gpu - want[channel]);
            const double tolerance = SsrTemporalAbsoluteTolerance +
                                     SsrTemporalRelativeTolerance * rocks::math::Abs(want[channel]);
            largest = rocks::math::Max(largest, difference);
            same = same && difference <= tolerance;
            const double raw = SsrSceneHalf(run.ssr, pixel, 4, channel);
            differs = differs || rocks::math::Abs(gpu - raw) > 2.0 * tolerance;
        }

        reflected += want[3] > SsrSceneTracedAlpha ? 1u : 0u;
        blended += differs ? 1u : 0u;
        if (!same) {
            if (mismatches < SsrScenePrintedMismatches) {
                printf("    %s scene R temporal pixel (%zu, %zu): GPU (%.5f %.5f %.5f %.5f) CPU "
                       "(%.5f %.5f %.5f %.5f)\n",
                       label, pixel % static_cast<usize>(run.size.x),
                       pixel / static_cast<usize>(run.size.x),
                       SsrSceneHalf(run.ssrTemporal, pixel, 4, 0),
                       SsrSceneHalf(run.ssrTemporal, pixel, 4, 1),
                       SsrSceneHalf(run.ssrTemporal, pixel, 4, 2),
                       SsrSceneHalf(run.ssrTemporal, pixel, 4, 3), want[0], want[1], want[2],
                       want[3]);
            }

            ++mismatches;
        }
    }

    printf("    %s scene R temporal: mismatches %u, largest %.6f, reflected %u, blended %u, "
           "exposure %u (%.4f), velocity %u\n",
           label, mismatches, largest, reflected, blended, run.ssrExposurePresent ? 1u : 0u,
           static_cast<double>(run.ssrExposure), run.ssrVelocityPresent ? 1u : 0u);
    check(mismatches == 0, "scene R SSR temporal filter matches the CPU reference");
    check(reflected >= SsrSceneMinTracedPixels, "scene R SSR temporal filter keeps reflections");
    check(blended >= SsrSceneMinChangedPixels,
          "scene R SSR temporal filter blends the previous output");
}

} // namespace sandbox
