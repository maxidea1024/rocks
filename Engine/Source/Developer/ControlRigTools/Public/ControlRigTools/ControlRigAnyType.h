#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

// Any 핀의 타입을 구한 결과다.
enum class ControlRigAnyStatus : uint8 {
    Resolved,
    // 타입을 정할 연결이 없다.
    Unknown,
    // 이어진 타입들을 모두 받을 수 있는 타입이 없다.
    Conflict
};

// Any 핀끼리 이어져 타입을 함께 쓰는 노드의 묶음과 그 타입이다(Docs/Design/ControlRig 8.6절).
struct ControlRigAnyType {
    struct Member {
        Guid node;
        // 배열이 아닌 Any 핀에 배열이 흐르는지다. 배열도 받는 노드(If, Select)만 참일 수 있다.
        bool isArray = false;
        // isArray가 정해졌는지다.
        bool isArrayKnown = false;
    };

    explicit ControlRigAnyType(Allocator& allocator) noexcept : members(allocator) {
    }

    // node의 Any 핀의 타입이다. pinType은 문서의 Any 핀 타입이다. Resolved가 아니면
    // UnresolvedPinType이다.
    nodegraph::PinTypeId PinType(Guid node, nodegraph::PinTypeId pinType) const noexcept;

    ControlRigAnyStatus status = ControlRigAnyStatus::Unknown;
    // 원소의 타입이다. 배열이 아닌 타입 번호다.
    nodegraph::PinTypeId element = nodegraph::UnresolvedPinType;
    Array<Member> members;
};

} // namespace rocks
