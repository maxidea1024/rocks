#include "TextureContents.h"

#include <Core/Hash/TypeHash.h>
#include <Graphics/Device.h>

namespace rocks::render {

uint64 TextureContents(const graphics::Device& device, const RenderHandleTable& handles,
                       Span<const RenderHandle> textures) noexcept {
    uint64 contents = 0;
    for (const RenderHandle texture : textures) {
        // 0은 없는 것, 1은 mip 수를 모르는 것이다.
        uint64 state = 0;
        contents = HashCombine(contents, static_cast<uint64>(texture.slot.index) << 32u |
                                             texture.slot.generation);
        if (!texture.IsNull()) {
            state = 1;
            if (auto resource = handles.Texture(texture)) {
                if (auto shape = device.GetTextureSubresources(resource.Value())) {
                    state += shape.Value().mipLevels;
                }
            }
        }

        contents = HashCombine(contents, state);
    }

    return contents;
}

} // namespace rocks::render
