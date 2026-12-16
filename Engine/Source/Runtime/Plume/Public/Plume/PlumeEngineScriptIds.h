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

// 무작위 라이브러리 함수(Functions/V2/ — 06.12.15절 PU4f2a)다.
// Calculate Random Bool: 무작위 참·거짓(Integer 함수 [0, 1]을 bool로).
inline constexpr AssetId PlumeEngineScriptCalculateRandomBoolId{
    Guid{0x341dc1bead5c4e64ull, 0xa63579db574156b0ull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomBoolVersionId{0x7af19bde68a0444full,
                                                                    0x987877b74d305b2dull};

// Calculate Random Range: 일반 수치 타입의 성분마다 [Min, Max) 무작위 값.
inline constexpr AssetId PlumeEngineScriptCalculateRandomRangeId{
    Guid{0x44b394d6d2c24373ull, 0x8d1a94349c9501c9ull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomRangeVersionId{0x6eee0b1639f54cb4ull,
                                                                     0xbf72d29dc946e4efull};

// Calculate Random Range Float: [Min, Max) 무작위 float.
inline constexpr AssetId PlumeEngineScriptCalculateRandomRangeFloatId{
    Guid{0x9e0cfa7f888f4d6full, 0xb25301dd0650eaddull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomRangeFloatVersionId{0x9e99f9a631cf4ed8ull,
                                                                          0x85a7678dc427f2cbull};

// Calculate Random Range Integer: [Min, Max](양 끝 포함) 무작위 int.
inline constexpr AssetId PlumeEngineScriptCalculateRandomRangeIntegerId{
    Guid{0x8d1425486e3447a2ull, 0xa623b1147f32040full}};
inline constexpr Guid PlumeEngineScriptCalculateRandomRangeIntegerVersionId{0xd5b14f40e6974f32ull,
                                                                            0x96d56e9fe2be1f34ull};

// Calculate Random Unit Vector: 길이 1인 무작위 3D·2D 방향.
inline constexpr AssetId PlumeEngineScriptCalculateRandomUnitVectorId{
    Guid{0xf3472b9b42974296ull, 0xb0521d9838e25917ull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomUnitVectorVersionId{0x30844a2e5b3e4c03ull,
                                                                          0xb121907fef40b643ull};

// 모든 엔진 스크립트다(경로 순).
inline constexpr PlumeEngineScriptEntry PlumeEngineScripts[] = {
    {PlumeEngineScriptCalculateRandomBoolId, PlumeEngineScriptCalculateRandomBoolVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomBool",
     "SourceArt/Plume/Functions/V2/CalculateRandomBool.rplumescript"},
    {PlumeEngineScriptCalculateRandomRangeId, PlumeEngineScriptCalculateRandomRangeVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomRange",
     "SourceArt/Plume/Functions/V2/CalculateRandomRange.rplumescript"},
    {PlumeEngineScriptCalculateRandomRangeFloatId,
     PlumeEngineScriptCalculateRandomRangeFloatVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomRangeFloat",
     "SourceArt/Plume/Functions/V2/CalculateRandomRangeFloat.rplumescript"},
    {PlumeEngineScriptCalculateRandomRangeIntegerId,
     PlumeEngineScriptCalculateRandomRangeIntegerVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomRangeInteger",
     "SourceArt/Plume/Functions/V2/CalculateRandomRangeInteger.rplumescript"},
    {PlumeEngineScriptCalculateRandomUnitVectorId,
     PlumeEngineScriptCalculateRandomUnitVectorVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomUnitVector",
     "SourceArt/Plume/Functions/V2/CalculateRandomUnitVector.rplumescript"},
    {PlumeEngineScriptGravityForceId, PlumeEngineScriptGravityForceVersionId,
     "/Engine/Plume/Modules/Update/Forces/GravityForce",
     "SourceArt/Plume/Modules/Update/Forces/GravityForce.rplumescript"},
};

} // namespace rocks
