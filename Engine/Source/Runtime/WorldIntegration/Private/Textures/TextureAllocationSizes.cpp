#include <Core/Hash/TypeHash.h>
#include <Graphics/Device.h>
#include <WorldIntegration/Textures/TextureAllocationSizes.h>

namespace rocks {

uint64 TextureAllocationSizes::KeyHash::operator()(const Key& key) const noexcept {
    uint64 hash = (static_cast<uint64>(key.width) << 32) | key.height;
    hash = HashCombine(hash, (static_cast<uint64>(key.depth) << 32) | key.arraySize);
    hash = HashCombine(hash, (static_cast<uint64>(key.mipLevels) << 32) | key.sampleCount);
    hash = HashCombine(hash, static_cast<uint64>(key.format));
    return HashCombine(hash,
                       (static_cast<uint64>(key.dimension) << 32) | static_cast<uint64>(key.usage));
}

TextureAllocationSizes::TextureAllocationSizes(Allocator& allocator,
                                               const graphics::Device& device) noexcept
    : device_(device), sizes_(allocator) {
}

uint64 TextureAllocationSizes::BytesOf(const graphics::TextureDesc& desc) noexcept {
    const Key key{.dimension = desc.dimension,
                  .format = desc.format,
                  .usage = desc.usage,
                  .width = desc.width,
                  .height = desc.height,
                  .depth = desc.depth,
                  .arraySize = desc.arraySize,
                  .mipLevels = desc.mipLevels,
                  .sampleCount = desc.sampleCount};
    if (const uint64* known = sizes_.Find(key)) {
        return *known;
    }

    const Result<uint64> asked = device_.TextureAllocationBytes(desc);
    const uint64 bytes = asked ? asked.Value() : 0;
    // 적어 두지 못하면 다음에 다시 묻는다.
    (void)sizes_.Insert(key, bytes);
    return bytes;
}

} // namespace rocks
