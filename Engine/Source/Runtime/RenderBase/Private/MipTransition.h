#pragma once

#include <Core/Result.h>
#include <Graphics/Device.h>

namespace rocks::render {

// texture의 mip 하나(모든 slice)를 after로 바꾸는 전이다.
inline graphics::ResourceTransition MipTransition(graphics::TextureHandle texture, uint32 mip,
                                                  graphics::ResourceAccess after) noexcept {
    graphics::ResourceTransition transition;
    transition.texture = texture;
    transition.range.firstMip = mip;
    transition.range.mipCount = 1;
    transition.after = after;
    return transition;
}

// raster pass 밖에서 mip 하나를 셰이더 읽기로 바꾼다. 그리는 pass 안에서는 전이할 수 없다.
inline Result<void> MakeMipReadable(graphics::Device& device, graphics::TextureHandle texture,
                                    uint32 mip) noexcept {
    auto frame = device.BeginPass(graphics::PassDesc{});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    const graphics::ResourceTransition transition =
        MipTransition(texture, mip, graphics::ResourceAccess::SrvGraphics);
    frame.Value()->Transition(Span<const graphics::ResourceTransition>(&transition, 1));
    auto ended = device.EndFrame();
    return ended ? Result<void>::Success() : Result<void>::Failure(ended.Error());
}

} // namespace rocks::render
