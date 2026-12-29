#pragma once

#include <ControlRigTools/ControlRigTypeRecord.h>

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

// 함수의 핀을 노드의 속성에서 읽고 속성에 적는다(Docs/Design/ControlRig 16.2절). 편집 명령,
// 컴파일러, 함수를 만드는 임포터가 함께 쓴다.

// 속성에 적힌 함수의 핀 하나(ControlRigFunctionPin)다. 글은 속성의 바이트를 가리킨다.
struct ROCKS_CONTROLRIGTOOLS_API ControlRigFunctionPinRecord {
    Guid id;
    StringView name;
    ControlRigTypeRecord type;

    // 오류: 빈 id나 없는 타입 InvalidArgument, 속성의 오류.
    static Result<ControlRigFunctionPinRecord> Read(nodegraph::NodePropertyReader& pin) noexcept;
};

// owner의 ControlRigValue 필드를 읽어 numbers와 names를 채운다. 먼저 비운다. 글은 속성의 바이트를
// 가리킨다. 오류: 속성의 오류, 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<void>
ReadControlRigValueField(nodegraph::NodePropertyReader& owner, StringView field,
                         Array<double>& numbers, Array<StringView>& names) noexcept;

// 노드의 속성 properties의 배열 field에 적힌 핀들을 out의 끝에 더한다. 글은 properties를 가리킨다.
// defaults가 있으면 핀마다 기본값(ControlRigValue Record)을 더한다. 적지 않은 값도 Record다.
//
// 오류: 읽을 수 없는 속성, 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<void>
ReadControlRigFunctionPins(const TypeSchema& schema, Span<const uint8> properties, StringView field,
                           Array<ControlRigFunctionPinRecord>& out,
                           Array<Array<uint8>>* defaults = nullptr) noexcept;

// 함수의 핀 하나의 Record다. value는 기본값의 Record이고 비워도 된다. 오류: 할당 실패.
//
// 사용 예:
//   auto pin = WriteControlRigFunctionPin(catalog.PinTypes(), id, "Weight", type, {}, allocator);
//   writer.WriteRecordArray("inputs", GeneratedType<ControlRigFunctionPin>::Schema(), records);
ROCKS_CONTROLRIGTOOLS_API Result<Array<uint8>>
WriteControlRigFunctionPin(const ControlRigPinTypeTable& types, Guid id, StringView name,
                           nodegraph::PinTypeId type, Span<const uint8> value,
                           Allocator& allocator) noexcept;

} // namespace rocks
