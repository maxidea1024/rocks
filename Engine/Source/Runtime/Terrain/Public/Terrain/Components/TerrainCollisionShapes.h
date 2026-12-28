#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks {

struct TerrainCollisionData;

// 지형 충돌 데이터에서 만든 heightfield다(Docs/Design/Terrain 4.6절 2). 간격은 복잡 형상이
// collisionScale, 단순 형상이 collisionScale × collisionSizeQuads / simpleCollisionSizeQuads이고
// 높이 한 단위는 1/128이다. 에디터의 body와 쿠커가 같은 값을 쓰도록 한곳에서 만든다.
//
// 사용 예:
//   auto shapes = TerrainCollisionShapes::Make(data);   // data는 Validate를 지난 값이다
//   if (!shapes) { return Result<void>::Failure(shapes.Error()); }
struct ROCKS_TERRAIN_API TerrainCollisionShapes {
    SharedPtr<HeightfieldData> complex;
    // 단순 형상을 따로 두지 않으면 null이다.
    SharedPtr<HeightfieldData> simple;

    // 오류: 할당 실패.
    static Result<TerrainCollisionShapes> Make(const TerrainCollisionData& data) noexcept;

    // 단순 질의가 쓰는 형상 하나만 만든다(단순 형상, 따로 없으면 복잡 형상 — 내비 형상 4.5절).
    // 오류: 할당 실패.
    static Result<SharedPtr<HeightfieldData>>
    MakeForSimpleQuery(const TerrainCollisionData& data) noexcept;
};

} // namespace rocks
