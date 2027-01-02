#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageCellEditData.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageChangeSink;
class World;

// 칸 하나와 그 칸의 편집 데이터와 맞바꿀 것이다.
struct FoliageCellSwap {
    // FoliageCellComponent다.
    ObjectHandle cell;
    FoliageCellEditData data;
};

// 식생 정리에서 할 일이다(Docs/Design/Foliage 11.6절 — 명령 Foliage: Clean Up). 하는 쪽은 swaps의
// 칸을 SwapFoliageCell로 맞바꾸고, 그다음 emptyActors를 지운다. 되돌리기는 거꾸로 하며 swaps를 같은
// 함수로 다시 맞바꾼다. 묶음, 바닥, 볼륨의 번호가 바뀌므로 고른 식생의 집합은 비운다.
struct FoliageCleanup {
    bool IsEmpty() const noexcept {
        return swaps.IsEmpty() && emptyActors.IsEmpty();
    }

    // swaps의 데이터가 차지하는 byte다. 되돌리기의 한도와 견준다.
    ROCKS_FOLIAGETOOLS_API usize ByteSize() const noexcept;

    Array<FoliageCellSwap> swaps{FoliageAllocator()};
    // 식생이 하나도 없는 칸 Actor다.
    Array<ObjectHandle> emptyActors{FoliageAllocator()};
    // 뺀 종류, 바닥, 볼륨의 줄 수다.
    usize removedRows = 0;
};

// 고칠 수 있는 레벨의 칸을 모두 보고 할 일을 만든다. 아무것도 바꾸지 않는다. 획이 열려 있을 때
// 부르지 않는다. 없어진 볼륨이 심은 식생은 손으로 놓은 것으로 바꾼다. 오류: World에 식생이 없음
// DependencyFailed, 할당 실패.
//
// 사용 예:
//   auto cleanup = PlanFoliageCleanup(world, sink);
//   if (cleanup && !cleanup.Value().IsEmpty()) {
//       for (FoliageCellSwap& swap : cleanup.Value().swaps) { auto done = SwapFoliageCell(world,
//       swap); }
//   }
ROCKS_FOLIAGETOOLS_API Result<FoliageCleanup> PlanFoliageCleanup(World& world,
                                                                 FoliageChangeSink& sink) noexcept;

// 칸의 편집 데이터를 swap의 것과 맞바꾼다. 두 번 부르면 처음과 같다. 오류(그대로다): 칸이 없음,
// FoliageCellComponent::SwapEditData의 오류.
ROCKS_FOLIAGETOOLS_API Result<void> SwapFoliageCell(World& world, FoliageCellSwap& swap) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
