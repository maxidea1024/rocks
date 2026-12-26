#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <Tags/Tag.h>

namespace rocks {

// Sparks가 받는 자리의 입구다(Docs/Design/SmartObject 7.2절). C++는 SmartObjectEntranceResult를
// 쓴다.
ROCKS_STRUCT(ScriptType)
struct SmartObjectEntrance {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectEntrance(Allocator& allocator) noexcept : tags(allocator) {
    }

    // 월드에서 사용자가 설 위치와 방향이다.
    ROCKS_PROPERTY(ScriptReadOnly) Vec3d location;
    ROCKS_PROPERTY(ScriptReadOnly) Rotator<double> rotation;
    ROCKS_PROPERTY(ScriptReadOnly) tags::TagSet tags;
    ROCKS_PROPERTY(ScriptReadOnly) SmartObjectEntranceHandle entrance;
};

} // namespace rocks
