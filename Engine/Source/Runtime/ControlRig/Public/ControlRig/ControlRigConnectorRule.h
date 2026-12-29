#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigConnectorRuleKind.h>
#include <ControlRig/RigElementKind.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커넥터의 후보를 거르는 규칙 하나다(Docs/Design/ControlRig 18.8절). 목록의 바깥 규칙은 모두 지나야
// 한다. 편집기만 쓴다.
//
// 예: 소켓이거나 hand 태그가 있는 본
//   0: Any
//   1: Kind, elementKind = Socket, parent = 0
//   2: Tag, tag = hand, parent = 0
ROCKS_STRUCT()
struct ControlRigConnectorRule {
    ROCKS_GENERATED_BODY()

    static constexpr int32 NoParent = -1;

    ROCKS_PROPERTY(Edit, Category = "Rule")
    ControlRigConnectorRuleKind kind = ControlRigConnectorRuleKind::Kind;
    ROCKS_PROPERTY(Edit, Category = "Rule", EnableIf = "kind == ControlRigConnectorRuleKind::Kind")
    RigElementKind elementKind = RigElementKind::Socket;
    ROCKS_PROPERTY(Edit, Category = "Rule", EnableIf = "kind == ControlRigConnectorRuleKind::Tag")
    Name tag;
    ROCKS_PROPERTY(Edit, Category = "Rule", EnableIf = "kind == ControlRigConnectorRuleKind::Count")
    uint32 minimum = 0;
    // 0이면 끝이 없다.
    ROCKS_PROPERTY(Edit, Category = "Rule", EnableIf = "kind == ControlRigConnectorRuleKind::Count")
    uint32 maximum = 0;
    // 이 규칙을 안에 담은 All이나 Any의 번호다. 그것은 이 규칙보다 앞에 있다.
    ROCKS_PROPERTY(Edit, Category = "Rule") int32 parent = NoParent;
};

} // namespace rocks
