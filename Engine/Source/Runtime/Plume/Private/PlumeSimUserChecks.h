#pragma once

#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeRegistry.h>

// User 선언·처음 값의 객체 칸 검사다(PU7d3a —
// Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.4절). 묶음 만들기(선언)와 인스턴스
// 추가(처음 값)가 같이 쓴다.
namespace rocks {

// 선언 하나의 객체 칸이 타입 등급과 맞는가: Object는 값 byte가 비어야 하고(객체는 object 칸),
// DataPort는 값·객체가 모두 비어야 한다(포트 값은 PU15). 그 밖 타입은 object가 비어야 한다. 모르는
// 타입은 여기서 판정하지 않는다(저장소 AddParameter가 거절한다).
inline bool PlumeSimUserDeclarationValid(const PlumeSimUserParameter& user) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(user.type);
    if (layout == nullptr) {
        return true;
    }

    if (layout->typeClass == PlumeTypeClass::Object) {
        return user.value.IsEmpty();
    }

    if (layout->typeClass == PlumeTypeClass::DataPort) {
        return user.value.IsEmpty() && user.object.IsNull();
    }

    return user.object.IsNull();
}

} // namespace rocks
