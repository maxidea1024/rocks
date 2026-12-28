#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderVolumeLightmapDesc.h>

namespace sandbox {

// 볼륨 라이트맵 GPU self-test의 무늬 볼륨이다. texel 값이 볼륨·벽돌·층마다 달라 자리나 층이 바뀌면
// 드러난다.
//
// 사용 예:
//   VolumeLightmapTestVolume base(allocator);
//   if (base.BuildBase(seed, IntVec3(16, 16, 8), 1)) { changes = {id, base.Desc()}; }
class VolumeLightmapTestVolume {
public:
    // 층의 수다: SH 여섯, bent normal과 directional 그림자다.
    static constexpr rocks::uint32 ColorLayerCount =
        rocks::render::RenderVolumeLightmapShLayerCount + 1;
    // 바탕의 벽돌 하나가 한 축에서 덮는 칸 수다.
    static constexpr rocks::int32 BaseBrickCells = 2;

    explicit VolumeLightmapTestVolume(rocks::Allocator& allocator) noexcept;

    // 크기 BaseBrickCells 벽돌로 모두 덮은 바탕이다(cells는 짝수). 할당에 실패하면 거짓이다.
    bool BuildBase(rocks::uint32 seed, const rocks::IntVec3& cells,
                   rocks::int32 brickSize) noexcept;

    // x, y, z 순으로 firstCell번째 칸부터 bricks칸을 덮는 조각이다. bent normal과 그림자 층이 없다.
    bool BuildPart(rocks::uint32 seed, const rocks::IntVec3& cells, rocks::int32 brickSize,
                   rocks::uint32 firstCell, rocks::uint32 bricks) noexcept;

    // 상태는 이 객체의 Status()에 게시된다. 이 객체보다 오래 쓰지 않는다.
    rocks::render::RenderVolumeLightmapDesc Desc() noexcept;

    const rocks::render::RenderVolumeLightmapStatus& Status() const noexcept {
        return status_;
    }

    const rocks::IntVec3& Cells() const noexcept {
        return cells_;
    }

    rocks::uint32 BrickCount() const noexcept {
        return brickCount_;
    }

    // 칸을 덮는 벽돌의 번호다. 덮지 않으면 -1이다.
    rocks::int32 BrickAt(const rocks::IntVec3& cell) const noexcept;

    // 벽돌이 한 축에서 덮는 칸 수다.
    rocks::uint32 BrickCells() const noexcept {
        return isBase_ ? static_cast<rocks::uint32>(BaseBrickCells) : 1u;
    }

    // 벽돌 brick의 texel(0 … (brickSize + 1)³ − 1, x가 가장 빠르다)이 GPU에 있어야 하는 값이다.
    rocks::Vec3 AmbientOf(rocks::uint32 brick, rocks::uint32 texel) const noexcept;
    // RGBA 순서의 byte 넷이다(r이 아래 byte).
    rocks::uint32 ColorOf(rocks::uint32 brick, rocks::uint32 texel,
                          rocks::uint32 layer) const noexcept;

private:
    bool Fill(rocks::uint32 seed, const rocks::IntVec3& cells, rocks::int32 brickSize,
              rocks::uint32 bricks) noexcept;
    rocks::usize AtlasTexel(rocks::uint32 brick, rocks::uint32 texel) const noexcept;

    rocks::uint32 seed_ = 0;
    rocks::IntVec3 cells_;
    rocks::IntVec3 atlas_;
    rocks::int32 brickSize_ = 0;
    rocks::uint32 brickCount_ = 0;
    rocks::uint32 firstCell_ = 0;
    bool isBase_ = false;
    rocks::Array<rocks::uint8> indirection_;
    rocks::Array<rocks::IntVec3> positions_;
    rocks::Array<rocks::uint8> ambient_;
    // 색 층을 이어 붙인 byte다.
    rocks::Array<rocks::uint8> colors_;
    rocks::Array<rocks::uint8> shadowing_;
    rocks::render::RenderVolumeLightmapStatus status_;
};

} // namespace sandbox
