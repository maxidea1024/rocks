#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::material {

// 번역 입력의 칠 layer weight 하나다(Docs/Design/Terrain 14.6.2절): layerName의 weight가
// weightmapIndex번 weightmap 텍스처에 있다. MaterialInstance::staticLayerWeights에서 만든다.
//
// 사용 예:
//   Array<MaterialStaticLayerWeight> weights(allocator);
//   AddStaticLayerWeight("Grass", 0, weights);
//   AddStaticLayerWeight("Rock", 0, weights);
//   if (auto normal = NormalizeStaticLayerWeights(weights); !normal) { return normal; }
//   input.layerWeights = weights.View();
struct MaterialStaticLayerWeight {
    explicit MaterialStaticLayerWeight(Allocator& allocator) noexcept : layerName(allocator) {
    }

    // 정규형에서는 ASCII 소문자다.
    String layerName;
    uint32 weightmapIndex = 0;
};

// weights 끝에 하나를 더한다. 오류: 할당 실패.
ROCKS_MATERIALCOMPILER_API Result<void>
AddStaticLayerWeight(StringView layerName, uint32 weightmapIndex,
                     Array<MaterialStaticLayerWeight>& weights) noexcept;

// 목록을 정규형으로 바꾼다: 이름을 ASCII 소문자로 접고 (이름 byte, 번호) 순으로 세우고 같은 항목을
// 하나로 줄인다. 대소문자나 순서만 다른 목록은 같은 결과라 같은 번역 키를 얻는다. 오류: 이름이 빈
// 항목이 있으면 InvalidArgument(weights는 바뀌었을 수 있다), 할당 실패.
ROCKS_MATERIALCOMPILER_API Result<void>
NormalizeStaticLayerWeights(Array<MaterialStaticLayerWeight>& weights) noexcept;

} // namespace rocks::material
