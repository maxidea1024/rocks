#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageBaseRef.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 닿은 면에 놓을 식생이 따라갈 바닥이다(Docs/Design/Foliage 9.5절). 칸에 적는 FoliageBaseRef는
// 칸의 Level을 기준으로 한 번호라, 칸을 정한 뒤 MakeFoliageBaseRef로 바꾼다.
struct FoliageSurfaceBase {
    // 바닥 컴포넌트다. null이면 바닥 없이 놓는다(FoliageInstance::NoBase).
    ObjectHandle component;
    // 바닥의 월드 변환이다. 식생 위에 놓을 때는 그 식생이 기억하는 변환이다. 바닥이 움직인 뒤
    // 식생을 맞추면 둘이 함께 옮겨진다.
    Transform worldTransform;
};

// base를 level의 칸이 적을 수 있는 값으로 바꾼다. level은 칸 Actor의 Level이다. 오류: base가
// 비었으면 InvalidArgument, World::MakeEntityRef의 오류, 할당 실패.
//
// 사용 예:
//   if (!hit.base.component.IsNull()) {
//       auto ref = MakeFoliageBaseRef(world, hit.base, level);
//       auto number = ref ? cell.FindOrAddBase(ref.Value()) : ...;
//   }
ROCKS_FOLIAGETOOLS_API Result<FoliageBaseRef>
MakeFoliageBaseRef(World& world, const FoliageSurfaceBase& base, ObjectHandle level) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
