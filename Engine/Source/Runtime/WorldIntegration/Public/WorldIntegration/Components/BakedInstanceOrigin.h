#pragma once

#include <Base/Compiler.h>
#include <Core/Hash/ContentHash.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeInstanceGroup.h>

namespace rocks {

// InstancedStaticMeshComponent의 인스턴스를 구운 조명에서 찾을 자리다(Docs/Design/Ignis
// 14.8.12절). 저장하지 않는다.
//
// 저장한 인스턴스를 그대로 그리는 컴포넌트는 쓸 필요가 없다. 다른 컴포넌트가 저장한 인스턴스를
// 대신 그리는 것(식생 칸의 표시 컴포넌트)만 쓴다.
//
// 사용 예:
//   BakedInstanceOrigin origin;
//   origin.component = cell;
//   origin.group = LightBakeInstanceGroup{treeType.value, piece.part, 0, duplicate};
//   display.SetBakedOrigin(origin);
struct BakedInstanceOrigin {
    // 인스턴스를 저장한 컴포넌트다. 비어 있으면 그리는 컴포넌트 자신이고 아래 값은 쓰지 않는다.
    ObjectHandle component;
    LightBakeInstanceGroup group;
#if ROCKS_WITH_EDITOR_DATA
    // 묶음이 놓인 자리 전부의 해시다(SavedInstanceGroup::placedHash와 같은 값). 비어 있으면 아직
    // 바뀌는 중이라 구운 것으로 보지 않는다.
    ContentHash placedHash;
#endif
};

} // namespace rocks
