#pragma once

#include <Core/Memory/Allocator.h>
#include <GameplayStateTree/StateTreeSoftReference.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// 컴포넌트가 LinkedAsset 상태의 에셋을 상태 태그로 바꾸는 항목이다(UE
// FStateTreeReferenceOverrideItem — Docs/Design/StateTree 12.7절).
//
// 사용 예(태그 Combat이 붙은 상태는 archer tree를 부른다):
//   StateTreeSoftReferenceOverride item(allocator);
//   item.stateTag = combatTag;
//   static_cast<void>(item.reference.asset.TryAssign(archerTreeId, {}));
ROCKS_STRUCT()
struct ROCKS_GAMEPLAYSTATETREE_API StateTreeSoftReferenceOverride {
    ROCKS_GENERATED_BODY()

    explicit StateTreeSoftReferenceOverride(Allocator& allocator) noexcept : reference(allocator) {
    }

    // 상태의 태그가 이것과 같거나 그 하위면 맞는다. 비면 어떤 상태에도 맞지 않는다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") tags::Tag stateTag;
    // 대신 부를 에셋과 매개변수다. 에셋이 비거나 로드하지 못하면 맞는 상태는 선택되지 않는다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") StateTreeSoftReference reference;
};

} // namespace rocks
