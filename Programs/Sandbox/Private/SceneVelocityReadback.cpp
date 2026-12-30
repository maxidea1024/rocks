#include "SceneVelocityReadback.h"

#include <Renderer/RendererGpu.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr usize MotionBytes = 2 * sizeof(uint16);

usize VelocityFormatBytes(graphics::PixelFormat format) noexcept {
    return format == graphics::PixelFormat::RGBA16Float ? 2 * MotionBytes : MotionBytes;
}

} // namespace

usize SceneVelocityPixelBytes(const graphics::Device& device) noexcept {
    return VelocityFormatBytes(render::RendererSceneVelocityFormatOf(device.Info().backend));
}

bool KeepVelocityMotion(graphics::PixelFormat format, Array<uint8>& bytes) noexcept {
    const usize stride = VelocityFormatBytes(format);
    if (bytes.Size() % stride != 0) {
        return false;
    }

    const usize pixels = bytes.Size() / stride;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        for (usize byte = 0; byte < MotionBytes; ++byte) {
            bytes[pixel * MotionBytes + byte] = bytes[pixel * stride + byte];
        }
    }

    return bytes.TryResize(pixels * MotionBytes).IsOk();
}

bool ReadSceneVelocity(graphics::Device& device, render::RenderHandleTable& handles,
                       render::RenderHandle velocity, usize pixels, Array<uint8>& motion,
                       Array<uint8>* depth) noexcept {
    const graphics::PixelFormat format =
        render::RendererSceneVelocityFormatOf(device.Info().backend);
    const usize stride = VelocityFormatBytes(format);
    if (velocity.IsNull()) {
        return false;
    }

    auto texture = handles.Texture(velocity);
    if (!texture || !motion.TryResize(pixels * stride) ||
        !device.ReadTexture(texture.Value(), 0, 0, motion.View())) {
        return false;
    }

    if (depth != nullptr) {
        const bool present = stride > MotionBytes;
        if (!depth->TryResize(present ? pixels * MotionBytes : 0)) {
            return false;
        }

        for (usize pixel = 0; present && pixel < pixels; ++pixel) {
            for (usize byte = 0; byte < MotionBytes; ++byte) {
                (*depth)[pixel * MotionBytes + byte] = motion[pixel * stride + MotionBytes + byte];
            }
        }
    }

    return KeepVelocityMotion(format, motion);
}

} // namespace sandbox
