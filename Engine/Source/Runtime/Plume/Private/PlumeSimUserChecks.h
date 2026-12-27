#pragma once

#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>

// User 선언·처음 값의 객체 칸 검사다(PU7d3a —
// Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.4절). 묶음 만들기(선언)와 인스턴스
// 추가(처음 값)가 같이 쓴다.
namespace rocks {

// 선언·처음 값 하나의 객체 칸이 타입 등급과 맞는가: Object는 값 byte가 비어야 하고(객체는 object
// 칸) World 공간은 object 타입만, DataPort는 값·객체가 모두 비어야 한다(포트 값은 PU15). 그 밖
// 타입은 object가 비고 공간이 Asset이어야 한다. 모르는 타입은 여기서 판정하지 않는다(저장소
// AddParameter가 거절한다).
inline bool PlumeSimUserDeclarationValid(const PlumeSimUserParameter& user) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(user.type);
    if (layout == nullptr) {
        return true;
    }

    if (layout->typeClass == PlumeTypeClass::Object) {
        // World 값은 object 타입만이다(메시·머티리얼 리더는 에셋 값만 — PUD315).
        return user.value.IsEmpty() &&
               (user.space == PlumeObjectSpace::Asset || user.type == PlumeTypes::Object);
    }

    if (user.space != PlumeObjectSpace::Asset) {
        return false;
    }

    if (layout->typeClass == PlumeTypeClass::DataPort) {
        return user.value.IsEmpty() && user.object.IsNull();
    }

    return user.object.IsNull();
}

// 선언(기본값)의 검사다: 위에 더해 객체 공간이 Asset이어야 한다(기본 객체는 에셋 — PUD314).
inline bool PlumeSimUserDefaultValid(const PlumeSimUserParameter& user) noexcept {
    return PlumeSimUserDeclarationValid(user) && user.space == PlumeObjectSpace::Asset;
}

} // namespace rocks
