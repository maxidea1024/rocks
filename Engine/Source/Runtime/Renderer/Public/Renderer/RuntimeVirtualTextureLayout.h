#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/RuntimeVirtualTextureValues.h>
#include <Renderer/VirtualTextureProducer.h>

namespace rocks::render {

// 런타임 가상 텍스처를 풀에 담는 방식이다. 한 가상 텍스처의 layer는 모두 같은 방식이다.
enum class RuntimeVirtualTextureCompression : uint8 {
    // 그린 값을 그대로 담는다.
    None,
    // 16 bit 색이다. 압축 셰이더 없이 그대로 복사한다.
    LowQuality,
    Bc,
    // ETC2와 EAC다.
    Etc,
};

// "Bc" 같은 진단 이름이다.
ROCKS_RENDERER_API const char*
RuntimeVirtualTextureCompressionName(RuntimeVirtualTextureCompression compression) noexcept;

struct RuntimeVirtualTextureLayout {
    VirtualTexturePoolLayout pool;
    RuntimeVirtualTextureCompression compression = RuntimeVirtualTextureCompression::None;

    bool operator==(const RuntimeVirtualTextureLayout&) const noexcept = default;
};

// 이 장치가 values를 담을 형식을 고른다(Docs/Design/VirtualTexture 2.4절의 표). BC를 쓸 수 없으면
// ETC2와 EAC, 둘 다 없으면 압축하지 않는다. values는 CheckRuntimeVirtualTexture를 지나야 한다.
//
// 사용 예:
//   const RuntimeVirtualTextureLayout layout = ChooseRuntimeVirtualTextureLayout(device, values);
//   auto texture = textures.Add(device, layout.pool, desc, frame);
ROCKS_RENDERER_API RuntimeVirtualTextureLayout ChooseRuntimeVirtualTextureLayout(
    const graphics::Device& device, const RuntimeVirtualTextureValues& values) noexcept;

// 높이와 변위를 그리는 16 bit 형식이다. 압축하지 않는 풀도 이 형식이다. R16Unorm에 그리지 못하는
// 장치는 R16Float이고 정밀도가 11 bit로 준다.
ROCKS_RENDERER_API graphics::PixelFormat
RuntimeVirtualTextureHeightFormat(const graphics::Device& device) noexcept;

// 모든 level의 모든 타일을 담는다면 드는 byte다(테두리 포함). 풀은 그 일부만 담는다. tiles는
// level 0의 타일 수다. 2^64를 넘으면 가장 큰 값이다.
ROCKS_RENDERER_API uint64 RuntimeVirtualTextureByteCount(const VirtualTexturePoolLayout& layout,
                                                         IntVec2 tiles, uint32 maxLevel) noexcept;

} // namespace rocks::render
