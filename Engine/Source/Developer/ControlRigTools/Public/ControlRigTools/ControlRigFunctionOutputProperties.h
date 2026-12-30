#pragma once

#include <ControlRigTools/ControlRigFunctionPin.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 함수가 결과를 내는 노드의 속성이다(Docs/Design/ControlRig 16.2절).
ROCKS_STRUCT()
struct ControlRigFunctionOutputProperties {
    ROCKS_GENERATED_BODY()

    explicit ControlRigFunctionOutputProperties(Allocator& allocator) noexcept
        : outputs(allocator) {
    }

    // ControlRigFunctionInputProperties의 것과 같아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Function") bool isPure = false;
    ROCKS_PROPERTY(Edit, Category = "Function") Array<ControlRigFunctionPin> outputs;
};

} // namespace rocks
