#pragma once

#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/SkinnedMeshBuilder.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteEncode.h>
#include <PolyteBuild/PolyteHeightMap.h>
#include <PolyteBuild/PolyteVoxelSettings.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

// 메시 LOD 0의 빌드 결과에서 Polyte 계층을 만든다. 정적 메시는 대체 메시도
// 만든다(Docs/Design/Polyte 2–3장, 스킨 메시는 8장).
namespace rocks::mesh_cook {

// 대체 메시와 펼친 메시의 삼각형 상한이다. 붙임이 수천 개면 다 편 원본은 수천만 개다.
inline constexpr uint32 MeshAssemblyMaxTriangles = 2'000'000;

// 계층을 만들지 못한 까닭이다. 이때 메시는 보통 메시로 그린다.
enum class PolyteCookIssue : uint8 {
    None,
    // 삼각형이 없다.
    Empty,
    // 한 cluster에 섹션이 지나치게 많이 모였다.
    TooManyMaterials,
    // page나 계층 노드가 지나치게 많다.
    TooLarge,
    // 메시가 너무 커서 위치를 격자에 담지 못한다.
    PositionRange,
    // 조립 메시의 노드가 지나치게 깊다.
    TooDeep
};

// 조립 메시에서, 끝까지 거친 단계로 합쳐지지 않은 붙임을 가진 부품이다(11.3.2절).
struct MeshUnmergedPart {
    uint32 part = 0;
    uint32 attachments = 0;
};

struct MeshPolyteBuild {
    explicit MeshPolyteBuild(Allocator& allocator) noexcept
        : encoded(allocator), uvDensities(allocator), unmergedParts(allocator),
          fallback(allocator) {
    }

