#pragma once

#include <Base/Types.h>

namespace rocks {

// 부품의 머티리얼 슬롯을 조립 메시의 어느 슬롯에 맞출지다(Docs/Design/Polyte 11.8절, UE
// ENaniteAssemblyMaterialMergeBehavior의 자리). 맞는 슬롯이 없으면 부품의 슬롯을 메시 끝에 더한다.
enum class MeshAssemblySlotMerge : uint8 {
    // 머티리얼과 겹쳐 그리는 머티리얼이 같은 첫 슬롯이다.
    SameMaterial,
    // slotName이 같은 첫 슬롯이다. 메시 슬롯의 머티리얼을 그대로 쓴다.
    SameSlotName,
    // 번호가 같은 슬롯이다. 메시 슬롯의 머티리얼을 그대로 쓴다.
    SameIndex
};

} // namespace rocks
