#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigControl.h>
#include <ControlRig/ControlRigElement.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigValueType.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 모듈 rig 하나에서 조립 rig가 쓰는 자료다(Docs/Design/ControlRig 18.6절). 만든 뒤 바꾸지 않으며,
// 이 rig를 쓰는 모듈들이 함께 쓴다.
struct ROCKS_CONTROLRIG_API ControlRigModuleRig {
    static constexpr uint32 NoIndex = NumericLimits<uint32>::Max();

    struct Variable {
        Name name;
        RigValueType type = RigValueType::Float;
        bool isArray = false;
        bool isPublic = false;
        // 편집기의 검사에서만 있다. 실행 프로그램에는 열거형의 이름이 없다.
        Name enumType;
    };

    struct Connector {
        Name name;
        bool isOptional = false;
        bool isArray = false;
        bool isAfterConstruction = false;
    };

    explicit ControlRigModuleRig(Allocator& allocator) noexcept
        : variables(allocator), connectors(allocator), elements(allocator), controls(allocator) {
    }

    // 없으면 NoIndex다.
    uint32 FindVariable(Name name) const noexcept;
    uint32 FindConnector(Name name) const noexcept;

    AssetId asset;
    // 편집기의 검사에서는 비어 있다.
    SharedPtr<const RigProgram> program;
    // 프로그램의 변수와 번호가 같다.
    Array<Variable> variables;
    Array<Connector> connectors;
    // 스켈레톤에서 가져온 것은 뺐다. 이름은 짧은 이름이다.
    Array<ControlRigElement> elements;
    Array<ControlRigControl> controls;
};

} // namespace rocks
