#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <MeshTools/LightmapUvCheck.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/AssetId.h>

namespace rocks::bake_extract {

// 메시 에셋 하나를 읽고 빌드한 결과다. 장면과 관계없는 값만 있어 다음 추출이 그대로 쓴다
// (BakeExtractCache).
struct MeshBuild {
    explicit MeshBuild(Allocator& allocator) noexcept
        : lods(allocator), slotMaterials(allocator), checks(allocator), isChecked(allocator),
          lodMismatch(allocator), isCompared(allocator), reductionBase(allocator),
          dependencies(allocator) {
    }

    MeshBuild(MeshBuild&&) noexcept = default;
    MeshBuild& operator=(MeshBuild&&) noexcept = default;

    // 읽기와 빌드를 마쳤다(실패도 결과다). 거짓이면 간직하지 않는다.
    bool isComplete = false;
    // 잠깐의 실패라 다음 추출에서 다시 읽는다.
    bool isPassing = false;
    // 굽기 모양 키다(빌드했으면 있다 — 인스턴스 지문의 재료, 14.9.10절). 휜 모양은
    // BentMeshShapeKey 값이다.
    ContentHash shapeKey{};
    // 굽기 LOD의 UV를 정하는 값의 키다(ComputeStaticMeshLightmapUvKey). 휜 모양은 곧은 메시의
    // 것이다.
    ContentHash uvKey{};
    // 빌드했다. 거짓이면 failure가 IGN032 detail이다(1 열기, 2 빌드 — empty면 0).
    bool usable = false;
    // LOD가 하나도 없는 메시다(막 만든 메시). 그릴 것도 구울 것도 없어 진단 없이 뺀다.
    bool empty = false;
    uint64 failure = 0;
    // 쿠킹 LOD 순서의 굽기 LOD 빌드 결과다.
    Array<StaticMeshBuildResult> lods;
    // 부품을 붙인 조립 메시다(14.8.9절). LOD는 부품까지 펼친 하나뿐이고 라이트맵을 받지 않는다.
    bool isAssembly = false;
    // 높이 그림을 읽은 보통 메시다. LOD 0은 그것으로 민 모양이다(14.8.10절).
    bool isDisplaced = false;
    // 머티리얼이 읽는 물체 경계다(런타임 컴포넌트의 지역 경계 — 메시는 LOD 0의 경계에 에셋의 bounds
    // 확장을 더한 것, 휜 모양은 곡선의 DeformBounds).
    MeshBuildBounds materialBounds;
    // 에셋에 bounds 확장이 있는지다. 그때만 materialBounds가 레벨 지문에 든다.
    bool hasBoundsExtension = false;
    // 메시 슬롯 머티리얼이다(빈 값 = 슬롯에 머티리얼 없음).
    Array<AssetId> slotMaterials;
    // 제약을 적용한 메시 라이트맵 해상도(조립 메시는 에셋의 값 그대로)·좌표 번호와 바뀐 칸
    // bit(IGN031 detail)다.
    int32 resolution = 0;
    uint32 lightmapChannel = 0;
    uint64 adjusted = 0;
    // LOD들이 LOD 0의 정적 조명을 나눠 쓰는지다(StaticMeshLodsShareStaticLighting).
    bool shareLods = true;
    // LOD마다 라이트맵 UV 검사 결과다. 필요한 LOD만 검사하므로 했는지를 따로 적는다.
    Array<LightmapUvCheck> checks;
    Array<uint8> isChecked;
    // LOD마다 LOD 0과 UV가 맞지 않는지와(공유 LOD — IGN009) 대조했는지다.
    Array<uint8> lodMismatch;
    Array<uint8> isCompared;
    // 뒤 LOD가 줄인 메시가 LOD 0과 다르면(민 메시의 대체 메시) 그 메시다. 삼각형이 있으면 LOD 0
    // 대신 이것과 대조한다.
    StaticMeshBuildResult reductionBase;
    // 내용을 읽은 에셋이다. slotMaterials는 가리키기만 한다.
    Array<AssetId> dependencies;
};

} // namespace rocks::bake_extract
