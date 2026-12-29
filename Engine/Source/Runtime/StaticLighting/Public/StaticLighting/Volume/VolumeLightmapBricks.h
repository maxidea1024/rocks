#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <StaticLighting/Volume/VolumeLightmapFineBrick.h>
#include <StaticLighting/Volume/VolumeLightmapView.h>

namespace rocks {

// 바탕 볼륨(주 Level의 볼륨 — 색인을 가진 것)의 벽돌이다. 번호는 VolumeBrickAtlas.h의 것이고, 단계
// 내림차순에 같은 단계 안에서는 칸 z, y, x 순이다(Docs/Design/Ignis 9.5.2·14.17.7절).
struct VolumeLightmapBricks {
    // coarseIndirection의 칸에서 벽돌이 덮는 칸 수의 자리와, 벽돌 번호의 mask다.
    static constexpr uint32 CellsShift = 24;
    static constexpr uint32 NumberMask = (1u << CellsShift) - 1;

    explicit VolumeLightmapBricks(Allocator& allocator) noexcept
        : coarseIndirection(allocator), fine(allocator) {
    }

    // 0번부터 coarseCount - 1번까지가 거친 벽돌이다.
    uint32 coarseCount = 0;
    // 거친 벽돌만으로 다시 만든 색인이다. 고운 벽돌이 덮던 칸은 그 부모를 가리킨다. 칸마다 아래 24
    // bit가 벽돌 번호, 위 8 bit가 덮는 칸 수다.
    Array<uint32> coarseIndirection;
    // 고운 벽돌이다. 칸(z, y, x) 순이고 번호는 coarseCount부터 하나씩 는다.
    Array<VolumeLightmapFineBrick> fine;
};

// base의 색인에서 벽돌을 되찾아 out에 둔다(앞의 내용은 버린다). 거친 벽돌은 고운 벽돌이 모두 덮어
// 색인에 나오지 않는 것도 찾는다. 단계 1 벽돌은 자기가 덮는 칸 가운데 하나라도 자기나 고운 벽돌을
// 가리키면 있다. 색인에 보이는 번호를 모두 벽돌의 순서에서 센 번호와 견준다.
//
// base에서 색인과 두 차원과 brickSize만 읽는다. World와 파일을 쓰지 않으므로 아무 스레드에서나
// 부른다. 시간은 칸 수에 비례한다.
//
// 오류: 벽돌이 없는 볼륨이거나 색인이 위 규칙에 어긋남 CorruptData, 할당 실패. 실패하면 out은 빈다.
//
// 사용 예:
//   VolumeLightmapBricks bricks(allocator);
//   if (auto listed = ListVolumeLightmapBricks(view, bricks); !listed) { … }
ROCKS_STATICLIGHTING_API Result<void> ListVolumeLightmapBricks(const VolumeLightmapView& base,
                                                               VolumeLightmapBricks& out) noexcept;

} // namespace rocks
