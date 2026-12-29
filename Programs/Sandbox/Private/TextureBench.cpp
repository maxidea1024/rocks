#include "TextureBench.h"

#include <stdio.h>

namespace sandbox {

using namespace rocks;
using namespace rocks::graphics;

void PrintLastError(Device& device) noexcept {
    printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

bool TextureBench::Initialize(Device& owner, uint32 width, const shaders::ShaderTypeDesc& pixel,
                              const char* texture) noexcept {
    if (width == 0 || width > MaxColumns) {
        return false;
    }

    device = &owner;
    columns = width;
    TextureDesc desc;
    desc.width = width;
    desc.height = 1;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.usage = TextureUsage::RenderTarget;
    auto created = owner.CreateTexture(desc, {});
    PipelineDesc pipelineDesc;
    slot = shaders::TextureSlot(pixel, texture);
    pipelineDesc.colorFormats[0] = PixelFormat::RGBA8Unorm;
    auto made = shaders::CreateGraphicsPipeline(owner, shaders::FullScreenVS, pixel, pipelineDesc);
    if (created) {
        target = created.Value();
    }

    if (made) {
        pipeline = made.Value();
    }

    if (!created || !made) {
        PrintLastError(owner);
    }

    return created.IsOk() && made.IsOk();
}

bool TextureBench::Submit(TextureHandle texture, Span<const ResourceTransition> before) noexcept {
    auto frame = device->BeginOffscreen(target, {});
    if (!frame) {
        return false;
    }

    if (!before.IsEmpty()) {
        frame.Value()->Transition(before);
    }

    frame.Value()->SetPipeline(pipeline);
    frame.Value()->SetTexture(ShaderStage::Pixel, slot, texture);
    frame.Value()->Draw(3);
    return device->EndFrame().IsOk();
}

bool TextureBench::Render(TextureHandle texture, Span<const ResourceTransition> before) noexcept {
    return Submit(texture, before) &&
           device->ReadPixels(target, Span<uint8>(pixels, columns * 4)).IsOk();
}

bool TextureBench::SubmitTransition(const ResourceTransition& transition) noexcept {
    auto frame = device->BeginOffscreen(target, {});
    if (!frame) {
        return false;
    }

    frame.Value()->Transition(Span<const ResourceTransition>(&transition, 1));
    return device->EndFrame().IsOk();
}

void TextureBench::Release() noexcept {
    if (device == nullptr) {
        return;
    }

    if (!pipeline.IsNull()) {
        device->Retire(pipeline);
    }

    if (!target.IsNull()) {
        device->Retire(target);
    }
}

} // namespace sandbox
