#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <Tags/Tag.h>

namespace rocks {

// LinkedAsset 상태가 부를 에셋을 상태 태그로 바꾸는 항목이다(UE FStateTreeReferenceOverrideItem —
// Docs/Design/StateTree 10.11절). 저장하지 않는 인자이고, 받는 쪽이 사본을 만든다.
//
// 사용 예:
//   StateTreeLinkedOverride item;
//   item.stateTag = combatTag;
//   item.asset = archerTree;
//   auto set = data.SetLinkedOverrides(types, {&item, 1});
struct StateTreeLinkedOverride {
    // 상태의 태그가 이것과 같거나 그 하위면 맞는다. 비면 어떤 상태에도 맞지 않는다.
    tags::Tag stateTag;
    // 대신 부를 StateTree다. 비면 맞는 상태는 선택되지 않는다.
    ObjectHandle asset;
    // 그 에셋의 전역 매개변수 가운데 바꿀 값이 든 묶음과, 바꿀 서술의 id다. 여기 없는 것은 에셋의
    // 기본값이다. nullptr이면 모두 기본값이다.
    const PropertyBag* parameters = nullptr;
    Span<const Guid> parameterOverrides;
};

} // namespace rocks
