#pragma once

#include <Core/Containers/Span.h>
#include <Object/AssetId.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Rendering/ParticleMeshKey.h>

namespace rocks {

// 입자 행 자원의 렌더러별 묶음 하나다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.3절, Renderer 23.7절 PUR25 —
// RenderSceneSubsystem::SetParticleResources). 묶음 번호는 입자 공급자가 정한다(Plume은 렌더러 상태
// 번호). 칸 번호는 목록 순이다.
// - materials: 머티리얼 칸(null은 "머티리얼 없음" — 엔진 기본).
// - textures: 덮어쓰기 텍스처 칸(null은 덮어쓰지 않는 칸).
// - meshes: 메시 칸(정적 메시 LOD — ParticleMeshKey).
//
// 사용 예:
//   const ParticleResourceGroup groups[] = {{spriteMaterials, spriteTextures, {}},
//                                           {meshMaterials, {}, meshKeys}};
//   (void)scene->SetParticleResources(primitive, groups);
//
// 수명: 값 타입이다. Span은 부르는 동안만 빌린다.
struct ParticleResourceGroup {
    Span<const SceneMaterialRef> materials;
    Span<const AssetId> textures;
    Span<const ParticleMeshKey> meshes;
};

} // namespace rocks
