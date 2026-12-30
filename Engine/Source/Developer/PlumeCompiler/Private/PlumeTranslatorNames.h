#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeScriptContext.h>

// 번역기의 매개변수 이름 마디 상수와 첫 마디
// 비교다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7절 이름 별칭·즉시 상수). 호출
// 별칭(PlumeScriptTranslatorCalls.cpp)과 즉시 상수·Assignment (PlumeScriptTranslatorRapid.cpp)가
// 같이 쓴다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

inline constexpr StringView TranslatorNameSeparator = ".";
inline constexpr StringView TranslatorModuleNamespace = "Module";
inline constexpr StringView TranslatorStackContextNamespace = "StackContext";
// 입자 단계의 문맥 이름공간이다(UE StackContextMapping — 입자 스크립트는 Particles).
inline constexpr StringView TranslatorParticlesNamespace = "Particles";
// 시스템·이미터 틀의 문맥 이름공간과 엔진 이름공간이다(06.12.11 PU4e1 이미터 별칭).
inline constexpr StringView TranslatorSystemNamespace = "System";
inline constexpr StringView TranslatorEmitterNamespace = "Emitter";
inline constexpr StringView TranslatorEngineNamespace = "Engine";
// 사용자 매개변수 이름공간이다(UE USER_NAMESPACE).
inline constexpr StringView TranslatorUserNamespace = "User";
// 이미터 시뮬레이션 위치 엔진 이름이다(입자 위치 기본값 근원·컴파일 상수).
inline constexpr StringView TranslatorSimulationPositionName = "Engine.Emitter.SimulationPosition";
// 기본값 핀 연결 사슬의 맵 뿌리인 번역기 상수 Input 이름이다(UE TRANSLATOR_PARAM_BEGIN_DEFAULTS
// — 06.12.17 PU4f2d1a).
inline constexpr StringView TranslatorBeginDefaultsName = "Begin Defaults";
// 즉시 상수 이름 첫 마디다(UE CreateRapidIterationConstantName).
inline constexpr StringView TranslatorConstantsNamespace = "Constants";
// 엔진이 배정하는 입자 id 속성이다(UE AcquireID·UniqueID 계수기 — 생성 단계 배정은 06.12.11
// PU4e2).
inline constexpr StringView TranslatorParticleIdName = "Particles.ID";
inline constexpr StringView TranslatorParticleUniqueIdName = "Particles.UniqueID";
// UniqueID 기준 엔진 값의 끝 마디다(Engine.<이미터 이름>.TotalSpawnedParticles).
inline constexpr StringView TranslatorTotalSpawnedMember = "TotalSpawnedParticles";
// 남김 mask 이름이다(쓰기가 bool만 받고 커밋이 행을 남길지 정한다).
inline constexpr StringView TranslatorDataInstanceAlive = "DataInstance.Alive";
// 실행 행 번호 엔진 이름이다(읽기 규칙 3).
inline constexpr StringView TranslatorExecIndexName = "Engine.ExecIndex";
// 맨 위 모듈 호출 깊이다(UE InTopLevelFunctionCall — 단계·이미터 틀이 부른 호출). 별칭 없는
// 이름의 기본값은 이 깊이 호출 입구에서 한 번 푼다(06.12.16 PU4f2c1·06.12.17 PU4f2d1b).
inline constexpr uint32 TranslatorTopLevelDepth = 1;
// 인라인 노드 상태 수 상한이다(순환 없는 인라인도 지수로 늘 수 있다 — 6.12.7절). 호출 틀과 이미터
// 틀이 같이 센다.
inline constexpr usize TranslatorMaxNodeStates = usize{1} << 20;
// 상한을 넘었을 때 ScriptTooLarge의 대상이다.
inline constexpr StringView TranslatorNodeStateLimitSubject = "inlined node states";

// 틀 문맥의 StackContext 이름공간이다(UE ChangeStackContext — 입자 Particles, 이미터 Emitter,
// 시스템 System).
inline StringView TranslatorContextNamespace(PlumeScriptContext context) noexcept {
    switch (context) {
    case PlumeScriptContext::System:
        return TranslatorSystemNamespace;
    case PlumeScriptContext::Emitter:
        return TranslatorEmitterNamespace;
    default:
        break;
    }

    return TranslatorParticlesNamespace;
}

// text의 첫 마디가 segment와 같은가(대소문자 무시 — PUD67). 같으면 rest는 첫 점 뒤다. 점이 없으면
// false다.
//
// 사용 예:
//   StringView rest;
//   if (TranslatorFirstSegmentIs("Module.Accel", TranslatorModuleNamespace, rest)) { /* "Accel" */
//   }
inline bool TranslatorFirstSegmentIs(StringView text, StringView segment,
                                     StringView& rest) noexcept {
    StringView first;
    return text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive) &&
           EqualsIgnoringAsciiCase(first, segment);
}

} // namespace rocks::plume_compiler_detail
