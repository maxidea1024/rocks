#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/VirtualTextureSystem.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class RenderGraph;

// 페이지 하나가 가질 수 있는 layer의 수다.
inline constexpr uint32 VirtualTextureMaxLayers = 3;

// 타일의 모양이다. 모양이 같은 가상 텍스처는 풀 하나를 함께 쓴다(Docs/Design/VirtualTexture 3.2절).
struct VirtualTexturePoolLayout {
    // 테두리를 뺀 타일의 한 변과, 한쪽 테두리다(texel). 압축 형식이면 테두리를 더한 크기가 블록의
    // 배수다.
    uint32 tileSize = 128;
    uint32 border = 4;
    uint32 layerCount = 0;
    graphics::PixelFormat layers[VirtualTextureMaxLayers] = {};

    // 풀에서 타일 사이의 간격이다.
    constexpr uint32 PaddedTileSize() const noexcept {
        return tileSize + border * 2;
    }

    bool operator==(const VirtualTexturePoolLayout&) const noexcept = default;
};

// 생산자가 타일을 그릴 때 받는 것이다.
struct VirtualTextureProduceContext {
    RenderGraph& graph;
    graphics::Device& device;
    const VirtualTexturePoolLayout& layout;
    // 풀의 layer 텍스처다(layout.layerCount개). 복사로만 채운다(AddCopyTextureRegionPass).
    Span<const GraphTexture> layers;
    uint32 poolColumns = 1;
    uint64 frame = 0;

    // 테두리를 포함한 타일의 왼쪽 위 texel이다. 한 변은 layout.PaddedTileSize()다.
    IntVec2 TileOrigin(uint32 tile) const noexcept {
        const int32 stride = static_cast<int32>(layout.PaddedTileSize());
        return IntVec2(static_cast<int32>(tile % poolColumns) * stride,
                       static_cast<int32>(tile / poolColumns) * stride);
    }
};

// 가상 텍스처의 빈 타일을 채우는 쪽이다(Docs/Design/VirtualTexture 3.5절 — UE
// IVirtualTexture·IVirtualTextureFinalizer).
//
// 사용 예:
//   class NoiseProducer final : public VirtualTextureProducer {
//       bool Prepare(const VirtualTexturePage&) noexcept override { return true; }
//       Result<void> Produce(const VirtualTextureProduceContext& context,
//                            Span<const VirtualTexturePageTarget> pages) noexcept override {
//           // pages를 중간 텍스처에 그린 뒤 context.TileOrigin(pages[i].tile)로 복사한다.
//       }
//   };
//   desc.producer = &producer;
//
// 스레드: 렌더 lane 전용이다.
class VirtualTextureProducer {
public:
    // 이 페이지를 지금 그릴 수 있는지다. 자리를 잡기 전에 부른다. 거짓이면 다음 프레임에 다시
    // 묻는다. 한 프레임에 같은 페이지를 여러 번 물을 수 있다.
    virtual bool Prepare(const VirtualTexturePage& page) noexcept = 0;

    // 고른 페이지를 그려 풀의 정해진 타일에 복사한다. 페이지의 내용은 타일의 안쪽이고, 테두리에는
    // 이웃의 내용이 이어진다. 오류를 돌려주면 그 그래프 전체가 실패한다.
    virtual Result<void> Produce(const VirtualTextureProduceContext& context,
                                 Span<const VirtualTexturePageTarget> pages) noexcept = 0;

protected:
    ~VirtualTextureProducer() = default;
};

} // namespace rocks::render
