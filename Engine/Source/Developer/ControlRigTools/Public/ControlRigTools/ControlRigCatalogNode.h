#pragma once

#include <ControlRig/RegisteredRigNode.h>
#include <ControlRig/RigNodeType.h>
#include <ControlRigTools/ControlRigFlowNodeType.h>
#include <ControlRigTools/ControlRigPinTypeTable.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

// 문서의 노드 종류 하나다. 실행 등록표의 노드이거나(flow가 nullptr) 컴파일러가 명령으로 바꾸는
// 노드다.
struct ControlRigCatalogNode {
    // 문서에 적는 이름이다.
    Name type;
    // flow가 있으면 비어 있다.
    RegisteredRigNode node;
    const ControlRigFlowNodeType* flow = nullptr;
    const ControlRigPinTypeTable* pinTypes = nullptr;
    nodegraph::NodeTypeRegistrationId registration;

    StringView Key() const noexcept {
        return flow != nullptr ? flow->key : node.type.key;
    }

    uint32 Version() const noexcept {
        return flow != nullptr ? 1 : node.type.version;
    }

    // 없으면 속성이 없는 노드다.
    RigPropertiesSchemaFn Properties() const noexcept {
        return flow != nullptr ? flow->properties : node.type.properties;
    }

    Span<const RigValueType> AnyTypes() const noexcept {
        return flow != nullptr ? flow->anyTypes : node.type.anyTypes;
    }

    // 배열이 아닌 Any 핀이 배열도 받는지다.
    bool AnyAcceptsArrays() const noexcept {
        return flow != nullptr && flow->anyAcceptsArrays;
    }

    StringView DisplayName() const noexcept {
        return flow != nullptr ? flow->displayName : node.type.displayName;
    }
};

} // namespace rocks
