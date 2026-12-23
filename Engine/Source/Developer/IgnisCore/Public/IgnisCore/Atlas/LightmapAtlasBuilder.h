#pragma once

#include <Core/Error.h>
#include <IgnisCore/Atlas/LightmapAtlasImages.h>
#include <IgnisCore/Atlas/LightmapAtlasPlacement.h>
#include <IgnisCore/Lightmap/BakedAllocation.h>

namespace rocks::ignis {

// 할당들의 texel을 atlas 하나에 옮기고 mip을 만든다(Docs/Design/Ignis 14.15.9절).
//
// 스레드: 한 스레드가 쓴다. atlas가 다르면 함께 만들어도 된다.
//
// 예:
//   LightmapAtlasBuilder builder(layout.atlases[atlas], allocator);
//   ErrorCode error = builder.Prepare();
//   // atlas에 놓인 할당마다
//   error = builder.Add(baked, layout.placements[allocation]);
//   error = builder.Finish();
//   Publish(builder.Images());
class LightmapAtlasBuilder {
public:
    LightmapAtlasBuilder(const LightmapAtlasSize& size, Allocator& allocator) noexcept
        : allocator_(allocator), images_(allocator), lightmapMapped_(allocator),
          shadowMapped_(allocator) {
        images_.size = size;
    }

    // 그림의 자리를 잡는다. 한 번 부른다. 실패: OutOfMemory.
    ROCKS_IGNISCORE_API ErrorCode Prepare() noexcept;

    // 할당을 자리에 옮긴다. 덮이지 않은 texel은 옮기지 않는다.
    //
    // 실패: InvalidArgument(atlas 밖으로 나가거나 atlas에 없는 층을 가짐). 실패하면 아무것도 옮기지
    // 않는다.
    ROCKS_IGNISCORE_API ErrorCode Add(const BakedAllocation& baked,
                                      const LightmapAtlasPlacement& placement) noexcept;

    // 다 옮긴 뒤 mip을 만들고 빈 texel을 채운다. 한 번 부른다. 실패: OutOfMemory.
    ROCKS_IGNISCORE_API ErrorCode Finish() noexcept;

    LightmapAtlasImages& Images() noexcept {
        return images_;
    }

private:
    void CopyLightmap(const BakedAllocation& baked, usize source, usize target) noexcept;
    void CopyShadow(const BakedAllocation& baked, usize source, usize target) noexcept;
    // 위아래로 나눈 계수 텍스처의 아래 절반이 시작하는 texel이다.
    usize LowerHalf() const noexcept;

    Allocator& allocator_;
    LightmapAtlasImages images_;
    // atlas의 texel마다, 그림자는 byte마다 덮였으면 1이다.
    Array<uint8> lightmapMapped_;
    Array<uint8> shadowMapped_;
};

} // namespace rocks::ignis
