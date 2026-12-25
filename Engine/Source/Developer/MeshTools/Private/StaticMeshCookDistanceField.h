#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMeshDistanceField.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>

// 정적 메시 쿠킹의 거리장 단계다(Docs/Design/Renderer 37.5a절 3.3).
namespace rocks::mesh_cook {

// 단계 입력이다. lod·lodBytes는 쿠킹 LOD 0(stream을 비우기 전)이고 box는 메시 상자, build는 LOD
// 0의 유효 빌드 설정이다.
struct DistanceFieldCookInput {
    ObjectHandle mesh{};
    Name profileName{};
    const StaticMeshRenderLod* lod = nullptr;
    Span<const uint8> lodBytes{};
    Box<double> box{};
    const MeshBuildSettings* build = nullptr;
};

// LOD 0 섹션마다의 값이다(거리장과 카드가 함께 쓴다).
struct RepresentationSection {
    // 거리장에 넣는다: 거리장 조명에 참여하는 불투명·Masked 섹션이다.
    bool inDistanceField = false;
    // 카드로 덮는다: 거리장 조명에 참여하는 섹션이다(반투명도 덮는다).
    bool inCards = false;
    bool twoSided = false;
};

// 쿠킹 LOD 0의 모양(위치·index byte와 배치, 섹션 구간)을 키에 쓴다.
void WriteRepresentationGeometryKey(NuggetKeyWriter& writer,
                                    const DistanceFieldCookInput& input) noexcept;

// 이 메시의 거리장을 너겟에서 찾거나 만들어 out에 둔다. 프로파일·메시·배율이 끄면 out과 sections가
// 비어 있고 성공이다. sections는 LOD 0 섹션마다의 값이다. builds는 거리장을 만든 횟수다(시험 — 너겟
// 적중이면 오르지 않는다). 오류(진단은 context.failure): 머티리얼·대체 메시를 열 수 없음
// MissingDependency(related = 그 패키지), verify 불일치 NuggetMismatch, required 너겟 캐시 실패,
// 할당 실패.
Result<void> CookStaticMeshDistanceField(CookContext& context, NamePool& names,
                                         const DistanceFieldCookInput& input,
                                         MeshDistanceFieldResult& out,
                                         Array<RepresentationSection>& sections,
                                         uint64& builds) noexcept;

// field를 쿠킹 데이터 out에 옮긴다. mip byte는 bulk에 빌림으로 더하므로 쓰기가 끝날 때까지 field가
// 살아 있어야 한다. 오류: bulk 더하기·할당 실패(out은 채우던 중일 수 있다 — 되돌리기가 비운다).
Result<void> StoreStaticMeshDistanceField(const MeshDistanceFieldResult& field,
                                          CookChainedBulkSource& bulk,
                                          StaticMeshDistanceField& out) noexcept;

} // namespace rocks::mesh_cook
