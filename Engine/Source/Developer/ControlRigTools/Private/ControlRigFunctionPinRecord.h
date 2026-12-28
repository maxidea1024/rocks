#pragma once

#include "ControlRigTypeRecord.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

// 속성에 적힌 함수의 핀 하나(ControlRigFunctionPin)다. 글은 속성의 바이트를 가리킨다.
struct ControlRigFunctionPinRecord {
    Guid id;
    StringView name;
    ControlRigTypeRecord type;

    // 오류: 빈 id나 없는 타입 InvalidArgument, 속성의 오류.
    static Result<ControlRigFunctionPinRecord> Read(nodegraph::NodePropertyReader& pin) noexcept;
};

// owner의 ControlRigValue 필드를 읽어 numbers와 names를 채운다. 먼저 비운다. 글은 속성의 바이트를
// 가리킨다. 오류: 속성의 오류, 할당 실패.
Result<void> ReadControlRigValueField(nodegraph::NodePropertyReader& owner, StringView field,
                                      Array<double>& numbers, Array<StringView>& names) noexcept;

} // namespace rocks
