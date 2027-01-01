#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshPolyte.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>

#include "MeshPolyteBuild.h"

// 정적 메시와 스킨 메시 쿠킹이 함께 쓰는 Polyte 단계다(Docs/Design/Polyte 3.6절, 8.4절).
namespace rocks::mesh_cook {

struct CookedPolyte {
    explicit CookedPolyte(Allocator& allocator) noexcept
        : unmergedParts(allocator), shape(allocator), pageBytes(allocator), tables(allocator),
          pageWords(allocator), fallback(allocator), fallbackBytes(allocator) {
    }

    PolyteCookIssue issue = PolyteCookIssue::None;
    uint32 rootClusters = 0;
    // 민 메시인지와 그 bounds다(MeshPolyteBuild의 같은 이름).
    bool displaced = false;
    bool displacementTruncated = false;
    // 조립 메시의 경고다(MeshPolyteBuild의 같은 이름).
    bool keptSmallParts = false;
    uint32 limitedFallbackTriangles = 0;
    // 대체 메시가 비어 원본을 쓴다(MeshPolyteBuild의 같은 이름).
    bool lostFallback = false;
    Array<MeshUnmergedPart> unmergedParts;
    Box<double> displacedBox{};
    double displacedRadius = 0.0;
    // 수만 채운다. bulk 참조는 StoreStaticMeshPolyte가 만든다.
    MeshPolyte shape;
    Array<uint32> pageBytes;
    Array<uint32> tables;
    // 모든 page를 차례로 이은 것이다.
    Array<uint32> pageWords;
    // 참이면 fallback이 LOD 0을 대신한다.
    bool hasFallback = false;
    StaticMeshRenderLod fallback;
    Array<uint8> fallbackBytes;

    bool IsPresent() const noexcept {
        return !pageBytes.IsEmpty();
    }
};

// 너겟에 없을 때 Polyte를 만드는 쪽이다.
class PolyteCookSource {
public:
    // 만든다. 만들 수 없는 메시면 out.issue를 채우고 성공이다. 오류의 진단은 만드는 쪽이 남긴다.
    virtual Result<void> Build(CookedPolyte& out) noexcept = 0;

protected:
    ~PolyteCookSource() = default;
};

// 너겟에서 찾을 때 쓰는 값이다.
struct PolyteCookQuery {
    // 이 메시만의 키다. null이면 너겟을 쓰지 않는다.
    const ContentHash* key = nullptr;
    uint32 sectionCount = 0;
    // 정적 메시는 0이다.
    uint32 boneCount = 0;
};

// 프로파일과 메시가 Polyte를 켰는지다.
bool CooksMeshPolyte(const TargetProfile& profile,
                     const VirtualGeometrySettings& settings) noexcept;

// 두 종류의 메시가 함께 쓰는 설정과 버전을 키에 적는다. voxel 값은 Voxelize일 때만 적는다.
void WritePolyteKey(NuggetKeyWriter& writer, const VirtualGeometrySettings& settings) noexcept;

// 빌드가 쓰는 voxel 설정을 키에 적는다. 꺼져 있으면 아무것도 적지 않는다.
void WriteVoxelKey(NuggetKeyWriter& writer, const VirtualGeometrySettings& settings) noexcept;

// 빌드할 수 없는 설정을 거른다. 어느 값이 틀렸는지 로그에 남긴다. 오류(진단은 context.failure):
// 음수인 voxelLevel이나 numRays, 음수이거나 유한하지 않은 rayBackUp은 InvalidSetting.
Result<void> CheckPolyteSettings(const CookContext& context,
                                 const VirtualGeometrySettings& settings) noexcept;

// 너겟에서 찾고 없으면 source로 만들어 넣는다. builds는 만든 횟수다(시험 — 너겟 적중이면 오르지
// 않는다). 만들 수 없는 메시는 경고하고 out이 빈다. 오류(진단은 context.failure): verify 불일치
// NuggetMismatch, required 너겟 캐시 실패, source의 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> FindOrBuildPolyte(CookContext& context,
                                                   const PolyteCookQuery& query,
                                                   PolyteCookSource& source, CookedPolyte& out,
                                                   uint64& builds) noexcept;

// 만든 것의 수를 옮기고 표와 page를 가져온다. startedNs부터 오래 걸렸으면 로그를 남긴다.
ROCKS_MESHTOOLS_API Result<void> TakeEncodedPolyte(const CookContext& context,
                                                   MeshPolyteBuild& built, uint32 sectionCount,
                                                   uint64 startedNs, CookedPolyte& out) noexcept;

// cooked를 쿠킹 데이터 out에 옮긴다. byte는 bulk에 빌림으로 더하므로 쓰기가 끝날 때까지 cooked가
// 살아 있어야 한다. 루트 page와 표는 패키지 안에, 나머지 page는 옆 파일에 둔다. 오류: bulk
// 더하기·할당 실패(out은 채우던 중일 수 있다 — 되돌리기가 비운다).
Result<void> StoreMeshPolyte(const CookedPolyte& cooked, CookChainedBulkSource& bulk,
                             MeshPolyte& out) noexcept;

} // namespace rocks::mesh_cook
