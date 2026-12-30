#pragma once

#include <Base/Guid.h>
#include <ControlRigTools/ControlRigFunctionPin.h>
#include <ControlRigTools/ControlRigVariableLink.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 함수를 부르는 노드의 속성이다(Docs/Design/ControlRig 16.5절).
ROCKS_STRUCT()
struct ControlRigCallFunctionProperties {
    ROCKS_GENERATED_BODY()

    explicit ControlRigCallFunctionProperties(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator), variables(allocator) {
    }

    // 함수가 든 rig 에셋의 id다. 비어 있으면 이 노드가 있는 에셋이다.
    ROCKS_PROPERTY() Guid rig;
    // 함수 그래프의 id다.
    ROCKS_PROPERTY() Guid function;
    // 아래 넷은 함수에서 마지막으로 가져온 것이다. 컴파일러는 함수의 지금 것을 쓴다.
    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() bool isPure = false;
    ROCKS_PROPERTY() Array<ControlRigFunctionPin> inputs;
    ROCKS_PROPERTY() Array<ControlRigFunctionPin> outputs;
    // rig가 다른 에셋일 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Function") Array<ControlRigVariableLink> variables;
};

} // namespace rocks
