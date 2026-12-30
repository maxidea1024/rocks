#pragma once

#include <Base/Types.h>

// Node 포트 원소의 근원 노드를 가진 문서다(Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.3절). 컴파일 결과와 실행 결과 형식(PU8b2)이 같은 값을 쓴다.
// - Request·StageEmitter·Script: 스크립트 컴파일 결과의 owner다. 시스템 합성이 Request·
//   StageEmitter를 System·Emitter로 바꾼다(9.8.8절).
// - None: Parameter 원소다(근원 노드가 없다).
namespace rocks {

enum class PlumePortOwnerKind : uint8 {
    None = 0,
    // 단계 틀(요청 문서) — 시스템 단계면 시스템, 이미터 스크립트면 그 이미터 문서다.
    Request = 1,
    // 시스템 스크립트 안에 펼친 이미터 그래프(요청 emitters 번호)다.
    StageEmitter = 2,
    // 호출 틀(모듈·함수·동적 입력 스크립트 판)이다.
    Script = 3,
    // 합성 뒤의 시스템 문서다.
    System = 4,
    // 합성 뒤의 이미터 문서(이미터 slot 번호)다.
    Emitter = 5,
};

} // namespace rocks
