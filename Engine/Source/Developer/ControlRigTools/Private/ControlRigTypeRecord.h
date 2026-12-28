#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <ControlRigTools/ControlRigPinTypeTable.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

// 속성에 적힌 값의 타입이다. 변수, 상수, 함수의 핀이 같은 이름의 필드 셋에 적는다. 글은 속성의
// 바이트를 가리킨다.
struct ControlRigTypeRecord {
    RigValueType type = RigValueType::Float;
    bool isArray = false;
    // type이 Enum일 때만 뜻이 있다.
    StringView enumType;

    // 오류: 없는 타입 InvalidArgument, 속성의 오류.
    static Result<ControlRigTypeRecord> Read(nodegraph::NodePropertyReader& properties) noexcept;

    // 등록되지 않은 열거형이면 모르는 열거형의 번호다.
    nodegraph::PinTypeId PinType(const ControlRigPinTypeTable& types) const noexcept;

    bool IsSame(const ControlRigTypeRecord& other) const noexcept;
};

// 값 핀의 타입 type을 위의 필드 셋에 적는다. 오류: 할당 실패.
Result<void> WriteControlRigType(const ControlRigPinTypeTable& types, nodegraph::PinTypeId type,
                                 nodegraph::NodePropertyWriter& writer) noexcept;

// 타입이 type인 Constant 노드의 속성이다. 오류: 할당 실패.
Result<Array<uint8>> WriteControlRigConstant(const ControlRigPinTypeTable& types,
                                             nodegraph::PinTypeId type,
                                             Allocator& allocator) noexcept;

} // namespace rocks
