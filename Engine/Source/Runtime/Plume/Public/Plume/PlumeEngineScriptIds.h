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

// 공간 라이브러리 함수(Functions/Localspace/·Functions/ — 06.12.15절 PU4f2b1)다.
// Direction And Length Safe: 방향과 길이(문턱보다 짧으면 대체 벡터와 그 길이).
inline constexpr AssetId PlumeEngineScriptDirectionAndLengthSafeId{
    Guid{0x5b3c1e158e304d50ull, 0x98c818f975b5dd57ull}};
inline constexpr Guid PlumeEngineScriptDirectionAndLengthSafeVersionId{0xfc250ee16d9f469aull,
                                                                       0xaee04d8ef4a55c1dull};

// Simulation Position: 시뮬레이션 공간 원점의 월드 위치(로컬 공간이면 0).
inline constexpr AssetId PlumeEngineScriptSimulationPositionId{
    Guid{0x4a5caf99e06c44bdull, 0x8a6c19f6ab0ebe43ull}};
inline constexpr Guid PlumeEngineScriptSimulationPositionVersionId{0x2878ab4bed3c4419ull,
                                                                   0xae31463625108042ull};

// Transform Base: 두 좌표 공간 사이 변환 행렬 고르기(같은 공간이면 원값 표지).
inline constexpr AssetId PlumeEngineScriptTransformBaseId{
    Guid{0xf62fee9b69db421cull, 0xb7030dfea3cd13a2ull}};
inline constexpr Guid PlumeEngineScriptTransformBaseVersionId{0x6647bc864e024282ull,
                                                              0x8b63d370c9c48a4bull};

// Transform Position: 위치를 원본 공간에서 대상 공간으로.
inline constexpr AssetId PlumeEngineScriptTransformPositionId{
    Guid{0xaa5819fc10e74f3bull, 0x8e29650ffa9503c1ull}};
inline constexpr Guid PlumeEngineScriptTransformPositionVersionId{0x75fbce94f628446dull,
                                                                  0xa480362181f92ef0ull};

// Transform Vector: 벡터(이동 없음)를 원본 공간에서 대상 공간으로.
inline constexpr AssetId PlumeEngineScriptTransformVectorId{
    Guid{0x89cbc8bca5194f44ull, 0xa1a50d8ac6db47c3ull}};
inline constexpr Guid PlumeEngineScriptTransformVectorVersionId{0x9fee388021d44065ull,
                                                                0x93f2b87f7a8c91c7ull};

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
    {PlumeEngineScriptDirectionAndLengthSafeId, PlumeEngineScriptDirectionAndLengthSafeVersionId,
     "/Engine/Plume/Functions/DirectionAndLengthSafe",
     "SourceArt/Plume/Functions/DirectionAndLengthSafe.rplumescript"},
    {PlumeEngineScriptSimulationPositionId, PlumeEngineScriptSimulationPositionVersionId,
     "/Engine/Plume/Functions/Localspace/SimulationPosition",
     "SourceArt/Plume/Functions/Localspace/SimulationPosition.rplumescript"},
    {PlumeEngineScriptTransformBaseId, PlumeEngineScriptTransformBaseVersionId,
     "/Engine/Plume/Functions/Localspace/TransformBase",
     "SourceArt/Plume/Functions/Localspace/TransformBase.rplumescript"},
    {PlumeEngineScriptTransformPositionId, PlumeEngineScriptTransformPositionVersionId,
     "/Engine/Plume/Functions/Localspace/TransformPosition",
     "SourceArt/Plume/Functions/Localspace/TransformPosition.rplumescript"},
    {PlumeEngineScriptTransformVectorId, PlumeEngineScriptTransformVectorVersionId,
     "/Engine/Plume/Functions/Localspace/TransformVector",
     "SourceArt/Plume/Functions/Localspace/TransformVector.rplumescript"},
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
