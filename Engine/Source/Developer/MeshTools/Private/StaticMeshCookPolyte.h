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
#include "MeshDisplacementInput.h"
#include "MeshPolyteBuild.h"
#include "StaticMeshCookAssembly.h"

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
    // CollectMeshDisplacement의 결과다. 비었으면 밀지 않는다.
    Span<const MeshDisplacementSource> displacement;
    // CollectMeshAssembly의 결과다(필수). 비었으면 보통 메시다.
    const MeshAssemblyInput* assembly = nullptr;
    // 결과의 섹션 수다. 조립 메시는 sections보다 많을 수 있다.
    uint32 sectionCount = 0;
    // 이미 만든 BuildStaticMeshShape(조립 메시면 BuildStaticMeshAssembly)의 결과다. null이면 필요할
    // 때 만든다. 쓰면 내용을 옮겨 간다.
    MeshPolyteBuild* shape = nullptr;
};

// 이 메시의 모양을 정하는 Polyte 설정과 높이 그림, 조립 목록을 키에 적는다.
void WriteStaticMeshShapeKey(NuggetKeyWriter& writer, const VirtualGeometrySettings& settings,
                             Span<const MeshDisplacementSource> displacement,
                             const MeshAssemblyInput& assembly) noexcept;

// 설정을 검사하고 메시 자신을 미는 높이 그림을 읽는다. 오류(진단은 context.failure):
// CheckPolyteSettings의 오류, 메시에 없는 displacementUvChannel InvalidSetting, 높이 그림의
// 오류(LoadMeshDisplacement).
Result<void> LoadBaseDisplacement(CookContext& context, const StaticMeshBuildResult& mesh,
                                  const VirtualGeometrySettings& settings,
                                  Span<const MeshDisplacementSource> displacement,
                                  MeshDisplacementMaps& out) noexcept;

// LOD 0의 빌드 결과를 밀고 계층과 대체 메시를 만든다. 정점 순서는 바꾸지 않은 것이라 다른 LOD가
// 줄일 바탕으로 쓸 수 있다. finest는 BuildStaticMeshPolyte의 것이다. 오류(진단은 context.failure):
// LoadBaseDisplacement의 오류, 할당 실패.
Result<void> BuildStaticMeshShape(CookContext& context, const StaticMeshBuildResult& mesh,
                                  const VirtualGeometrySettings& settings,
                                  Span<const MeshDisplacementSource> displacement,
                                  MeshPolyteBuild& out,
                                  StaticMeshBuildResult* finest = nullptr) noexcept;

// 이 메시의 Polyte를 너겟에서 찾거나 만든다. 켜지 않았거나 만들 수 없는 메시면 out이 비고 성공이다
// (만들 수 없으면 경고). 조립 메시는 프로파일이 Polyte를 쓰지 않아도 대체 메시를 만든다. 원래 LOD
// 0에는 부품이 없다. input.displacement가 있으면 나누고 민 모양으로 만들고
// out.displacedBox·displacedRadius에 그 bounds를 둔다. 프로파일이 Polyte를 쓰지 않아도 민 메시는
// 만들고, 대체 메시만 남긴다(UE도 Nanite가 없는 플랫폼에서 대체 메시를 만들고 나머지를 버린다).
// builds는 만든 횟수다(시험 — 너겟 적중이면 오르지 않는다). 오류(진단은 context.failure): verify
// 불일치 NuggetMismatch, required 너겟 캐시 실패, LOD 0을 다시 빌드하는
// 오류(BuildReferencedLod), BuildStaticMeshShape와 BuildStaticMeshAssembly의 오류, 할당 실패.
Result<void> CookStaticMeshPolyte(CookContext& context, NamePool& names,
                                  const PolyteCookInput& input, CookedPolyte& out,
                                  uint64& builds) noexcept;

} // namespace rocks::mesh_cook
