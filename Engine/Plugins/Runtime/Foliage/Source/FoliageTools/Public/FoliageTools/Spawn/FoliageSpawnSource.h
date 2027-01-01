#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>
#include <FoliageTools/Spawn/FoliageSpawnTypeValues.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliageSpawner;

// 뿌리는 데 쓰는 에셋을 읽어 주는 곳이다(Docs/Design/Foliage 13.8절). 편집기는 편집 창에서 고치고
// 저장하지 않은 값을 답한다. 세 함수 모두 아직 읽는 중이면 NotReady이고, 부르는 쪽이 다음 프레임에
// 다시 묻는다. 그 밖의 오류는 그 에셋으로는 뿌릴 수 없다는 뜻이다.
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageSpawnSource {
public:
    virtual ~FoliageSpawnSource() = default;

    // spawner의 값과, 거기 적힌 종류를 types 뒤에 더한다. 빈 칸도 그대로 더한다.
    virtual Result<FoliageSpawnPlan>
    ReadSpawner(const SoftObjectRef<FoliageSpawner>& spawner,
                Array<SoftObjectRef<FoliageType>>& types) noexcept = 0;

    // type의 퍼지는 값이다.
    virtual Result<FoliageSpawnTypeValues>
    ReadValues(const SoftObjectRef<FoliageType>& type) noexcept = 0;

    // type의 놓는 규칙과 모양이다.
    virtual Result<FoliagePaintType> ReadPaint(const SoftObjectRef<FoliageType>& type) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
