#pragma once

#include <RenderData/RenderIds.h>
#include <WorldIntegration/Meshes/MeshRenderInfo.h>

namespace rocks {

// 입자 행 메시 칸 하나의 렌더 id와 표시 값이다(RenderSceneSubsystem::ParticleMeshOf가 Ready일 때
// 채운다 — Docs/Design/Plume/10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.3절).
// - id: 묶음 섹션이 가리킬 렌더 메시 id.
// - info: 캐시 항목의 표시 값(desc->sections, 섹션마다 머티리얼 slot 번호
//   sectionMaterialIndices — 항목이 지워질 때까지 유효).
//
// 수명: 값 타입이다. info의 포인터·Span은 다음 SetParticleResources나 행 제거 뒤 packet이
// 받아들여질 때까지 유효하다.
struct ParticleMeshView {
    render::RenderMeshId id;
    MeshRenderInfo info;
};

} // namespace rocks
