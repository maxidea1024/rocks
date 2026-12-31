#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <PolyteBuild/PolyteHeightMap.h>
#include <Texture/TextureSource.h>

namespace rocks {

class StaticMesh;

} // namespace rocks

// 빌드할 때 굽는 변위의 입력이다: StaticMesh::displacementMaps를 읽고 높이 그림을
// 푼다(Docs/Design/Polyte 9.8.2절, 9.8.4절).
namespace rocks::mesh_cook {

// 슬롯 하나의 높이 그림이다.
struct MeshDisplacementSource {
    uint32 slot = 0;
    AssetId asset{};
    // null이면 CookContext::bulkSource다.
    PackageBulkSource* bulk = nullptr;
    TextureSource source;
    PolyteHeightMapSettings settings;
};

// 푼 높이 그림이다. slots는 슬롯 번호로 찾고 밀지 않는 슬롯은 null이다.
struct MeshDisplacementMaps {
    explicit MeshDisplacementMaps(Allocator& allocator) noexcept
        : maps(allocator), slots(allocator) {
    }

    Array<PolyteHeightMap> maps;
    Array<const PolyteHeightMap*> slots;
};

// 쿠킹이 mesh를 높이 그림으로 미는지다. CollectMeshDisplacement가 높이 그림을 주는 조건과 같다.
bool MayDisplace(const StaticMesh& mesh) noexcept;

// mesh가 굽는 높이 그림을 슬롯 번호 차례로 out에 모은다. 텍스처가 비었거나 magnitude가 0인 슬롯은
// 뺀다. trimRelativeError가 0이면 경고하고 out이 빈다. sRGB가 켜진 텍스처는 경고한다. 의존 패키지를
// 열 수 있으므로 메시를 빌린 채 부르지 않는다.
//
// 오류(진단은 context.failure, related는 텍스처의 패키지): 의존을 열 수 없음 MissingDependency,
// 원본이 없거나 2D가 아닌 텍스처 InvalidSource, 유한하지 않은 값 InvalidSetting, 할당 실패.
Result<void> CollectMeshDisplacement(CookContext& context, ObjectHandle mesh,
                                     const VirtualGeometrySettings& settings,
                                     Array<MeshDisplacementSource>& out) noexcept;

// 결과를 바꾸는 값을 키에 적는다. sources가 비었으면 아무것도 적지 않는다.
void WriteMeshDisplacementKey(NuggetKeyWriter& writer, Span<const MeshDisplacementSource> sources,
                              const VirtualGeometrySettings& settings) noexcept;

// 원본을 읽어 높이 그림을 만든다. 오류: 읽을 수 없거나 유한하지 않은 원본 InvalidSource, 할당 실패.
Result<void> LoadMeshDisplacement(CookContext& context, Span<const MeshDisplacementSource> sources,
                                  MeshDisplacementMaps& out) noexcept;

} // namespace rocks::mesh_cook
