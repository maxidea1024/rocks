#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteAssembly.h>
#include <PolyteBuild/PolyteAttachment.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteFallback.h>

#include "MeshPolyteBuild.h"
#include "MeshPolyteSource.h"

// 조립 메시의 계층을 만들고 거기서 메시를 얻는 단계들이다(Docs/Design/Polyte 11.3절·11.6.2절·
// 11.7절). 정적 메시(MeshPolyteAssembly)와 스킨 메시(SkinnedMeshPolyteAssembly)가 함께 쓴다.
namespace rocks::mesh_cook {

// 대체 메시와 펼친 메시의 삼각형 상한이다. 붙임이 수천 개면 다 편 원본은 수천만 개다.
inline constexpr uint32 MeshAssemblyMaxTriangles = 2'000'000;

// 펼친 메시의 상대 오차다. 거리장의 칸은 이보다 훨씬 크다.
inline constexpr float MeshAssemblyExpandedError = 0.1f;

// 부품 하나의 모양이다.
struct MeshAssemblyPartShape {
    // 빌드 결과다(변위를 굽는 부품이면 민 것). 삼각형이 없어도 된다.
    const StaticMeshBuildResult* mesh = nullptr;
    // 부품의 머티리얼 슬롯 번호마다의 조립 메시 슬롯 번호다. 범위를 넘는 슬롯은 0번이 된다.
    Span<const uint32> slots;
};

// 부품을 계층의 입력으로 옮긴 배열이다. 입력이 이 배열과 부품의 메시를 가리킨다.
struct MeshAssemblySources {
    explicit MeshAssemblySources(Allocator& allocator) noexcept
        : sections(allocator), parts(allocator), inputs(allocator) {
    }

    // 결과의 섹션이다: 바탕의 섹션과, 그 뒤에 부품이 더한 섹션이다.
    Array<MeshBuildSection> sections;
    Array<PolyteSourceArrays> parts;
    Array<PolyteAssemblyPartInput> inputs;
};

// 붙임의 부품 번호가 모두 parts 안에 있는지다.
bool HasMeshAssemblyParts(Span<const MeshAssemblyPartShape> parts,
                          Span<const PolyteAttachment> attachments) noexcept;

// 바탕의 섹션과 부품을 out에 옮긴다. 부품의 섹션은 firstShared번부터 뒤에서 같은 슬롯을 쓰는 첫
// 섹션에 들고, 없으면 끝에 새로 더한다: 바탕의 섹션과 합치려면 0, 합치지 않으려면 바탕의 섹션 수를
// 준다. 계약: out은 비어 있다. 오류: 섹션이나 삼각형 구간이 맞지 않으면 InvalidArgument, 할당 실패.
Result<void> FillMeshAssemblySources(Span<const MeshBuildSection> sections,
                                     Span<const MeshAssemblyPartShape> parts, uint32 firstShared,
                                     Allocator& scratch, MeshAssemblySources& out) noexcept;

// 계층 하나의 입력이다. 모두 결과를 만드는 동안 살아 있어야 한다.
struct MeshAssemblyDagInput {
    // 바탕의 정점과 삼각형이다. 삼각형이 없어도 된다. 본이 움직이는 메시면 영향의 칸 수와 본 수를
    // 채운다.
    PolyteSourceVertices vertices;
    Span<const uint32> indices;
    Span<const uint16> triangleSections;
    const MeshAssemblySources* sources = nullptr;
    Span<const PolyteAttachment> attachments;
};

// 계층을 만들고 설정대로 자른다. 만들 수 없으면 issue(TooManyMaterials 또는 Empty)를 채우고
// 성공이다. 오류: BuildPolyteAssembly의 것.
Result<void> BuildMeshAssemblyDag(const MeshAssemblyDagInput& input,
                                  const VirtualGeometrySettings& settings,
                                  WorkerScheduler* scheduler, Allocator& scratch, PolyteDag& dag,
                                  PolyteCookIssue& issue) noexcept;

// settings에서 voxel만 끈 것이다. voxel은 다 펴야 삼각형이 되므로 상한을 지킬 수 없다(PYD86).
VirtualGeometrySettings WithoutVoxels(const VirtualGeometrySettings& settings) noexcept;

// 합쳐지지 않은 부품과 작은 부품의 경고를 out에 적는다. 오류: 할당 실패.
Result<void> TakeMeshAssemblyWarnings(Span<const MeshAssemblyPartShape> parts,
                                      Span<const PolyteAttachment> attachments,
                                      const PolyteDag& dag, MeshPolyteBuild& out) noexcept;

// 대체 메시를 만든다. 원본에는 부품이 없으므로 설정이 줄이지 않아도 늘 만든다. maxTriangles 때문에
// 설정보다 더 줄였으면 limitedTriangles가 남은 삼각형 수이고 아니면 0이다. 계약: dag에 voxel이
// 없다. 오류: 할당 실패.
Result<void> BuildMeshAssemblyFallback(const PolyteDag& dag,
                                       const VirtualGeometrySettings& settings, uint32 maxTriangles,
                                       Allocator& scratch, PolyteFallbackMesh& out,
                                       uint32& limitedTriangles) noexcept;

// 상대 오차 MeshAssemblyExpandedError이거나 삼각형 maxTriangles개인 절단면을 펼친다. 계약: dag에
// voxel이 없다. 오류: 할당 실패.
Result<void> ExpandMeshAssembly(const PolyteDag& dag, uint32 maxTriangles, Allocator& scratch,
                                PolyteFallbackMesh& out) noexcept;

// 바탕의 정점과, 놓인 자리마다의 부품 상자를 모두 감싸는 상자와 구다.
MeshBuildBounds MeasureMeshAssemblyBounds(Span<const Vec3> positions,
                                          Span<const MeshAssemblyPartShape> parts,
                                          Span<const PolyteAttachment> attachments) noexcept;

} // namespace rocks::mesh_cook
