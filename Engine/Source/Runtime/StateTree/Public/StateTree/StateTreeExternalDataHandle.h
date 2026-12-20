#pragma once

#include <StateTree/StateTreeExternalDataDesc.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 노드가 linker로 연결한 외부 data 자리다(UE TStateTreeExternalDataHandle — Docs/Design/StateTree
// 6.4절). 실행 노드가 칸으로 쥐고 노드 콜백에서 실행 문맥 ExternalData·ExternalDataAs·
// ExternalObject로 읽는다. 형식을 값으로 쥐고 읽을 때 확인한다.
//
// 사용 예:
//   // 실행 노드 만들기: handle_ = context.Linker().LinkExternalData<MySettings>(...).Value();
//   // 콜백: MySettings* settings = context.ExternalDataAs<MySettings>(handle_);
//
// 수명: 그 handle을 만든 template의 실행에서만 뜻이 있다. 다른 template의 실행 문맥에 넘기면
// 서술과 맞지 않아 Fatal이다. 기본값(연결하지 않은 칸)은 무효이고 읽으면 빈 값이다.
struct StateTreeExternalDataHandle {
    // {ExternalData, 외부 서술 번호} 자리다(문맥의 view 자리는 문맥 data 수 + 번호).
    StateTreeDataHandle data;
    // 연결한 형식이다(읽을 때 template 서술 형식과 같아야 한다).
    TypeId type;
    // 연결한 요구다(Optional이면 읽은 값이 빌 수 있다).
    StateTreeExternalDataRequirement requirement = StateTreeExternalDataRequirement::Required;

    // 연결한 handle인지다(기본값은 거짓).
    constexpr bool IsValid() const noexcept {
        return data.source == StateTreeDataSourceType::ExternalData;
    }
};

} // namespace rocks
