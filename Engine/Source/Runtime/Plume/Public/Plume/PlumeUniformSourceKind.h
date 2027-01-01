#pragma once

#include <Base/Types.h>

// uniform 값을 어디서 채우는가다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2 uniform 근원 결합, UE FNiagaraParameterDataSetBinding·인스턴스
// 매개변수 결합). 결과 형식(PU4e3)에 uint32로 쓰므로 값을 바꾸지 않는다.
// - InstanceAttribute: 인스턴스 데이터셋 열(입자 단계가 읽는 시스템·이미터 속성).
// - Engine: 엔진 상수 표의 값(런타임이 실행마다 채운다).
// - User: 시스템의 노출 User 매개변수.
// - LiveConstant: 즉시 상수(결과 liveConstants의 값 — rapidIteration일 때만).
// - Unbound: 근원이 없다(타입 0 — ParameterNotProvided Warning과 함께).
// - Collection: 매개변수 컬렉션의 값(index는 컬렉션 매개변수 표 번호 — Docs/Design/Plume/
//   12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md, 형식 판 15).
namespace rocks {

enum class PlumeUniformSourceKind : uint32 {
    InstanceAttribute = 0,
    Engine = 1,
    User = 2,
    LiveConstant = 3,
    Unbound = 4,
    Collection = 5
};

} // namespace rocks
