#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSimMesh.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightMap.h>
#include <Meta/Annotations.h>

// 천 데이터의 LOD 하나다(Docs/Design/ClothSimulation 2.3절·7.2절, UE FClothLODDataCommon —
// CRC/Public/ClothLODData.h).
namespace rocks {

// 시뮬레이션 메시, 렌더 매핑 만들기 입력 셋(UE 기본값), 칠한 원본 map(EditorOnly), LOD 전환
// 자료다. 전환 자료는 이 LOD 정점마다 매핑 하나로, 위는 앞 LOD 메시에, 아래는 다음 LOD 메시에
// 얹는다(UE ClothingAsset.cpp:925–947). 첫 LOD의 위·마지막 LOD의 아래는 빈다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothingLod {
    ROCKS_GENERATED_BODY()

    explicit ClothingLod(Allocator& allocator) noexcept
        : simMesh(allocator),
#if ROCKS_WITH_EDITOR_DATA
          weightMaps(allocator),
#endif
          transitionUpSkinData(allocator), transitionDownSkinData(allocator) {
    }

    ROCKS_PROPERTY() ClothSimMesh simMesh;
    // 렌더 정점마다 여러 삼각형 영향을 쓸지다(UE bUseMultipleInfluences).
    ROCKS_PROPERTY(Edit, Category = "Clothing LOD") bool useMultipleInfluences = false;
    // 여러 영향을 모으는 반경(cm)이다(UE SkinningKernelRadius).
    ROCKS_PROPERTY(Edit, Category = "Clothing LOD") float skinningKernelRadius = 100.0f;
    // 천과 skin 경계를 부드럽게 섞을지다(UE bSmoothTransition).
    ROCKS_PROPERTY(Edit, Category = "Clothing LOD") bool smoothTransition = false;
#if ROCKS_WITH_EDITOR_DATA
    // 작성 도구가 칠한 map이다(UE PointWeightMaps).
    ROCKS_PROPERTY(EditorOnly) Array<ClothWeightMap> weightMaps;
#endif
    ROCKS_PROPERTY() Array<ClothRenderMapping> transitionUpSkinData;
    ROCKS_PROPERTY() Array<ClothRenderMapping> transitionDownSkinData;
};

} // namespace rocks
