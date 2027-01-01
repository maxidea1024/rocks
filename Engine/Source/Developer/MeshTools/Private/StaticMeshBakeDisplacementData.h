#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBakeBulk.h>

#include "MeshDisplacementInput.h"

// 굽기가 읽어 둔 높이 그림이다(Docs/Design/Ignis 14.8.9절, 14.8.10절).
namespace rocks::mesh_cook {

// 높이 그림과 그것으로 만드는 계층의 설정이다. sources의 bulk는 모두 null이다.
struct StaticMeshBakeDisplacementData {
    explicit StaticMeshBakeDisplacementData(Allocator& allocator) noexcept : sources(allocator) {
    }

    Array<MeshDisplacementSource> sources;
    VirtualGeometrySettings settings;
};

// 원본 하나를 out에 없을 때만 더한다. 오류: 할당 실패.
Result<void> AddBakeBulk(AssetId package, const BulkDataRef& ref,
                         Array<StaticMeshBakeBulk>& out) noexcept;

// 높이 그림마다의 원본을 AddBakeBulk로 더한다.
Result<void> AddBakeBulks(Span<const MeshDisplacementSource> sources,
                          Array<StaticMeshBakeBulk>& out) noexcept;

// 민 LOD 0의 모양을 정하는 높이 그림과 Polyte 설정을 키에 적는다. withFallback이면 대체 메시의
// 설정도 적는다. 엔진의 빌드 버전은 적지 않는다.
void WriteBakeDisplacementKey(NuggetKeyWriter& writer, const StaticMeshBakeDisplacementData& data,
                              bool withFallback) noexcept;

} // namespace rocks::mesh_cook
