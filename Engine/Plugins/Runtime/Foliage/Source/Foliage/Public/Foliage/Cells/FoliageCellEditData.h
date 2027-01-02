#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageActorRef.h>
#include <Foliage/Cells/FoliageBaseRef.h>
#include <Foliage/Cells/FoliageEditBlock.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 칸 하나의 편집 데이터를 통째로 담은 것이다(Docs/Design/Foliage 11.6절). 묶음과 바닥의 번호를 다시
// 매기는 정리가 쓴다. 번호가 바뀌면 앞의 되돌리기 기록이 가리키는 곳이 틀려지므로, 칸을 고치지 않고
// 사본을 정리한 뒤 FoliageCellComponent::SwapEditData로 맞바꾼다.
//
// 사용 예:
//   FoliageCellEditData data;
//   if (cell.CopyEditData(data)) {
//       auto removed = data.RemoveUnused();
//       if (removed && removed.Value() != 0) { auto swapped = cell.SwapEditData(data); }
//   }
struct ROCKS_FOLIAGE_API FoliageCellEditData {
    // 인스턴스가 하나도 없는지다.
    bool IsEmpty() const noexcept;

    // 배열이 차지하는 byte다. 되돌리기 기록의 크기를 어림할 때 쓴다.
    usize ByteSize() const noexcept;

    // volumes에서 isGone이 참인 줄의 식생을 손으로 놓은 것(NoVolume)으로 바꾼다. 볼륨이 없어졌는데
    // 식생만 남은 때다. 다음 RemoveUnused가 그 줄을 뺀다. isGone은 volumes와 수가 같다.
    void ForgetVolumes(Span<const bool> isGone) noexcept;

    // 인스턴스가 없는 타입과 아무 인스턴스도 가리키지 않는 바닥과 볼륨을 빼고 번호를 다시 매긴다.
    // 뺀 타입의 다음 식생 번호도 사라진다. 뺀 줄의 수를 돌려준다. 오류(그대로다): 타입과
    // 묶음의 수가 다름 InvalidArgument, 할당 실패.
    Result<usize> RemoveUnused() noexcept;

    // FoliageCellComponent의 Types, Bases, Volumes, Actors, Blocks와 같다.
    Array<SoftObjectRef<FoliageType>> types{FoliageAllocator()};
    Array<FoliageBaseRef> bases{FoliageAllocator()};
    Array<SoftEntityId> volumes{FoliageAllocator()};
    Array<FoliageActorRef> actors{FoliageAllocator()};
    Array<FoliageEditBlock> blocks{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
