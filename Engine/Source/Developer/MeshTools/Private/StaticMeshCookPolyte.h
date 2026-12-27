#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <Mesh/MeshBuildSettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshPacking.h>

#include "MeshCookPolyte.h"

// 정적 메시 쿠킹의 Polyte 단계다(Docs/Design/Polyte 3.6절).
namespace rocks::mesh_cook {

// 단계 입력이다. 값은 모두 쿠킹 LOD 0의 것이다.
struct PolyteCookInput {
    ObjectHandle mesh{};
    Name profileName{};
    VirtualGeometrySettings settings;
    // 이미 만든 빌드 결과다(정점 순서를 바꾸기 전). null이면 필요할 때 다시 만든다.
    const StaticMeshBuildResult* built = nullptr;
    const MeshBuildSettings* build = nullptr;
    Span<const MeshSectionInfo> sections;
    // 섹션의 머티리얼을 고르는 슬롯 이름이다(키).
    Span<const StringView> slotNames;
    MeshColorFormat color = MeshColorFormat::Bgra8Unorm;
};

// 이 메시의 Polyte를 너겟에서 찾거나 만든다. 켜지 않았거나 만들 수 없는 메시면 out이 비고 성공이다
// (만들 수 없으면 경고). 메시에 displacementMaps가 있으면 나누고 민 모양으로 만들고
// out.displacedBox·displacedRadius에 그 bounds를 둔다. builds는 만든 횟수다(시험 — 너겟 적중이면
// 오르지 않는다). 오류(진단은 context.failure): verify 불일치 NuggetMismatch, required 너겟 캐시
// 실패, LOD 0을 다시 빌드하는 오류(BuildReferencedLod), 높이 그림의 오류(CollectMeshDisplacement,
// LoadMeshDisplacement), 메시에 없는 displacementUvChannel InvalidSetting, 할당 실패.
Result<void> CookStaticMeshPolyte(CookContext& context, NamePool& names,
                                  const PolyteCookInput& input, CookedPolyte& out,
                                  uint64& builds) noexcept;

} // namespace rocks::mesh_cook
