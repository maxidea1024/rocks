#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>

namespace rocks::render {

// 쌓은 텍스처에서 벽돌 층의 수다: SH 여섯, bent normal과 directional 그림자 하나다.
inline constexpr uint32 VolumeLightmapStackLayers = 7;
// 색인이 byte라 한 축에 놓을 수 있는 벽돌 수다.
inline constexpr uint32 VolumeLightmapMaxBricksPerAxis = 256;

// 볼륨 라이트맵 텍스처 두 장의 배치다(Docs/Design/Renderer 30.6.10절 RS7e4 — 결정 RL5·RL10).
//
// 쌓은 텍스처(RGBA8Unorm)는 z로 벽돌 층 일곱을 쌓고 그 뒤에 합친 색인을 둔다. ambient 텍스처의
// 크기는 층 하나와 같다. 벽돌 자리 s는 x, y, z 순으로 놓인다. 색인 구역은 칸을 x, y, z 순으로 펴서
// 텍스처의 가로, 세로, z 순으로 담는다.
struct ROCKS_RENDERER_API VolumeLightmapLayout {
    // 벽돌 한 변의 칸 수다(테두리 제외). 0이면 배치가 없다.
    uint32 brickSize = 0;
    // 축마다의 벽돌 수다.
    IntVec3 bricks;
    IntVec3 indirectionDimensions;

    bool operator==(const VolumeLightmapLayout&) const noexcept = default;

    bool IsEmpty() const noexcept {
        return brickSize == 0;
    }

    uint32 PaddedBrickSize() const noexcept {
        return brickSize + 1;
    }

    // 벽돌 자리 수다.
    uint32 Capacity() const noexcept {
        return static_cast<uint32>(bricks.x) * static_cast<uint32>(bricks.y) *
               static_cast<uint32>(bricks.z);
    }

    // 층 하나(ambient 텍스처 전체)의 texel 크기다.
    IntVec3 LayerSize() const noexcept {
        return bricks * static_cast<int32>(PaddedBrickSize());
    }

    uint64 IndirectionCells() const noexcept {
        return static_cast<uint64>(indirectionDimensions.x) *
               static_cast<uint64>(indirectionDimensions.y) *
               static_cast<uint64>(indirectionDimensions.z);
    }

    // 색인 구역의 첫 z와 깊이다.
    uint32 IndirectionFirstZ() const noexcept {
        return static_cast<uint32>(LayerSize().z) * VolumeLightmapStackLayers;
    }

    uint32 IndirectionDepth() const noexcept;

    // 쌓은 텍스처의 texel 크기다.
    IntVec3 StackSize() const noexcept {
        const IntVec3 layer = LayerSize();
        return IntVec3(layer.x, layer.y,
                       static_cast<int32>(IndirectionFirstZ() + IndirectionDepth()));
    }

    // 자리 slot(< Capacity)의 벽돌 좌표다.
    IntVec3 BrickOf(uint32 slot) const noexcept {
        const uint32 countX = static_cast<uint32>(bricks.x);
        const uint32 countY = static_cast<uint32>(bricks.y);
        return IntVec3(static_cast<int32>(slot % countX),
                       static_cast<int32>(slot / countX % countY),
                       static_cast<int32>(slot / (countX * countY)));
    }
};

// 벽돌 자리가 requiredBricks개 이상인 배치를 고른다. current가 비어 있지 않으면 거기서 늘린다
// (줄이지 않는다). textureSize3D는 장치의 3D 텍스처 한 변 상한이다.
//
// x와 y는 32에서 시작한다. 자리가 모자라면 z를 필요한 수와 지금의 1.5배 가운데 큰 값으로 늘리고,
// 그래도 모자라면 x와 y 가운데 작은 쪽을 두 배로 한다. 모두 장치 상한과 축마다 256개로 자른다.
//
// 오류: InvalidArgument(벽돌 크기나 색인 차원이 0), CapacityExceeded(상한 안에 들지 않음).
//
// 사용 예:
//   auto layout = render::GrowVolumeLightmapLayout(current, 4, dimensions, needed, 2048);
//   if (!layout) { ... 볼륨을 거부한다 ... }
ROCKS_RENDERER_API Result<VolumeLightmapLayout>
GrowVolumeLightmapLayout(const VolumeLightmapLayout& current, uint32 brickSize,
                         const IntVec3& indirectionDimensions, uint32 requiredBricks,
                         uint32 textureSize3D) noexcept;

} // namespace rocks::render
