#include <Renderer/MsaaResolve.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Graphics/DeviceCaps.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>

// MSAA 표본 수 판정과 resolve CPU 참조다(Docs/Design/Renderer 31장 RS8a).
namespace rocks::render {

MsaaSampleCountChoice ChooseMsaaSampleCount(uint32 requested,
                                            Span<const MsaaFormatSampleCounts> formats,
                                            bool sampleRateShading) noexcept {
    MsaaSampleCountChoice choice;
    if (requested <= 1 || !IsRendererMsaaSampleCount(requested)) {
        return choice;
    }

    if (!sampleRateShading) {
        choice.sampleRateShadingMissing = true;
        return choice;
    }

    for (uint32 samples = requested; samples > 1; samples /= 2) {
        const uint32 bit = graphics::SampleCountBit(samples);
        bool supported = true;
        for (const MsaaFormatSampleCounts& format : formats) {
            if ((format.sampleCounts & bit) == 0) {
                if (choice.limitingFormat == graphics::PixelFormat::Unknown) {
                    choice.limitingFormat = format.format;
                }

                supported = false;
                break;
            }
        }

        if (supported) {
            choice.sampleCount = samples;
            return choice;
        }
    }

    return choice;
}

uint32 SelectMsaaSampleCount(const graphics::Device& device, graphics::PixelFormat sceneDepthFormat,
                             uint32 requested) noexcept {
    if (!IsRendererMsaaSampleCount(requested)) {
        Log::Error(LogRenderer,
                   "Renderer MSAA sample count {Requested} is not 1, 2 or 4; the renderer uses 1 "
                   "sample",
                   requested);
        return 1;
    }

    if (requested == 1) {
        return 1;
    }

    const graphics::PixelFormat used[] = {RendererSceneColorFormat, sceneDepthFormat,
                                          RendererSceneVelocityFormatOf(device.Info().backend),
                                          RendererDistortionFormat};
    MsaaFormatSampleCounts formats[sizeof(used) / sizeof(used[0])];
    for (usize index = 0; index < sizeof(used) / sizeof(used[0]); ++index) {
        formats[index].format = used[index];
        formats[index].sampleCounts = device.GetPixelFormatSampleCounts(used[index]);
    }

    const MsaaSampleCountChoice choice =
        ChooseMsaaSampleCount(requested, formats, device.Caps().features.sampleRateShading);
    if (choice.sampleRateShadingMissing) {
        Log::Warning(LogRenderer,
                     "Renderer MSAA uses 1 sample instead of {Requested}: the device has no "
                     "sample rate shading, which the per-sample sky, fog and distortion passes "
                     "need",
                     requested);
    } else if (choice.sampleCount < requested) {
        Log::Warning(LogRenderer,
                     "Renderer MSAA uses {Used} samples instead of {Requested}: {Format} does not "
                     "support the requested sample count on this device",
                     choice.sampleCount, requested,
                     graphics::PixelFormatName(choice.limitingFormat));
    }

    return choice.sampleCount;
}

LinearColor ResolveMsaaColor(Span<const LinearColor> samples) noexcept {
    if (samples.IsEmpty() || samples.Size() > RendererMaxMsaaSampleCount) {
        return LinearColor();
    }

    const float weight = 1.0f / static_cast<float>(samples.Size());
    LinearColor sum;
    for (const LinearColor& sample : samples) {
        const float scale = 1.0f / (MsaaResolveLuma(sample) + 1.0f);
        sum.r += sample.r * scale * weight;
        sum.g += sample.g * scale * weight;
        sum.b += sample.b * scale * weight;
        sum.a += sample.a * weight;
    }

    const float restore = 1.0f / (1.0f - MsaaResolveLuma(sum));
    return LinearColor(sum.r * restore, sum.g * restore, sum.b * restore, sum.a);
}

MsaaDepthVelocity ResolveMsaaDepthVelocity(Span<const float> depths,
                                           Span<const MsaaVelocity> velocities) noexcept {
    MsaaDepthVelocity result;
    if (depths.IsEmpty() || depths.Size() > RendererMaxMsaaSampleCount) {
        return result;
    }

    result.depth = depths[0];
    for (usize index = 1; index < depths.Size(); ++index) {
        if (depths[index] > result.depth) {
            result.depth = depths[index];
            result.sample = static_cast<uint32>(index);
        }
    }

    if (velocities.Size() == depths.Size()) {
        result.velocity = velocities[result.sample];
    }

    return result;
}

} // namespace rocks::render
