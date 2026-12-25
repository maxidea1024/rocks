#pragma once

#include <Base/Types.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderData/RenderMaterialDesc.h>

// 머티리얼 하나의 셰이더 묶음이 렌더 lane에 왔는지 보는 판정이다. 장면 연결이 엔진 기본 머티리얼과
// 다시 저장한 머티리얼의 새 판(Docs/Design/RocksStrata 49.4절)을 기다리는 데
// 쓴다(Docs/Design/MaterialSystem 11.6절 MDS-3 세부 장면 연결, MRD19 3, MDS6). 원천 실행(공급자
// Project 집합)에서는 기본 머티리얼 자원이 Ready여도 그 셰이더 묶음이 아직 컴파일 중일 수 있다 —
// 렌더 lane이 채택해 게시한 묶음 목록(EngineShaderHost::ProjectBundles)에 기본 묶음이 들어올 때까지
// 장면 packet을 만들지 않는다.
//
// 사용 예(RenderSceneConnection::IsReady·Update):
//   const RenderSceneShaderReadiness readiness =
//       JudgeMaterialShaderReadiness(shaderHost, info.desc);
//   if (readiness == RenderSceneShaderReadiness::Waiting) { return false; }
//
// 스레드: 어느 스레드에서나 부른다(게시는 자기 잠금을 잡는다).
namespace rocks {

enum class RenderSceneShaderReadiness : uint8 {
    // 원천 모드가 아니다(호스트 없음·쿠킹 게시·쿠킹 원천이 있는 None — 지금 규칙만 본다).
    NotSource,
    // 원천 모드에서 기본 묶음이 게시되기를 기다린다(공급자 Pending·Ready, 기본 머티리얼 자원 대기,
    // 게시 None, 읽는 동안 게시가 바뀜).
    Waiting,
    // 원천 모드에서 기본 묶음이 게시됐다.
    Ready,
    // 원천 모드에서 공급자가 기본 묶음을 만들지 못했다(Fatal — job 진단은 공급자가 남긴다).
    ProviderFailed,
    // 게시가 Provider이고 기본 머티리얼 자원이 Ready인데 공급자가 기본 묶음을 모르거나 공급자가
    // 없다(Fatal — 무한 대기 금지).
    ProviderUnknown,
    // 게시 형식에 맞는 기본 머티리얼 artifact가 없다(Fatal — 쿠킹 필수 항목 계약 위반).
    NoArtifact
};

ROCKS_WORLDINTEGRATION_API const char*
RenderSceneShaderReadinessName(RenderSceneShaderReadiness readiness) noexcept;

// Fatal 갈래(ProviderFailed·ProviderUnknown·NoArtifact)인가다.
constexpr bool IsRenderSceneShaderFatal(RenderSceneShaderReadiness readiness) noexcept {
    return readiness == RenderSceneShaderReadiness::ProviderFailed ||
           readiness == RenderSceneShaderReadiness::ProviderUnknown ||
           readiness == RenderSceneShaderReadiness::NoArtifact;
}

// 판정한다. host가 null이면 NotSource다. desc는 그 머티리얼 자원이 Ready일 때의 값이고 아니면
// null이다(Waiting 또는 NotSource만 나온다). artifact는 게시 형식·품질 None으로
// 고른다(SelectMaterialArtifact — 렌더러와 같은 규칙).
ROCKS_WORLDINTEGRATION_API RenderSceneShaderReadiness JudgeMaterialShaderReadiness(
    const render::EngineShaderHost* host, const render::RenderMaterialDesc* desc) noexcept;

} // namespace rocks
