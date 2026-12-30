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

struct MeshPolyteBuild {
    explicit MeshPolyteBuild(Allocator& allocator) noexcept
        : encoded(allocator), uvDensities(allocator), fallback(allocator) {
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
    // 참이면 fallback이 LOD 0을 대신한다. 거짓이면 스킨 메시이거나, 설정이 줄이지 않고 밀지도 않은
    // 메시다.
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
ROCKS_MESHTOOLS_API Result<void>
BuildStaticMeshPolyte(const StaticMeshBuildResult& mesh, const VirtualGeometrySettings& settings,
                      WorkerScheduler* scheduler, Allocator* scratch, MeshPolyteBuild& out,
                      Span<const PolyteHeightMap* const> heightMaps = {}) noexcept;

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
