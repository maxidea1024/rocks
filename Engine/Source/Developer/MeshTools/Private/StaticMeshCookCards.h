#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshCards.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>

#include "StaticMeshCookDistanceField.h"

// 정적 메시 쿠킹의 카드 단계다(Docs/Design/Renderer 37.5e절 5).
namespace rocks::mesh_cook {

// 거리장 field를 만든 메시의 카드를 너겟에서 찾거나 만들어 out에 둔다. sections는 거리장 단계가 푼
// 값이다. 거리장이 없거나 최대 카드 수가 0이면 out이 비어 있고 성공이다. builds는 카드를 만든
// 횟수다(시험 — 너겟 적중이면 오르지 않는다). 오류(진단은 context.failure): verify 불일치
// NuggetMismatch, required 너겟 캐시 실패, 할당 실패.
Result<void> CookStaticMeshCards(CookContext& context, const DistanceFieldCookInput& input,
                                 const MeshDistanceFieldResult& field,
                                 Span<const RepresentationSection> sections, StaticMeshCards& out,
                                 uint64& builds) noexcept;

} // namespace rocks::mesh_cook
