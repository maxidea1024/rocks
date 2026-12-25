#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMeshPolyte.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshPacking.h>

#include "StaticMeshPolyteBuild.h"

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

struct CookedPolyte {
    explicit CookedPolyte(Allocator& allocator) noexcept
        : shape(allocator), pageBytes(allocator), tables(allocator), pageWords(allocator),
          fallback(allocator), fallbackBytes(allocator) {
    }

    PolyteCookIssue issue = PolyteCookIssue::None;
    uint32 rootClusters = 0;
    // 수만 채운다. bulk 참조는 StoreStaticMeshPolyte가 만든다.
    StaticMeshPolyte shape;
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

// 프로파일과 메시가 Polyte를 켰는지다.
bool CooksStaticMeshPolyte(const TargetProfile& profile,
                           const VirtualGeometrySettings& settings) noexcept;

// 이 메시의 Polyte를 너겟에서 찾거나 만든다. 켜지 않았거나 만들 수 없는 메시면 out이 비고 성공이다
// (만들 수 없으면 경고). builds는 만든 횟수다(시험 — 너겟 적중이면 오르지 않는다). 오류(진단은
// context.failure): verify 불일치 NuggetMismatch, required 너겟 캐시 실패, LOD 0을 다시 빌드하는
// 오류(BuildReferencedLod), 할당 실패.
Result<void> CookStaticMeshPolyte(CookContext& context, NamePool& names,
                                  const PolyteCookInput& input, CookedPolyte& out,
                                  uint64& builds) noexcept;

// cooked를 쿠킹 데이터 out에 옮긴다. byte는 bulk에 빌림으로 더하므로 쓰기가 끝날 때까지 cooked가
// 살아 있어야 한다. 루트 page와 표는 패키지 안에, 나머지 page는 옆 파일에 둔다. 오류: bulk
// 더하기·할당 실패(out은 채우던 중일 수 있다 — 되돌리기가 비운다).
Result<void> StoreStaticMeshPolyte(const CookedPolyte& cooked, CookChainedBulkSource& bulk,
                                   StaticMeshPolyte& out) noexcept;

} // namespace rocks::mesh_cook
