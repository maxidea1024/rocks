#pragma once

#include <Base/Types.h>
#include <PlumeCompiler/PlumeUniformSourceKind.h>

// 컴파일한 스크립트 uniform 하나의 근원이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2 uniform 근원 결합). 시스템 합성(CompilePlumeSystem)이
// PlumeCompiledScript::uniformSources에 uniform 순서로 둔다.
// - index: kind마다 뜻이 다르다. InstanceAttribute면 인스턴스 layout 변수 번호, Engine이면 엔진
//   상수 표(PlumeEngineConstants) 번호, User면 요청 userParameters 번호, LiveConstant면 결과
//   liveConstants 번호, Unbound면 -1이다.
// - emitter: 값의 이미터 slot 번호다(엔진 이미터 값 — 예 Engine.A.NumParticles는 A). 시스템 값이면
//   -1이다.
//
// 사용 예:
//   const PlumeUniformSource& source = script.uniformSources[uniformIndex];
//   if (source.kind == PlumeUniformSourceKind::Engine) {
//       FillEngineValue(PlumeEngineConstants()[source.index], source.emitter);
//   }
namespace rocks {

struct PlumeUniformSource {
    PlumeUniformSourceKind kind = PlumeUniformSourceKind::Unbound;
    int32 index = -1;
    int32 emitter = -1;
};

} // namespace rocks
