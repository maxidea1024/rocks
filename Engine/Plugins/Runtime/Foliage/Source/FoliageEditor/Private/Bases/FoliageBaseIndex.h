#pragma once

#include "FoliageBaseCell.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <World/EntityRef.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 편집 World의 모든 칸과 바닥의 자리다(Docs/Design/Foliage 12.2절). Transaction을 열 때 맞춰 두고
// 닫을 때 견준다. 바닥을 찾는 것(이름을 따라 내려간다)이 느리므로, 표가 바뀐 칸만 다시 찾는다.
//
// 사용 예:
//   if (auto refreshed = index.Refresh(world); !refreshed) { return; }
//   for (const FoliageBaseCell& cell : index.Cells()) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageBaseIndex {
public:
    // 지금의 자리로 맞춘다. 오류: 할당 실패. 그러면 비어 있다.
    Result<void> Refresh(World& world) noexcept;

    void Clear() noexcept;

    Span<const FoliageBaseCell> Cells() const noexcept {
        return cells_.View();
    }

    // cell의 바닥 표 row에 적힌 컴포넌트를 이름으로 다시 찾는다. 없으면 null이다. 스크립트의 생성
    // 함수가 다시 만든 컴포넌트는 handle이 바뀌지만 이름은 같다.
    static Result<ObjectHandle> FindComponent(World& world, const FoliageBaseCell& cell,
                                              uint32 row) noexcept;

    // FindComponent와 같지만 표에 적힌 액터 대신 actor에서 같은 이름을 찾는다. actor는 살아 있지
    // 않아도 된다. 그러면 null이다.
    static Result<ObjectHandle> FindComponentIn(World& world, const FoliageBaseCell& cell,
                                                uint32 row, ObjectHandle actor) noexcept;

private:
    // row에 적힌 바닥이다. 표 밖이거나 비운 줄이면 entity가 0이다.
    static Result<EntityRef> ReadRef(World& world, const FoliageBaseCell& cell,
                                     uint32 row) noexcept;
    Result<void> RefreshCells(World& world) noexcept;
    Result<void> ReadBases(World& world, FoliageBaseCell& cell) noexcept;
    // base의 컴포넌트가 없으면 다시 찾고, 있으면 자리를 적는다.
    static Result<void> RefreshBase(World& world, const FoliageBaseCell& cell,
                                    FoliageBaseStart& base, bool hasNewActors) noexcept;

    // component가 바뀌었을 때 어느 지형의 것인지 적는다.
    static void ReadTerrain(World& world, FoliageBaseStart& base) noexcept;

    // 등록한 차례다.
    Array<FoliageBaseCell> cells_{FoliageAllocator()};
    // 마지막으로 본 World::SpawnedActorTotal이다. 그대로면 못 찾은 바닥을 다시 찾지 않는다.
    uint64 spawnedTotal_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
