#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이름이 같은 본에 원본의 pose를 그대로 복사하는 step의 설정이다(Docs/Design/PoseRetarget 4.3절 —
// UE FIKRetargetCopyBasePoseOpSettings). 두 뼈대에서 본의 이름과 축이 같은 부분에 쓴다.
ROCKS_STRUCT()
struct CopySourcePoseSettings {
    ROCKS_GENERATED_BODY()

    explicit CopySourcePoseSettings(Allocator& allocator) noexcept : excludedBones(allocator) {
    }

    // 이 대상 본과 아래의 본에 복사한다. 비우면 모든 본이다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Name startBone;
    // 이 본들과 아래의 본은 복사하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Array<Name> excludedBones;
};

} // namespace rocks
