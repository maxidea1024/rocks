#pragma once

#include <Base/Types.h>
#include <Plume/PlumeUniformSourceKind.h>

// 컴파일한 스크립트 uniform 하나의 근원이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2 uniform 근원 결합). 시스템 합성(CompilePlumeSystem)이
// PlumeCompiledScript::uniformSources에 uniform 순서로 두고, 결과 형식을 읽은
// PlumeCompiledSystemData(PU4e3)는 PlumeCompiledUniformData::source에 둔다.
// - index: kind마다 뜻이 다르다. InstanceAttribute면 인스턴스 layout 변수 번호, Engine이면 엔진
//   상수 표(PlumeEngineConstants) 번호(읽을 때 이름으로 다시 찾는다), User면 컴파일 결과에서는
//   요청 userParameters 번호이고 읽은 데이터에서는 userNames 번호, LiveConstant면 liveConstants
//   번호, Unbound면 -1이다.
// - emitter: 값의 이미터 slot 번호다. 엔진 이미터 값(예 Engine.A.NumParticles는 A)과 입자 단계
//   uniform은 그 이미터(문맥 이미터) 번호이고, 시스템 틀의 시스템 값·Unbound는 -1이다.
// - previous: 같은 근원의 이전 프레임 값이다(보간 생성 스크립트의 PREV_ uniform — Docs/Design/
//   Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md 8.18.3절). 근원이 Engine·User·
//   InstanceAttribute이고 역할이 ParticleSpawnInterpolated인 스크립트에만 참이다.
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
    bool previous = false;
};

} // namespace rocks
