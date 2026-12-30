#pragma once

#include <Object/TypeLease.h>
#include <StateTree/StateTreeExternalDataDesc.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// template이 가진 문맥·외부 data 서술 하나다(UE FStateTreeExternalDataDesc — Docs/Design/StateTree
// 6.3·6.4절). 컴파일이 만들고 template이 가진다. 수집기는 이 서술 순서대로 view를 채운다.
//
// 사용 예(수집기):
//   for (usize i = 0; i < descs.Size(); ++i) {
//       if (descs[i].type == TypeIdOf<MySubsystem>()) { out[i] = ...; }
//   }
//
// 수명: name은 template 글자 테이블을 가리키며 template이 사는 동안 유효하다.
struct StateTreeDataDesc {
    // 클래스·struct·interface 형식이다.
    TypeId type;
    // 등록 레코드 종류다(Class·Struct·Interface — 실행 접근이 빈 선택 data에서도 종류 위반을
    // 잡는다).
    TypeKind kind = TypeKind::Struct;
    // 문맥 data 이름이다(외부 data는 빈 값).
    StringView name;
    // binding 소스 id다(외부 data는 빈 값).
    Guid id;
    // 필수면 실행 때 호환 view가 있어야 한다(6.6절).
    StateTreeExternalDataRequirement requirement = StateTreeExternalDataRequirement::Required;
    // ContextData 또는 ExternalData 자리다.
    StateTreeDataHandle handle;
};

} // namespace rocks
