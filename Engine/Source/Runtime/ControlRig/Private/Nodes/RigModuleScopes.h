#pragma once

#include "RigNodeTable.h"

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigItemScopeProperties.generated.h>
#include <ControlRig/RigMetadataScopeProperties.generated.h>
#include <ControlRig/RigModuleLevelProperties.generated.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Result.h>
#include <NodeGraph/NodePropertyReader.h>

// 조립 rig에서 노드가 어느 모듈의 것을 다루는지를 정한다(Docs/Design/ControlRig 18.3, 18.9절).
namespace rocks::rig_nodes {

Result<void> ReadItemScope(RigSettingsReader& reader, RigItemScopeProperties& out) noexcept;

// 요소를 모두 고르는 노드가 element도 고르는지다. 보통 rig에서는 늘 참이다.
inline bool IsInScope(const RigNodeContext& context, const RigItemScopeProperties& scope,
                      uint32 element) noexcept {
    const uint32 owner = context.Hierarchy().ModuleOf(element);
    return owner == RigHierarchy::NoModule || owner == context.Module() ||
           context.Module() == RigHierarchy::NoModule || scope.isWholeRig;
}

// 속성 Whole Rig를 갖는 노드로 바꾼다. 다른 속성이 없는 노드에 쓴다.
constexpr RigNodeType WithItemScope(RigNodeType type) noexcept {
    return WithSettings<RigItemScopeProperties, &ReadItemScope>(
        WithProperties(type, &GeneratedType<RigItemScopeProperties>::Schema, nullptr));
}

Result<void> ReadMetadataScope(RigSettingsReader& reader, RigMetadataScopeProperties& out) noexcept;

// 범위가 Named면 핀 Module을 pins의 끝에 더한다. 다른 핀을 모두 더한 뒤에 부른다.
Result<void> AddModulePin(nodegraph::NodePropertyReader& properties, RigNodePinList& pins) noexcept;

// 속성 Scope를 갖는 노드로 바꾼다. 다른 속성이 없는 노드에 쓴다.
constexpr RigNodeType WithMetadataScope(RigNodeType type) noexcept {
    return WithSettings<RigMetadataScopeProperties, &ReadMetadataScope>(
        WithProperties(type, &GeneratedType<RigMetadataScopeProperties>::Schema, &AddModulePin));
}

// 메타데이터를 단 모듈을 정한다. inputs의 끝은 AddModulePin이 더한 핀이다. 거짓이면 그런 모듈이
// 없고 InvalidValue를 알렸다.
bool ReadMetadataModule(RigNodeContext& context, const RigMetadataScopeProperties& scope,
                        Inputs inputs, uint32& out) noexcept;

// 속성 Module을 읽는다. RigModuleMetadataProperties에도 쓴다.
Result<void> ReadModuleLevel(RigSettingsReader& reader, RigModuleLevelProperties& out) noexcept;

// 속성 Module이 고른 모듈이다. 거짓이면 그런 모듈이 없다: 뿌리 모듈의 부모다. 모듈이 아닌 rig는
// 뿌리 모듈과 같고 out은 NoModule이다.
bool FindModuleAt(const RigNodeContext& context, RigModuleLevel level, uint32& out) noexcept;

// 값에 든 요소의 키를 어느 모듈에서나 같은 것으로 바꾼다(18.3절). 모듈 밖에서도 읽는 자리에 값을 둔
// 뒤에 부른다. 요소가 들지 않는 타입이면 아무 일도 하지 않는다. values는 type의 값 count개다.
void ResolveElements(const RigNodeContext& context, RigValueType type, void* values,
                     uint32 count) noexcept;

} // namespace rocks::rig_nodes
