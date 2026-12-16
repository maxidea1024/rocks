#pragma once

#include <Plume/PlumeEngineScriptEntry.h>

// 엔진 Plume 스크립트(기본 모듈·함수·동적 입력)의 고정 id 표다
// (Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md "자리와 고정 id"). 원본은
// 저장소 `Engine/SourceArt/Plume/<UE 분류 경로>.rplumescript`, 패키지는 `/Engine/Plume/<같은 경로>`
// (`Engine/Content/Plume/...rasset`을 커밋)다. 패키지 형식 판이나 임포터 판이 오르면 같은 id로 다시
// 가져온다(`asset-import /Engine/Plume/<경로> <원본> --asset-id=<id>` — 엔진 자산 시험이 낡은
// 패키지를 잡는다). 필수 에셋 표(EngineContent.json5)에는 넣지 않는다(편집 데이터 — 쿠킹은 시스템
// 컴파일 결과만 싣는다). 원본 `version.id`는 바꾸지 않는다(바꾸면 그 버전을 가리키는 호출이
// ScriptNotFound).
//
// 사용 예(편집기 기본 스택이 모듈 호출 노드를 만든다):
//   properties.script = PlumeEngineScriptGravityForceId;
//   properties.scriptVersion = PlumeEngineScriptGravityForceVersionId;
namespace rocks {

// Gravity Force(Modules/Update/Forces/GravityForce): Transient.PhysicsForce에 Gravity ×
// Particles.Mass를 더한다.
inline constexpr AssetId PlumeEngineScriptGravityForceId{
    Guid{0x2a26f9cd49894bf1ull, 0xb547b66a46e5272aull}};
inline constexpr Guid PlumeEngineScriptGravityForceVersionId{0x0468830d387f426eull,
                                                             0xa316ec160e524088ull};

// 모든 엔진 스크립트다(경로 순).
inline constexpr PlumeEngineScriptEntry PlumeEngineScripts[] = {
    {PlumeEngineScriptGravityForceId, PlumeEngineScriptGravityForceVersionId,
     "/Engine/Plume/Modules/Update/Forces/GravityForce",
     "SourceArt/Plume/Modules/Update/Forces/GravityForce.rplumescript"},
};

} // namespace rocks
