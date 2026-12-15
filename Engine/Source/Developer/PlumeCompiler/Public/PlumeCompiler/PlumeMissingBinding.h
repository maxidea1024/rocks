#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 갱신만 읽는 속성 기본값 핀에 연결된 맵 읽기 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.13-BasicModules.ko.md PU4f1b — UE HandleReadUnknownMissingDefault의 binding).
// PlumeMissingAttribute::bindings의 원소이고 입자 생성 커밋이 차례로 푼다: 생성 사슬이 그 이름을
// 썼거나 기본값으로 정했으면 그 값, 외부 상수 이름이면 그 외부 값이다.
// - name: 별칭을 푼 맵 이름(요청 등록표 NamePool — "Engine.DeltaTime" 꼴)이다.
// - type: 그 맵 읽기 출력의 타입이다(외부 상수를 이 타입으로 읽고 속성 타입으로 대입한다).
//
// 사용 예:
//   for (const PlumeMissingBinding& binding : missing.bindings) {
//       // 입자 생성 커밋이 binding.name을 생성 사슬·외부 상수에서 찾는다.
//   }
namespace rocks {

struct PlumeMissingBinding {
    Name name;
    PlumeTypeId type;
};

} // namespace rocks