    PolyteCookIssue issue = PolyteCookIssue::None;
    // issue가 None일 때만 채운다.
    PolyteEncodedMesh encoded;
    // 섹션마다 UV 채널 MeshUvDensityChannels개의 밀도다(MeshPolyte::uvDensities).
    Array<float> uvDensities;
    // 가장 자세한 단계의 삼각형 수와 가장 거친 단계의 cluster 수다.
    uint64 leafTriangles = 0;
    uint32 rootClusters = 0;
    // 높이 그림으로 민 메시인지와 그 bounds다(9.8절).
    bool displaced = false;
    MeshBuildBounds displacedBounds;
    // 삼각형이 너무 많아 목표 오차에 이르기 전에 멈췄다.
    bool displacementTruncated = false;
    // 조립 메시의 경고다. 번호는 부르는 쪽이 준 부품의 것이다.
    Array<MeshUnmergedPart> unmergedParts;
    // 작은 부품이 지나치게 많아 바탕 메시에 굽지 않고 붙임으로 두었다.
    bool keptSmallParts = false;
    // 삼각형의 상한 때문에 설정보다 더 줄인 대체 메시의 삼각형 수다. 상한에 걸리지 않았으면 0이다.
    uint32 limitedFallbackTriangles = 0;
    // 줄인 대체 메시에 삼각형이 하나도 남지 않아 원본을 LOD 0으로 쓴다. 쿠킹이 경고한다.
    bool lostFallback = false;
    // 참이면 fallback이 LOD 0을 대신한다. 거짓이면 스킨 메시이거나, 설정이 줄이지 않고 밀지도 않은
    // 메시이거나, lostFallback이다.
    bool hasFallback = false;
    // fallback이 원본의 표면에서 벗어난 크기(cm)다. 줄이지 않았으면 0이다.
    float fallbackError = 0.0f;
    // 섹션의 수와 차례는 원본과 같다. 삼각형이 모두 없어진 섹션은 0개로 남는다.
    StaticMeshBuildResult fallback;
};

// settings의 voxel 값이 빌드할 수 있는 값인지다: voxelLevel과 numRays는 음수가 아니고 rayBackUp은
// 유한한 0 이상이어야 한다. shapePreservation이 Voxelize가 아니면 쓰지 않으므로 늘 참이다.
ROCKS_MESHTOOLS_API bool
AreMeshVoxelSettingsValid(const VirtualGeometrySettings& settings) noexcept;

// 빌드가 쓸 voxel 설정이다(Docs/Design/Polyte 10.5절). Voxelize가 아니면 꺼진 값이다. 광선 수는
// 0이면 1이고, 1보다 크면 16의 배수로 올려 1024에서 자른다(UE FNaniteBuilderModule::Build).
ROCKS_MESHTOOLS_API PolyteVoxelSettings
MeshVoxelSettings(const VirtualGeometrySettings& settings) noexcept;

// 높이 그림으로 민 결과다(9.8절).
struct MeshDisplacementResult {
    // 거짓이면 밀 섹션이 없어 결과 메시가 비었다.
    bool displaced = false;
    // 삼각형이 너무 많아 목표 오차에 이르기 전에 멈췄다.
    bool truncated = false;
};

// mesh를 나누고 밀어 displaced에 쓴다. slots는 머티리얼 슬롯 번호마다의 높이 그림이고 비었으면 하는
// 일이 없다. 나누는 목표와 UV 채널은 settings의 것이다. 계약: displaced는 비어 있다. 오류:
// BuildStaticMeshPolyte의 높이 그림 쪽과 같다.
Result<MeshDisplacementResult> DisplaceStaticMesh(const StaticMeshBuildResult& mesh,
                                                  const VirtualGeometrySettings& settings,
                                                  Span<const PolyteHeightMap* const> slots,
                                                  WorkerScheduler* scheduler, Allocator& temporary,
                                                  StaticMeshBuildResult& displaced) noexcept;

// 빌드한다. 같은 입력이면 결과가 bit까지 같다. scheduler가 있으면 나눠 만들고 이때 scratch는 여러
// 스레드가 함께 쓸 수 있어야 한다. scratch가 null이면 out의 할당기를 쓴다. out의 앞 내용은 버린다.
//
// 오류: mesh의 배열이 맞지 않거나 유한하지 않은 값, 빌드할 수 없는 voxel
// 값(AreMeshVoxelSettingsValid)이면 InvalidArgument, 할당 실패는 그 오류다.
// 계층을 만들 수 없는 메시는 오류가 아니다(issue).
//
// heightMaps는 머티리얼 슬롯 번호마다의 높이 그림이다. 하나라도 쓰이면 계층을 만들기 전에 메시를
// 나누고 민다. 이때 settings.trimRelativeError가 0보다 크고 displacementUvChannel이 메시에 있어야
// 한다(아니면 InvalidArgument).
//
// finest가 있고 메시를 밀었으면, 자른 계층의 잎을 펼친 메시를 둔다: Polyte가 가장 가까이에서 그리는
// 모양이다. 잎이 finestTriangles를 넘으면 그 수에서 멈춘 절단면이다. 절단면은 voxel cluster를 모두
// 삼각형까지 펼쳐 상한을 지키지 못하므로, voxel을 켠 메시는 이때 voxel을 끈 계층에서 얻는다. 상자는
// 그 정점의 것이다. 밀지 않았거나 계층을 만들지 못했으면 그대로다.
ROCKS_MESHTOOLS_API Result<void>
BuildStaticMeshPolyte(const StaticMeshBuildResult& mesh, const VirtualGeometrySettings& settings,
                      WorkerScheduler* scheduler, Allocator* scratch, MeshPolyteBuild& out,
                      Span<const PolyteHeightMap* const> heightMaps = {},
                      StaticMeshBuildResult* finest = nullptr,
                      uint32 finestTriangles = MeshAssemblyMaxTriangles) noexcept;

// 스킨 메시의 계층을 만든다. 본 번호는 mesh.boneMap 안의 자리로 남고 가중치는 설정의 정밀도로
// 적는다. 대체 메시는 없고 대체 메시 설정은 보지 않는다. morph target도 보지 않으므로 있는 메시는
// 부르는 쪽이 거른다. 나머지 규칙과 오류는 BuildStaticMeshPolyte와 같다. 영향 배열의 크기나 본
// 번호가 맞지 않아도 InvalidArgument다.
ROCKS_MESHTOOLS_API Result<void> BuildSkinnedMeshPolyte(const SkinnedMeshBuildResult& mesh,
                                                        const VirtualGeometrySettings& settings,
                                                        WorkerScheduler* scheduler,
                                                        Allocator* scratch,
                                                        MeshPolyteBuild& out) noexcept;

} // namespace rocks::mesh_cook
