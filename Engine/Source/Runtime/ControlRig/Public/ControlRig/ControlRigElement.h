#pragma once

#include <Base/Compiler.h>
#include <ControlRig/ControlRigMetadata.h>
#include <ControlRig/ControlRigParent.h>
#include <ControlRig/RigElementKind.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 에셋에 적은 rig 요소 하나다(Docs/Design/ControlRig 8.1절). 컨트롤이면 이름이 같은
// ControlRigControl이 하나 있어야 한다.
ROCKS_STRUCT()
struct ControlRigElement {
    ROCKS_GENERATED_BODY()

    explicit ControlRigElement(Allocator& allocator) noexcept
        : parents(allocator), tags(allocator), metadata(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Element") RigElementKind kind = RigElementKind::Bone;
    // 종류 안에서 하나뿐이다.
    ROCKS_PROPERTY(Edit, Category = "Element") Name name;
    // 본은 하나까지이고 커브는 없다. 목록의 뒤에 있는 요소여도 된다. 비어 있으면 rig의 원점을
    // 따른다.
    ROCKS_PROPERTY(Edit, Category = "Element", MaxElements = 255) Array<ControlRigParent> parents;
    // 부모 기준이다. 본과 피벗의 처음 자세이고, 컨트롤은 값이 0일 때의 자리다. 커브는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Element") Transform3d transform;
    ROCKS_PROPERTY(Edit, Category = "Element") Array<Name> tags;
    ROCKS_PROPERTY(Edit, Category = "Element") Array<ControlRigMetadata> metadata;

#if ROCKS_WITH_EDITOR_DATA
    // 스켈레톤에서 가져온 본이다. 다시 가져올 때 바뀌거나 빠진다.
    ROCKS_PROPERTY(EditorOnly) bool isFromSkeleton = false;
#endif
};

} // namespace rocks
