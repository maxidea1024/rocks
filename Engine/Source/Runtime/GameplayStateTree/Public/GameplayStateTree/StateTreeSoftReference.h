#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class StateTree;

// World의 객체가 저장하는 StateTree 에셋과, 그 전역 매개변수 가운데 바꿀 값이다(UE
// FStateTreeReference — Docs/Design/StateTree 12.7절). 에셋 안에서 쓰는 StateTreeReference와 달리
// 에셋을 soft로 가리킨다.
//
// 사용 예(전역 매개변수 Range만 바꾼다. rangeId는 에셋의 그 서술 id다):
//   StateTreeSoftReference guard(allocator);
//   static_cast<void>(guard.asset.TryAssign(guardTreeId, {}));
//   guard.parameters = /* guardTree의 전역 매개변수 사본 */;
//   static_cast<void>(guard.parameters.SetFloat64(rangeName, 500.0));
//   static_cast<void>(guard.parameterOverrides.TryPushBack(rangeId));
ROCKS_STRUCT()
struct ROCKS_GAMEPLAYSTATETREE_API StateTreeSoftReference {
    ROCKS_GENERATED_BODY()

    explicit StateTreeSoftReference(Allocator& allocator) noexcept
        : asset(allocator), parameterOverrides(allocator) {
    }

    // 돌릴 에셋이다. 하위 객체 경로는 받지 않는다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") SoftObjectRef<StateTree> asset;
    // 바꿀 값이 든 묶음이다. 서술 id로 에셋의 전역 매개변수와 맞춘다. 에셋을 가리키는 값은 soft
    // 참조로 둔다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") PropertyBag parameters;
    // parameters에서 쓸 서술의 id다. 여기 없는 것은 에셋의 기본값이고, 에셋의 기본값이 바뀌면
    // 따라간다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") Array<Guid> parameterOverrides;
};

} // namespace rocks
