#pragma once

#include <Base/Compiler.h>
#include <ControlRig/ControlRigConnectorRule.h>
#include <ControlRig/ControlRigTarget.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈 rig가 밖의 요소를 받는 이름 하나다(Docs/Design/ControlRig 18.4절). 노드와 부모 목록에서는
// 종류가 Connector인 요소로 적는다.
ROCKS_STRUCT()
struct ControlRigConnector {
    ROCKS_GENERATED_BODY()

    explicit ControlRigConnector(Allocator& allocator) noexcept
        : previewTargets(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          rules(allocator)
#endif
    {
    }

    // rig 안에서 하나뿐이다.
    ROCKS_PROPERTY(Edit, Category = "Connector") Name name;
    // 모듈이 붙는 자리다. 모듈 rig에 꼭 하나 있고, 아래 셋은 켜지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Connector") bool isPrimary = false;
    // 잇지 않아도 모듈이 돈다.
    ROCKS_PROPERTY(Edit, Category = "Connector", EnableIf = "!isPrimary")
    bool isOptional = false;
    // 여럿을 잇는다.
    ROCKS_PROPERTY(Edit, Category = "Connector", EnableIf = "!isPrimary")
    bool isArray = false;
    // 모든 모듈의 Construction이 끝난 뒤에 잇는다.
    ROCKS_PROPERTY(Edit, Category = "Connector", EnableIf = "!isPrimary")
    bool isAfterConstruction = false;
    // 이 rig를 혼자 돌릴 때 이을 요소다.
    ROCKS_PROPERTY(Edit, Category = "Connector") Array<ControlRigTarget> previewTargets;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Connector", MaxElements = 256)
    Array<ControlRigConnectorRule> rules;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Connector") Text description;
#endif
};

} // namespace rocks
