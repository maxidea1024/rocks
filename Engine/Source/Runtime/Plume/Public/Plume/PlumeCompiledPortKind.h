#pragma once

#include <Base/Types.h>

// 컴파일한 포트 원소의 근원 종류다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md
// 9.8.3절, UE FNiagaraScriptDataInterfaceCompileInfo::bIsPlaceholder — Parameter가 자리 표시).
// 컴파일 결과와 실행 결과 형식(PU8b2)이 같은 값을 쓴다.
namespace rocks {

enum class PlumeCompiledPortKind : uint8 {
    // 그래프 Plume.Input 노드의 기본 포트 객체(portDefaults — 9.7.4절)다.
    Node = 1,
    // 외부 이름 매개변수(User.·입자 스크립트의 System.·이미터 이름)다. 실행이 이름으로 묶는다.
    Parameter = 2,
};

} // namespace rocks
