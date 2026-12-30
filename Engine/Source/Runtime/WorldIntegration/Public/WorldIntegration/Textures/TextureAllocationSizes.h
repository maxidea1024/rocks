#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/DeviceTypes.h>

namespace rocks::graphics {
class Device;
} // namespace rocks::graphics

namespace rocks {

// 텍스처 설정마다 장치가 할당하는 크기를 기억한다(Docs/Design/TextureStreaming 5.10.1절). 같은
// 크기와 형식의 텍스처가 많고, 묻는 일은 드라이버를 부른다.
//
//   TextureAllocationSizes sizes(allocator, device);
//   const uint64 bytes = sizes.BytesOf(desc);
//   const uint64 counted = bytes != 0 ? bytes : graphics::TextureDataBytes(desc);
//
// 한 스레드에서 쓴다. device는 이 값보다 오래 산다.
class ROCKS_WORLDINTEGRATION_API TextureAllocationSizes {
public:
    TextureAllocationSizes(Allocator& allocator, const graphics::Device& device) noexcept;

    // desc로 만든 텍스처가 차지할 바이트다. 장치가 답할 수 없거나(D3D11, OpenGL ES) 만들 수 없는
    // 설정이면 0이다. 샘플러와 내용을 채우는 방법(deferredContents, isStreamed)은 답을 바꾸지
    // 않는다.
    uint64 BytesOf(const graphics::TextureDesc& desc) noexcept;

private:
    struct Key {
        graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
        graphics::PixelFormat format = graphics::PixelFormat::Unknown;
        graphics::TextureUsage usage = graphics::TextureUsage::None;
        uint32 width = 0;
        uint32 height = 0;
        uint32 depth = 0;
        uint32 arraySize = 0;
        uint32 mipLevels = 0;
        uint32 sampleCount = 0;

        friend constexpr bool operator==(const Key&, const Key&) noexcept = default;
    };

    struct KeyHash {
        uint64 operator()(const Key& key) const noexcept;
    };

    const graphics::Device& device_;
    HashMap<Key, uint64, KeyHash> sizes_;
};

} // namespace rocks
