#pragma once

#include <Base/Types.h>
#include <ControlRigTools/ControlRigEnum.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphSchema.h>

namespace rocks {

// rig 문서의 핀 타입 표다. 고정된 타입 뒤에 열거형이 더한 차례로 온다. 한 번 더한 열거형의 번호는
// 바뀌지 않는다.
//
// 스레드: AddEnum은 노드를 등록하는 스레드에서 한다. 읽기는 그 사이에 여러 스레드에서 해도 된다.
class ROCKS_CONTROLRIGTOOLS_API ControlRigPinTypeTable {
public:
    explicit ControlRigPinTypeTable(Allocator& allocator) noexcept;

    ControlRigPinTypeTable(const ControlRigPinTypeTable&) = delete;
    ControlRigPinTypeTable& operator=(const ControlRigPinTypeTable&) = delete;

    // 열거형을 더한다. 이름이 같은 것이 있으면 값의 목록만 새 것으로 바꾼다. 실패하면 표는
    // 그대로다. 오류: 할당 실패.
    Result<void> AddEnum(const EnumSchema& schema) noexcept;

    // 이름이 name인 열거형의 핀 타입이다. 없으면 모르는 열거형의 번호다.
    nodegraph::PinTypeId FindEnum(StringView name, bool isArray) const noexcept;

    // 핀 타입의 열거형이다. 열거형이 아니거나 모르는 열거형이면 nullptr이다. 다음 AddEnum까지
    // 유효하다.
    const ControlRigEnum* Enum(nodegraph::PinTypeId type) const noexcept;

    const nodegraph::PinTypeTable& Table() const noexcept {
        return table_;
    }

    // 변수와 분기가 고를 수 있는 열거형이다.
    Span<const UniquePtr<ControlRigEnum>> Enums() const noexcept {
        return enums_.View();
    }

private:
    Array<UniquePtr<ControlRigEnum>> enums_;
    // 열거형이 있을 때만 쓴다. 고정된 타입까지 모두 들어 있다.
    Array<nodegraph::PinTypeInfo> infos_;
    nodegraph::PinTypeTable table_;
};

} // namespace rocks
