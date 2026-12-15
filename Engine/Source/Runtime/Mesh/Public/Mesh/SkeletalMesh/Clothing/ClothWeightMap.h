#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Meta/Annotations.h>

// 작성 도구가 칠한 천 weight map 하나다(Docs/Design/ClothSimulation 2.3절·7.2절, UE FPointWeightMap
// — CRC/Public/PointWeightMap.h). ClothingLod::weightMaps(EditorOnly)에만 쓴다.
namespace rocks {

// 이름·대상·켜짐·정점마다 값이다. 쿠킹은 켜진 map만 대상별로 ClothSimMesh::weightMaps에 옮긴다.
// 기본값은 UE와 같다(대상 None, 꺼짐).
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothWeightMap {
    ROCKS_GENERATED_BODY()

    explicit ClothWeightMap(Allocator& allocator) noexcept : values(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Weight Map") Name name;
    ROCKS_PROPERTY(Edit, Category = "Weight Map")
    ClothWeightTarget target = ClothWeightTarget::None;
    ROCKS_PROPERTY(Edit, Category = "Weight Map") bool enabled = false;
    ROCKS_PROPERTY() Array<float> values;
};

} // namespace rocks
