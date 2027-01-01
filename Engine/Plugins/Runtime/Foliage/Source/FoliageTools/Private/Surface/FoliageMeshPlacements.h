#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <FoliageTools/Surface/FoliageSurfaceItem.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 정적 메시 하나를 놓은 곳 하나다. 인스턴스 컴포넌트면 인스턴스마다 하나다.
struct FoliageMeshPlacement {
    FoliageSurfaceItem item;
    Mat4d toWorld;
};

// component가 메시를 놓은 곳을 out에 담는다(먼저 비운다). 오류: 정적 메시 컴포넌트가 아님, 할당
// 실패.
Result<void> ListFoliagePlacements(World& world, ObjectHandle component,
                                   Array<FoliageMeshPlacement>& out) noexcept;

} // namespace rocks
