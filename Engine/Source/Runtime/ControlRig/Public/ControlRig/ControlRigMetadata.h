#pragma once

#include <ControlRig/ControlRigValue.h>
#include <ControlRig/RigValueType.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 요소에 단 메타데이터 하나다(Docs/Design/ControlRig 7.7절).
ROCKS_STRUCT()
struct ControlRigMetadata {
    ROCKS_GENERATED_BODY()

    explicit ControlRigMetadata(Allocator& allocator) noexcept : value(allocator) {
    }

    // 요소 안에서 하나뿐이다.
    ROCKS_PROPERTY(Edit, Category = "Metadata") Name name;
    ROCKS_PROPERTY(Edit, Category = "Metadata") RigValueType type = RigValueType::Float;
    ROCKS_PROPERTY(Edit, Category = "Metadata") bool isArray = false;
    ROCKS_PROPERTY(Edit, Category = "Metadata") ControlRigValue value;
};

} // namespace rocks
