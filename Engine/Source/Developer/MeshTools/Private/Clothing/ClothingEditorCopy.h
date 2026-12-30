#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingDataCopy.h>

namespace rocks {

// 천 하나를 메시 원소로 복사한다: 실행 칸은 CopyClothingData, 그것이 건너뛰는 EditorOnly 칠한 map과
// 정점 색은 여기서 복사한다(임포트 WriteCloths·천 편집 CreateClothFromSection이 Registry에 더한
// 원소에 쓴다). to.physicsAsset은 복사하지 않는다(Registry SetElementReference).
//
// 오류: 할당 실패. 실패하면 to는 일부만 찬 상태다(호출자가 원소를 지운다).
inline Result<void> CopyClothingDataWithMasks(const ClothingData& from, ClothingData& to) noexcept {
    if (auto copied = CopyClothingData(from, to); !copied) {
        return copied;
    }

    for (usize lod = 0; lod < from.lods.Size(); ++lod) {
        Array<Color>& colors = to.lods[lod].simMesh.colors;
        colors.Clear();
        if (auto appended = colors.TryAppend(from.lods[lod].simMesh.colors.View()); !appended) {
            return appended;
        }

        Array<ClothWeightMap>& maps = to.lods[lod].weightMaps;
        maps.Clear();
        if (auto reserved = maps.TryReserve(from.lods[lod].weightMaps.Size()); !reserved) {
            return reserved;
        }

        for (const ClothWeightMap& source : from.lods[lod].weightMaps) {
            ClothWeightMap map(maps.GetAllocator());
            map.name = source.name;
            map.target = source.target;
            map.enabled = source.enabled;
            if (auto appended = map.values.TryAppend(source.values.View()); !appended) {
                return appended;
            }

            // 용량을 앞에서 잡았다.
            (void)maps.TryPushBack(Move(map));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
