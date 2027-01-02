#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashSet.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 모든 칸에서 volume(FoliageVolume)을 가리키는 볼륨 표의 줄을 out에 더한다. 식생의
// FoliageInstance::volume이 그 줄이면 이 볼륨이 심은 것이다. 오류: volume이 FoliageVolume이 아님
// InvalidArgument, World에 식생이 없음 DependencyFailed, 할당 실패.
//
// 사용 예:
//   HashSet<FoliageRowKey> rows(FoliageAllocator());
//   auto collected = CollectFoliageVolumeRows(world, volume, rows);
//   query.ignoredVolumes = &rows; // 이 볼륨의 나무는 없는 셈 친다
ROCKS_FOLIAGETOOLS_API Result<void> CollectFoliageVolumeRows(World& world, ObjectHandle volume,
                                                             HashSet<FoliageRowKey>& out) noexcept;

// volume(FoliageVolume)이 심은 식생이 하나라도 있는지다. 레벨을 읽지 못하면 거짓이다. 첫 그루를
// 찾으면 멈추고, 이 볼륨을 모르는 칸은 식생을 보지 않는다. 심은 것이 없고 손으로 칠한 것이 많으면
// 그것을 모두 본다. 프레임마다 물을 때는 답을 기억해 둔다.
ROCKS_FOLIAGETOOLS_API bool HasFoliageVolumePlants(World& world, ObjectHandle volume) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
